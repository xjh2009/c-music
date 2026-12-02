#pragma once

#include <optional>
#include <string>

namespace WindowsUpdate {
    enum class State { Idle, Checking, Latest, Available, Downloading, Restarting, Failed };

    void check(bool manual);
    void install();
    void poll();
    void stop();
    State state();
    const std::string& latestVersion();
    std::optional<int> handleStartup();
}
