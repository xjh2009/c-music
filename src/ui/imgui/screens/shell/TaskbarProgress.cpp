#include "ui/imgui/screens/shell/TaskbarProgress.h"

#if defined(_WIN32)
#include "app/player/Player.h"

#include <algorithm>
#include <cmath>

namespace {
    constexpr int PROGRESS_STEPS = 1000;
}

TaskbarProgress::TaskbarProgress(HWND window)
    : window(window), buttonCreated(RegisterWindowMessageW(L"TaskbarButtonCreated")) {
    apartment = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
}

TaskbarProgress::~TaskbarProgress() {
    stop();
    if (apartment) {
        CoUninitialize();
    }
}

bool TaskbarProgress::handle(UINT message) {
    if (buttonCreated == 0 || message != buttonCreated) {
        return false;
    }
    // Explorer sends this again if it recreates the taskbar button.
    if (taskbar != nullptr) {
        taskbar->Release();
        taskbar = nullptr;
    }
    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar)))) {
        if (FAILED(taskbar->HrInit())) {
            taskbar->Release();
            taskbar = nullptr;
        }
    }
    state = TBPF_NOPROGRESS;
    progress = -1;
    return true;
}

void TaskbarProgress::poll() {
    if (taskbar == nullptr) {
        return;
    }

    auto playback = Player::state();
    TBPFLAG desired = TBPF_NOPROGRESS;
    int value = -1;
    if (Player::current() != nullptr && playback != Player::State::Idle) {
        const double duration = Player::duration();
        if (playback == Player::State::Loading || (playback == Player::State::Playing && !(duration > 0.0))) {
            desired = TBPF_INDETERMINATE;
        } else if (std::isfinite(duration) && duration > 0.0) {
            const double position = Player::position();
            const double fraction = std::isfinite(position) ? std::clamp(position / duration, 0.0, 1.0) : 0.0;
            value = (int) std::lround(fraction * PROGRESS_STEPS);
            desired = playback == Player::State::Paused ? TBPF_PAUSED : TBPF_NORMAL;
        }
    }

    if (value >= 0 && value != progress) {
        if (FAILED(taskbar->SetProgressValue(window, value, PROGRESS_STEPS))) {
            return;
        }
        progress = value;
    }
    if (desired != state && SUCCEEDED(taskbar->SetProgressState(window, desired))) {
        state = desired;
    }
    if (value < 0) {
        progress = -1;
    }
}

void TaskbarProgress::stop() {
    if (taskbar == nullptr) {
        return;
    }
    taskbar->SetProgressState(window, TBPF_NOPROGRESS);
    taskbar->Release();
    taskbar = nullptr;
}
#endif
