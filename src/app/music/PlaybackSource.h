#pragma once

#include "app/music/MusicApi.h"

namespace PlaybackSource {

    enum class Mode { Auto, Official, Org, Xyz, MusicApi };

    Mode mode();
    void setMode(Mode value);
    MusicApi::Result<b_music_base_ncm::PlayUrlInfo> resolve(
            MusicApi::Client& client, std::int64_t song, b_music_base_ncm::AudioLevel level, Mode source,
            bool download = false);
    MusicApi::Result<b_music_base_ncm::PlayUrlInfo> recover(
            MusicApi::Client& client, std::int64_t song, b_music_base_ncm::AudioLevel level, Mode source,
            bool fromGdStudio);
}
