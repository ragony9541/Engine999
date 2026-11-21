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

    // displace: metres of real relief from each opaque material's height map (0 = off); subdivide: 0..4 levels before it.
    struct ConversionOptions { float displace = 0; unsigned subdivide = 2; };
    ConversionResult ConvertGlb(const std::filesystem::path& input, const std::filesystem::path& output, const ConversionOptions& options = {});
}
