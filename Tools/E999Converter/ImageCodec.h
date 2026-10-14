#pragma once
#include <filesystem>
#include <vector>
#include <cstdint>
#include <cstddef>

namespace e999
{
    struct ConverterImage
    {
        unsigned int width = 0, height = 0;
        std::vector<std::uint8_t> pixels;
    };
    ConverterImage DecodeImage(const void* bytes, std::size_t size);
    void SavePng(const std::filesystem::path& path, const ConverterImage& image);
}
