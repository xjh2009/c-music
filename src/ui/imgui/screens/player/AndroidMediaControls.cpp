#include "ui/imgui/screens/player/AndroidMediaControls.h"

#if defined(__ANDROID__)
#include "app/player/Player.h"
#include "app/system/CallbackQueue.h"
#include "ui/imgui/panel/UiCommon.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_system.h>
#include <jni.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string_view>
#include <vector>

namespace {
    enum Command { Play = 1, Pause, Previous, Next, Seek };
    enum class Status : jint { Empty = 0, Paused = 2, Playing = 3, Buffering = 6 };

    using Clock = std::chrono::steady_clock;
    CallbackQueue commands;

    struct Metadata {
        std::string title;
        std::string artist;
        std::string album;
        std::string cover;
        bool operator==(const Metadata&) const = default;
    };

    struct Snapshot {
        Status status = Status::Empty;
        jlong position = 0;
        jlong duration = 0;
        bool canSkip = false;
        Metadata metadata;
    };

    Snapshot previous;
    Clock::time_point lastPublish{};

    jlong milliseconds(double seconds) {
        return std::isfinite(seconds) ? (jlong) std::clamp(seconds * 1000.0, 0.0, 1.0e14) : 0;
    }

    jstring javaText(JNIEnv& env, const std::string& text) {
        std::vector<jchar> utf16;
        utf16.reserve(text.size());
        for (auto cp : Ui::decode(text)) {
            if (cp <= 0xFFFF) {
                utf16.push_back((jchar) cp);
            } else {
                cp -= 0x10000;
                utf16.push_back((jchar) (0xD800 + (cp >> 10)));
                utf16.push_back((jchar) (0xDC00 + (cp & 0x3FF)));
            }
        }
        static const jchar empty = 0;
        return env.NewString(utf16.empty() ? &empty : utf16.data(), (jsize) utf16.size());
    }

    bool publish(const Snapshot& snapshot) {
        auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        if (!env || env->PushLocalFrame(8) != JNI_OK) {
            return false;
        }
        bool ok = false;
        auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (activity) {
            auto type = env->GetObjectClass(activity);
            auto update = type ? env->GetMethodID(type, "updateMediaSession",
                    "(IJJZLjava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V") : nullptr;
            if (update) {
                const auto& metadata = snapshot.metadata;
                auto title = javaText(*env, metadata.title);
                auto artist = javaText(*env, metadata.artist);
                auto album = javaText(*env, metadata.album);
                auto cover = javaText(*env, metadata.cover);
                if (title && artist && album && cover) {
                    env->CallVoidMethod(activity, update, (jint) snapshot.status, snapshot.position, snapshot.duration,
                            snapshot.canSkip ? JNI_TRUE : JNI_FALSE, title, artist, album, cover);
                    ok = !env->ExceptionCheck();
                }
            }
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unable to update the Android media session");
        }
        env->PopLocalFrame(nullptr);
        return ok;
    }
}

extern "C" JNIEXPORT void JNICALL Java_io_bmusic_android_MediaPlaybackService_nativeCommand(
        JNIEnv*, jclass, jint command, jlong value) {
    commands.post([=] {
        switch (command) {
            case Play: Player::resume(); break;
            case Pause: Player::pause(); break;
            case Previous: Player::previous(false); break;
            case Next: Player::next(); break;
            case Seek: {
                const double duration = Player::duration();
                if (duration > 0.0) {
                    Player::seek(std::clamp(value / 1000.0, 0.0, duration));
                }
                break;
            }
            default: break;
        }
    });
}

namespace AndroidMediaControls {
    void poll() {
        commands.poll();
        Snapshot snapshot;
        if (const auto* song = Player::current()) {
            if (!Player::playbackRequested()) {
                snapshot.status = Status::Paused;
            } else {
                snapshot.status = Player::waiting() ? Status::Buffering : Status::Playing;
            }
            snapshot.duration = milliseconds(Player::duration());
            snapshot.position = milliseconds(Player::position());
            if (snapshot.duration > 0) {
                snapshot.position = std::min(snapshot.position, snapshot.duration);
            }
            snapshot.canSkip = Player::queue().size() > 1;
            const auto& cover = song->cover;
            const bool web = std::string_view(cover).starts_with("https://") || std::string_view(cover).starts_with("http://");
            snapshot.metadata = {song->name, song->artists, song->album, web ? cover : std::string()};
        }
        if (snapshot.status == Status::Empty && previous.status == Status::Empty) {
            return;
        }
        const auto now = Clock::now();
        const bool changed = previous.status != snapshot.status || previous.metadata != snapshot.metadata ||
                previous.duration != snapshot.duration || previous.canSkip != snapshot.canSkip;
        const bool moving = snapshot.status != Status::Paused || previous.position != snapshot.position;
        if ((changed || (moving && now - lastPublish >= std::chrono::milliseconds(500))) && publish(snapshot)) {
            lastPublish = now;
            previous = std::move(snapshot);
        }
    }

    void stop() {
        if (previous.status != Status::Empty) {
            publish({});
        }
        previous = {};
    }
}
#endif
