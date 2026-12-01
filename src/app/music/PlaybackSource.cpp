#include "app/music/PlaybackSource.h"
#include "app/system/Config.h"
#include "app/system/Json.h"

#include <core/unblock/unblock.hpp>

#include <optional>

namespace PlaybackSource {

    namespace {
        constexpr auto KEY = "playbackSource";
        using b_music_base_ncm::AudioLevel;
        using b_music_base_ncm::PlayUrlInfo;
        using b_music_base_ncm::unblock::GdStudioNode;

        MusicApi::Result<PlayUrlInfo> gdStudio(MusicApi::Client& client, std::int64_t song, AudioLevel level,
                                               GdStudioNode node) {
            const int rate = level == AudioLevel::Standard ? 128 : level < AudioLevel::Lossless ? 320 : 999;
            return b_music_base_ncm::unblock::gdstudio_play_url(client.http(), song, rate, node);
        }

        std::optional<GdStudioNode> selectedNode(Mode source) {
            switch (source) {
                case Mode::Org: return GdStudioNode::Org;
                case Mode::Xyz: return GdStudioNode::Xyz;
                case Mode::MusicApi: return GdStudioNode::MusicApi;
                default: return std::nullopt;
            }
        }
    }

    Mode mode() {
        int value = Json::integer(Config::data(), KEY);
        return value >= (int) Mode::Auto && value <= (int) Mode::MusicApi ? (Mode) value : Mode::Auto;
    }

    void setMode(Mode value) {
        Config::data()[KEY] = (int) value;
        Config::save();
    }

    MusicApi::Result<PlayUrlInfo> resolve(MusicApi::Client& client, std::int64_t song, AudioLevel level, Mode source,
                                          bool download) {
        if (auto node = selectedNode(source)) {
            auto resolved = gdStudio(client, song, level, *node);
            if (resolved) {
                return resolved;
            }
            auto fallback = resolve(client, song, level, Mode::Official, download);
            return fallback && !fallback->url.empty() ? std::move(fallback) : std::move(resolved);
        }

        const auto encode = level < AudioLevel::Lossless ? "mp3" : "flac";
        if (download) {
            auto direct = client.get_song_download_url(song, level, encode);
            if (direct && !direct->url.empty() && !direct->free_trial) {
                return direct;
            }
        }
        auto official = client.get_song_play_url(song, level, encode);
        if (source == Mode::Official || (official && !official->url.empty() && !official->free_trial)) {
            return official;
        }
        auto resolved = gdStudio(client, song, level, GdStudioNode::Auto);
        if (!resolved && official && !official->url.empty()) {
            return official;
        }
        return resolved;
    }

    MusicApi::Result<PlayUrlInfo> recover(MusicApi::Client& client, std::int64_t song, AudioLevel level, Mode source,
                                          bool fromGdStudio) {
        if (source != Mode::Official && !fromGdStudio) {
            return gdStudio(client, song, level, selectedNode(source).value_or(GdStudioNode::Auto));
        }
        auto official = client.get_song_play_url(song, AudioLevel::Standard, "mp3");
        if (official && !official->url.empty() && !official->free_trial) {
            return official;
        }
        if (fromGdStudio && level != AudioLevel::Standard) {
            return gdStudio(client, song, AudioLevel::Standard, selectedNode(source).value_or(GdStudioNode::Auto));
        }
        if (official && official->free_trial) {
            official->url.clear();
        }
        return official;
    }
}
