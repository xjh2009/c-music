#include "ui/imgui/screens/player/WindowsMediaControls.h"

#if defined(_WIN32) && defined(_MSC_VER)
#include "app/player/Player.h"
#include "app/system/CallbackQueue.h"

#include <SystemMediaTransportControlsInterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>

namespace WindowsMediaControls {
    namespace {
        using namespace winrt::Windows::Media;
        using Clock = std::chrono::steady_clock;
        SystemMediaTransportControls controls{nullptr};
        std::shared_ptr<CallbackQueue> events;
        std::optional<winrt::event_token> buttonToken;
        std::optional<winrt::event_token> seekToken;
        bool apartment = false;
        std::int64_t trackId = 0;
        std::string title;
        std::string cover;
        Player::State lastState = Player::State::Idle;
        Clock::time_point lastTimeline{};

        void press(SystemMediaTransportControlsButton button) {
            switch (button) {
                case SystemMediaTransportControlsButton::Play: Player::resume(); break;
                case SystemMediaTransportControlsButton::Pause: Player::pause(); break;
                case SystemMediaTransportControlsButton::Next: Player::next(); break;
                case SystemMediaTransportControlsButton::Previous: Player::previous(false); break;
                default: break;
            }
        }

        MediaPlaybackStatus status(Player::State state) {
            switch (state) {
                case Player::State::Playing: return MediaPlaybackStatus::Playing;
                case Player::State::Loading: return MediaPlaybackStatus::Changing;
                case Player::State::Paused: return MediaPlaybackStatus::Paused;
                default: return MediaPlaybackStatus::Closed;
            }
        }

        void metadata(const MusicSearch::Song& song) {
            auto display = controls.DisplayUpdater();
            display.ClearAll();
            display.Type(MediaPlaybackType::Music);
            auto music = display.MusicProperties();
            music.Title(winrt::to_hstring(song.name));
            music.Artist(winrt::to_hstring(song.artists));
            music.AlbumTitle(winrt::to_hstring(song.album));
            if (song.cover.starts_with("https://") || song.cover.starts_with("http://")) {
                try {
                    using winrt::Windows::Foundation::Uri;
                    using winrt::Windows::Storage::Streams::RandomAccessStreamReference;
                    display.Thumbnail(RandomAccessStreamReference::CreateFromUri(Uri(winrt::to_hstring(song.cover))));
                } catch (const winrt::hresult_error&) {
                }
            }
            display.Update();
        }
    }

    void start(HWND window) {
        try {
            winrt::init_apartment(winrt::apartment_type::single_threaded);
            apartment = true;
            auto factory = winrt::get_activation_factory<SystemMediaTransportControls,
                                                        ISystemMediaTransportControlsInterop>();
            winrt::check_hresult(factory->GetForWindow(window, winrt::guid_of<ISystemMediaTransportControls>(),
                                                       winrt::put_abi(controls)));
            controls.IsEnabled(false);
            controls.IsPlayEnabled(true);
            controls.IsPauseEnabled(true);
            controls.IsNextEnabled(true);
            controls.IsPreviousEnabled(true);
            events = std::make_shared<CallbackQueue>();
            buttonToken = controls.ButtonPressed([queue = events](const auto&, const auto& args) {
                auto button = args.Button();
                queue->post([button] { press(button); });
            });
            seekToken = controls.PlaybackPositionChangeRequested([queue = events](const auto&, const auto& args) {
                double seconds = std::chrono::duration<double>(args.RequestedPlaybackPosition()).count();
                queue->post([seconds] { Player::seek(std::clamp(seconds, 0.0, std::max(0.0, Player::duration()))); });
            });
        } catch (const winrt::hresult_error&) {
            stop();
        }
    }

    void poll() {
        if (!controls) {
            return;
        }
        events->poll();
        try {
            const auto* song = Player::current();
            if (song == nullptr) {
                if (trackId != 0 || !title.empty()) {
                    controls.IsEnabled(false);
                    controls.PlaybackStatus(MediaPlaybackStatus::Closed);
                    trackId = 0;
                    title.clear();
                    cover.clear();
                    lastState = Player::State::Idle;
                }
                return;
            }
            bool changed = song->id != trackId || song->name != title || song->cover != cover;
            if (changed) {
                metadata(*song);
                controls.IsEnabled(true);
                trackId = song->id;
                title = song->name;
                cover = song->cover;
            }
            auto state = Player::state();
            if (changed || lastState != state) {
                controls.PlaybackStatus(status(state));
                lastState = state;
            }
            const auto now = Clock::now();
            if (changed || now - lastTimeline >= std::chrono::seconds(1)) {
                using winrt::Windows::Foundation::TimeSpan;
                auto time = [](double seconds) {
                    return std::chrono::duration_cast<TimeSpan>(std::chrono::duration<double>(seconds));
                };
                auto duration = std::max(0.0, Player::duration());
                SystemMediaTransportControlsTimelineProperties timeline;
                timeline.EndTime(time(duration));
                timeline.MaxSeekTime(time(duration));
                timeline.Position(time(std::clamp(Player::position(), 0.0, duration)));
                controls.UpdateTimelineProperties(timeline);
                lastTimeline = now;
            }
        } catch (const winrt::hresult_error&) {
            stop();
        }
    }

    void stop() {
        if (controls) {
            if (buttonToken) {
                controls.ButtonPressed(*buttonToken);
            }
            if (seekToken) {
                controls.PlaybackPositionChangeRequested(*seekToken);
            }
            try {
                controls.IsEnabled(false);
            } catch (const winrt::hresult_error&) {
            }
            controls = nullptr;
        }
        buttonToken.reset();
        seekToken.reset();
        events.reset();
        if (apartment) {
            winrt::uninit_apartment();
            apartment = false;
        }
    }
}
#elif defined(_WIN32)
namespace WindowsMediaControls {
    void start(HWND) {}
    void poll() {}
    void stop() {}
}
#endif
