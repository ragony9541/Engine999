#pragma once

#include <filesystem>
#include <vector>

namespace e999
{
    struct HdrImage
    {
        int width = 0, height = 0;
        std::vector<float> pixels;
        static HdrImage Load(const std::filesystem::path& path);
    };
}
