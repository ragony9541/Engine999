#pragma once
#include <filesystem>
#include <string>
#include <vector>
#include <cstddef>

namespace e999
{
    struct ConversionResult
    {
        std::size_t meshes = 0;
        std::size_t materials = 0;
        std::size_t objects = 0;
        std::vector<std::string> warnings;
    };

    ConversionResult ConvertGlb(const std::filesystem::path& input, const std::filesystem::path& output);
}
