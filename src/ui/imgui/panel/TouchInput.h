#pragma once

#include <cstdint>

namespace TouchInput {

#if defined(__ANDROID__)
    enum class Phase { Down, Move, Up, Cancel };

    void finger(Phase phase, std::uint64_t device, std::uint64_t id, float x, float y, float density,
                std::uint64_t now);
    void poll(std::uint64_t now);
    void cancel();
    void beginLayout();
    void endLayout();
    bool dragCancelled();
    bool scrolling();
    void dragArea(float x, float y, float w, float h);
#else
    inline void dragArea(float, float, float, float) {}
    inline bool dragCancelled() { return false; }
    inline bool scrolling() { return false; }
#endif
}
