#include "app/music/SongRecognition.h"

#include "app/music/AudioFingerprint.h"
#include "app/music/MusicApi.h"

#if defined(_WIN32) || defined(__ANDROID__)
#include <miniaudio.h>
#endif
#if defined(__ANDROID__)
#include "app/system/CallbackQueue.h"

#include <SDL3/SDL_system.h>
#include <jni.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>

namespace SongRecognition {
    namespace {
        using Clock = std::chrono::steady_clock;
        constexpr int SECONDS = 6;
        constexpr std::size_t SAMPLE_COUNT = AudioFingerprint::SAMPLE_RATE * SECONDS;

        State current = State::Idle;
        std::atomic<unsigned> generation{0};
        std::string errorText;
        std::vector<MusicSearch::Song> results;
        std::atomic<std::size_t> collected{0};
#if defined(_WIN32)
        ma_device device;
        bool deviceOpen = false;
        Clock::time_point deadline;
        std::array<float, SAMPLE_COUNT> samples;
#elif defined(__ANDROID__)
        CallbackQueue captureEvents;
        Clock::time_point captureStarted;
        // Zero while the platform permission dialog is open, one if granted, minus one if denied.
        std::atomic<int> permission{-1};
#endif

#if defined(_WIN32)
        void stopCapture() {
            if (deviceOpen) {
                ma_device_uninit(&device);
                deviceOpen = false;
            }
        }
#endif

        void fail(std::string message) {
            current = State::Failed;
            errorText = std::move(message);
        }

#if defined(_WIN32)
        void record(ma_device*, void*, const void* source, ma_uint32 frames) {
            if (!source) {
                return;
            }
            const auto offset = collected.load(std::memory_order_relaxed);
            const auto count = std::min<std::size_t>(frames, samples.size() - offset);
            std::copy_n(static_cast<const float*>(source), count, samples.data() + offset);
            collected.store(offset + count, std::memory_order_release);
        }

        void openLoopback() {
            collected = 0;
            auto config = ma_device_config_init(ma_device_type_loopback);
            config.capture.format = ma_format_f32;
            config.capture.channels = 1;
            config.sampleRate = AudioFingerprint::SAMPLE_RATE;
            config.dataCallback = record;
            const ma_backend backend = ma_backend_wasapi;
            if (ma_device_init_ex(&backend, 1, nullptr, &config, &device) == MA_SUCCESS) {
                deviceOpen = true;
                if (ma_device_start(&device) == MA_SUCCESS) {
                    current = State::Recording;
                    deadline = Clock::now() + std::chrono::seconds(8);
                    return;
                }
                stopCapture();
            }
            fail("无法采集系统声音，请检查默认播放设备");
        }
#elif defined(__ANDROID__)
        bool androidCapture(const char* method, unsigned request) {
            auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
            if (!env || env->PushLocalFrame(2) != JNI_OK) {
                return false;
            }
            auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
            auto type = activity ? env->GetObjectClass(activity) : nullptr;
            auto call = type ? env->GetMethodID(type, method, "(I)V") : nullptr;
            if (call) {
                env->CallVoidMethod(activity, call, static_cast<jint>(request));
            }
            const bool success = call && !env->ExceptionCheck();
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->PopLocalFrame(nullptr);
            return success;
        }
#endif

        void match(std::vector<float> clip) {
            const bool audible = std::any_of(clip.begin(), clip.end(), [](float value) {
                return std::isfinite(value) && std::abs(value) >= 0.002f;
            });
            if (!audible) {
                fail("未采集到系统声音，请先播放一首歌");
                return;
            }
            current = State::Matching;
            const unsigned request = generation.load();
            MusicApi::request<std::vector<b_music_base_ncm::MusicDetail>>(
                    [clip = std::move(clip), request](MusicApi::Client& client)
                            -> MusicApi::Result<std::vector<b_music_base_ncm::MusicDetail>> {
                        const auto fingerprint = AudioFingerprint::encode(clip);
                        if (request != generation.load()) {
                            return std::vector<b_music_base_ncm::MusicDetail>{};
                        }
                        if (fingerprint.empty()) {
                            return b_music_base_ncm::make_error(b_music_base_ncm::Errc::ApiError,
                                                                "Unable to generate audio fingerprint", "fingerprint");
                        }
                        return client.audio_fingerprint_match({}, SECONDS, fingerprint);
                    },
                    [request](MusicApi::Result<std::vector<b_music_base_ncm::MusicDetail>> matched) {
                        if (request != generation.load()) {
                            return;
                        }
                        if (!matched) {
                            fail(matched.error().context == "fingerprint" ? "无法从这段音频生成指纹，请重试"
                                                                          : MusicApi::describe(matched.error()));
                            return;
                        }
                        for (const auto& item : *matched) {
                            if (std::none_of(results.begin(), results.end(), [&item](const auto& song) {
                                    return song.id == item.song_id;
                                })) {
                                results.push_back(MusicSearch::songFrom(item));
                            }
                            if (results.size() == 3) {
                                break;
                            }
                        }
                        current = results.empty() ? State::NoMatch : State::Found;
                    });
        }
    }

    void start() {
        if (current == State::Permission || current == State::Consent ||
            current == State::Recording || current == State::Matching) {
            return;
        }
        if (!MusicApi::ready()) {
            fail("播放器尚未就绪，请稍后重试");
            return;
        }
        ++generation;
        results.clear();
        errorText.clear();
#if defined(__ANDROID__)
        if (SDL_GetAndroidSDKVersion() < 29) {
            fail("系统声音识曲需要 Android 10 或更高版本");
            return;
        }
        current = State::Permission;
        if (permission.exchange(0) != 0 &&
            !SDL_RequestAndroidPermission("android.permission.RECORD_AUDIO",
                    [](void*, const char*, bool granted) { permission = granted ? 1 : -1; }, nullptr)) {
            permission = -1;
        }
#elif defined(_WIN32)
        openLoopback();
#else
        fail("当前平台暂不支持系统声音识曲");
#endif
    }

    void poll() {
#if defined(__ANDROID__)
        captureEvents.poll();
        if (current == State::Permission) {
            const int answer = permission.load();
            if (answer > 0) {
                current = State::Consent;
                if (!androidCapture("startPlaybackCapture", generation.load())) {
                    fail("无法发起系统音频捕获");
                }
            } else if (answer < 0) {
                fail("Android 需要录音权限才能捕获系统播放音频");
            }
        }
#elif defined(_WIN32)
        if (current == State::Recording) {
            if (collected.load(std::memory_order_acquire) == samples.size()) {
                stopCapture();
                auto clip = std::vector<float>(samples.begin(), samples.end());
                samples.fill(0.0f);
                match(std::move(clip));
            } else if (Clock::now() >= deadline) {
                stopCapture();
                samples.fill(0.0f);
                fail("没有接收到播放音频，请检查当前输出设备");
            }
        }
#endif
    }

    void cancel() {
#if defined(__ANDROID__)
        if (current == State::Consent || current == State::Recording) {
            androidCapture("cancelPlaybackCapture", generation.load());
        }
#elif defined(_WIN32)
        stopCapture();
        samples.fill(0.0f);
#endif
        ++generation;
        collected = 0;
        results.clear();
        errorText.clear();
        current = State::Idle;
    }

    State state() { return current; }
    float progress() {
#if defined(__ANDROID__)
        return std::clamp(std::chrono::duration<float>(Clock::now() - captureStarted).count() / SECONDS, 0.0f, 1.0f);
#else
        return static_cast<float>(collected.load()) / SAMPLE_COUNT;
#endif
    }
    const std::string& problem() { return errorText; }
    const std::vector<MusicSearch::Song>& songs() { return results; }

#if defined(__ANDROID__)
    extern "C" JNIEXPORT void JNICALL Java_io_bmusic_android_PlaybackCaptureService_nativeStarted(
            JNIEnv*, jclass, jint request) {
        captureEvents.post([request] {
            if (static_cast<unsigned>(request) == generation.load() && current == State::Consent) {
                current = State::Recording;
                captureStarted = Clock::now();
            }
        });
    }

    extern "C" JNIEXPORT void JNICALL Java_io_bmusic_android_PlaybackCaptureService_nativeFinished(
            JNIEnv* env, jclass, jint request, jint status, jshortArray pcm, jint rate) {
        if (static_cast<unsigned>(request) != generation.load()) {
            return;
        }
        std::vector<jshort> input;
        if (status == 0 && pcm && rate > 0 && rate <= 48000 && env->GetArrayLength(pcm) == rate * SECONDS) {
            input.resize(static_cast<std::size_t>(rate) * SECONDS);
            env->GetShortArrayRegion(pcm, 0, static_cast<jsize>(input.size()), input.data());
        }
        captureEvents.post([request, status, input = std::move(input), rate] {
            if (static_cast<unsigned>(request) != generation.load()) {
                return;
            }
            if (input.empty()) {
                fail(status == 1 ? "系统音频捕获授权已取消" : "未能采集系统声音，请检查播放应用是否允许捕获");
                return;
            }
            std::vector<float> clip(SAMPLE_COUNT);
            const auto frames = ma_convert_frames(clip.data(), clip.size(), ma_format_f32, 1,
                                                  AudioFingerprint::SAMPLE_RATE, input.data(), input.size(),
                                                  ma_format_s16, 1, rate);
            if (frames != clip.size()) {
                fail("无法转换系统播放音频");
                return;
            }
            match(std::move(clip));
        });
    }
#endif
}
