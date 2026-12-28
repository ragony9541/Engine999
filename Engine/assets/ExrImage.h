#pragma once
#include <cstddef>
#include <filesystem>
#include <vector>
namespace e999 {
// Linear float RGBA OpenEXR image (single part; Y / RGB / RGBA channels, ZIP / PIZ / RLE /
// uncompressed). Non-finite values become 0.
struct ExrImage {int width=0,height=0;std::vector<float> rgba;};
ExrImage LoadExrImage(const std::filesystem::path&,std::size_t maxPixels=8192ull*8192);
}
namespace e999 { void SaveCinemaExr(const std::filesystem::path&,const float*,int,int,bool half=true); }
