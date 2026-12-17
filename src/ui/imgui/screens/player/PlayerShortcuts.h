#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace PlayerShortcuts {

    enum Action { Previous, Next, VolumeUp, VolumeDown, Toggle, Count };

    const char* label(Action action);
    int binding(Action action);
    void setBinding(Action action, int combo);
    void reset(Action action);
    void frame();

#if defined(_WIN32)
    void start(HWND window);
    bool handle(int id);
    void stop();
#else
    void start();
#endif
}
