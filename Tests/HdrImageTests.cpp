#include "Engine/renderer/resources/HdrImage.h"
#include <fstream>
#include <iostream>
#include <algorithm>
#include <stdexcept>

int main(int argc, char** argv)
{
    try
    {
        if (argc != 3) throw std::runtime_error("Expected HDR path and test directory.");
        const auto image = e999::HdrImage::Load(std::filesystem::u8path(argv[1]));
        if (image.width != image.height * 2 || image.pixels.size() != static_cast<size_t>(image.width)*image.height*3
            || *std::max_element(image.pixels.begin(), image.pixels.end()) <= 1)
            throw std::runtime_error("HDR dynamic range or dimensions were lost.");
        const auto directory = std::filesystem::u8path(argv[2]);
        std::filesystem::create_directories(directory);
        const auto checkRejected = [&](const std::filesystem::path& file)
        {
            bool rejected = false;
            try { e999::HdrImage::Load(file); } catch (const std::exception&) { rejected = true; }
            if (!rejected) throw std::runtime_error("Invalid HDR accepted.");
        };
        const auto bad = directory / "invalid.hdr";
        { std::ofstream file(bad, std::ios::binary); file << "not an HDR"; }
        checkRejected(bad);
        { std::ofstream file(bad, std::ios::binary);
          file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 512 +X 1024\n"; }
        checkRejected(bad);
        { std::ofstream file(bad, std::ios::binary);
          file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 8192 +X 16384\n"; }
        checkRejected(bad);
        std::cout << "HDR range preserved; invalid and truncated files rejected.\n";
        return 0;
    }
    catch (const std::exception& error) { std::cerr << error.what() << "\n"; return 1; }
}
