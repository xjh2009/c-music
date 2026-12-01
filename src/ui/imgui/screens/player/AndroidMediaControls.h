#pragma once

namespace AndroidMediaControls {
#if defined(__ANDROID__)
    void poll();
    void stop();
#else
    inline void poll() {}
    inline void stop() {}
#endif
}
