#pragma once

#include "app/music/MusicSearch.h"

namespace SongRecognition {
    enum class State { Idle, Permission, Consent, Recording, Matching, Found, NoMatch, Failed };

    void start();
    void poll();
    void cancel();
    State state();
    float progress();
    const std::string& problem();
    const std::vector<MusicSearch::Song>& songs();
}
