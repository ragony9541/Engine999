#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
namespace e999 {
// CPU-owned inference inputs. GPU upload and material binding are separate.
// The constants layout is pinned to RTXNTC 0.10.0 GenericInt8.
struct NtcLatentMip {
    unsigned width=0,height=0,layer=0,mip=0;
    std::size_t rowPitch=0;
    std::vector<std::uint8_t> bytes;
};
struct NtcChannelGroup {
    std::string name;
    unsigned firstChannel=0,channels=0,rgbColorSpace=0,alphaColorSpace=0;
};
struct NtcAsset {
    unsigned width=0,height=0,mips=0,channels=0;
    unsigned latentWidth=0,latentHeight=0,latentLayers=0,latentMips=0;
    std::array<std::uint8_t,336> constants{};
    std::vector<std::uint8_t> weights;
    std::vector<NtcLatentMip> latents;
    std::vector<NtcChannelGroup> textures;
    static NtcAsset Load(const std::filesystem::path& file,const std::filesystem::path& library);
};
}
