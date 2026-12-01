#pragma once

#if defined(_WIN32)
#include "ui/imgui/screens/shell/BorderlessWindow.h"

namespace WindowsMediaControls {
    void start(HWND window);
    void poll();
    void stop();
}
#endif
