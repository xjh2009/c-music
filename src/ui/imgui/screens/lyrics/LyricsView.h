#pragma once

namespace LyricsAppearance { struct Options; }

namespace LyricsView {

    void draw(float x, float y, float w, float h, float alpha, bool blocked, const LyricsAppearance::Options& options);
    void reset();
}
