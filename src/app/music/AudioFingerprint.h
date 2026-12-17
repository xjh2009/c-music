#pragma once

#include <span>
#include <string>

namespace AudioFingerprint {
    constexpr int SAMPLE_RATE = 8000;
    std::string encode(std::span<const float> samples);
}
