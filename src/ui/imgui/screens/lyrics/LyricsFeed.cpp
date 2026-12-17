#include "ui/imgui/screens/lyrics/LyricsFeed.h"
#include "app/player/Player.h"
#include "ui/imgui/panel/UiRender.h"

namespace LyricsFeed {

    namespace {
        const Offline* source = nullptr;
    }

    void attach(const Offline* next) {
        source = next;
    }

    bool offline() {
        return source != nullptr;
    }

    double position() {
        return source != nullptr ? source->position : Player::position();
    }

    float delta() {
        return source != nullptr ? source->delta : UiRender::deltaTime();
    }

    const std::vector<Lyrics::Line>& lines() {
        return source != nullptr && source->lines != nullptr ? *source->lines : Lyrics::lines();
    }

    unsigned revision() {
        return source != nullptr ? source->revision : Lyrics::revision();
    }

    std::int64_t song() {
        return source != nullptr ? source->song : Lyrics::song();
    }

    bool synced() {
        return source != nullptr ? source->synced : Lyrics::synced();
    }

    bool translation(bool live) {
        return source != nullptr ? source->translation : live;
    }

    std::string title() {
        if (source != nullptr) {
            return source->title;
        }
        const MusicSearch::Song* song = Player::current();
        return song != nullptr ? song->name : std::string();
    }

    AudioPulse::Frame pulse() {
        if (source != nullptr) {
            return source->pulse != nullptr ? source->pulse->read() : AudioPulse::Frame();
        }
        return AudioPulse::read();
    }

    bool pitch(double from, double to, float& note) {
        const auto* tracker = source ? source->pitch : Player::pitch();
        return tracker && tracker->measure(from, to, note);
    }

    double pitchReach() {
        const auto* tracker = source ? source->pitch : Player::pitch();
        return tracker ? tracker->reach() : 0.0;
    }
}
