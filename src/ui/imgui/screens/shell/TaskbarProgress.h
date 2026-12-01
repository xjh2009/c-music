#pragma once

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shobjidl.h>

class TaskbarProgress {
public:
    explicit TaskbarProgress(HWND window);
    ~TaskbarProgress();
    TaskbarProgress(const TaskbarProgress&) = delete;
    TaskbarProgress& operator=(const TaskbarProgress&) = delete;

    bool handle(UINT message);
    void poll();
    void stop();

private:
    HWND window;
    UINT buttonCreated;
    ITaskbarList3* taskbar = nullptr;
    bool apartment = false;
    TBPFLAG state = TBPF_NOPROGRESS;
    int progress = -1;
};
#endif
