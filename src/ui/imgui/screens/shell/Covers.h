#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace Covers {

    using Palette = std::array<uint32_t, 4>;
    constexpr int BLOB_COUNT = 3;

    struct Ambient {
        uint32_t base = 0;
        std::array<uint32_t, BLOB_COUNT> blobs{};
    };

    uint32_t texture(const std::string& url, int pixels);
    uint32_t texture(const std::string& url, int width, int height);
    uint32_t tint(const std::string& url, int pixels);
    Palette palette(const std::string& url);
    Ambient ambient(const std::string& url);
    void poll();
    void shutdown();
}
