#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace e999
{
    enum class TextureColorSpace { SRGB, Linear };

    struct ImageData
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> pixels;

        static ImageData Load(const std::filesystem::path& path);
        std::vector<ImageData> GenerateMipChain(TextureColorSpace colorSpace, float alphaCutoff = 0.0f) const;
    };
}

