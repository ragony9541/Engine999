#pragma once
#include "ImageData.h"
#include <filesystem>

// BC7 texture cooking (A-3). A cooked texture is a DDS companion beside its source:
//   <source>.<srgb|linear>[.a<cutoff>].bc7.dds
// It holds the engine's own mip chain (sRGB-correct, alpha-coverage preserving)
// compressed to BC7, 1 byte per texel instead of 4. Texture::LoadFromFile uses a
// companion that is at least as new as its source and falls back to the source otherwise.
// D3D12 requires block-compressed top levels to be multiples of 4; other sizes stay RGBA8.
namespace e999::texturecook
{
    std::filesystem::path CompanionPath(const std::filesystem::path& source, TextureColorSpace colorSpace, float alphaCutoff);
    bool IsFresh(const std::filesystem::path& source, const std::filesystem::path& companion);
    bool CanCompress(std::uint32_t width, std::uint32_t height);
    // Writes the companion atomically (temp file + rename). Uses the D3D11 GPU BC7 encoder
    // when a hardware device is available, otherwise the (single-threaded) CPU encoder.
    // Returns false when the source size cannot be block-compressed.
    bool Cook(const std::filesystem::path& source, TextureColorSpace colorSpace, float alphaCutoff);
    // Editor: textures loaded without a fresh companion are cooked on a low-priority
    // worker thread; the next load uses the companion. E999_TEXTURE_COOK=0 disables it.
    void EnableBackgroundCooking(bool enabled);
    void QueueCook(const std::filesystem::path& source, TextureColorSpace colorSpace, float alphaCutoff);
    // Blocks until queued cooks finish (game export, tests). Returns the number of failures.
    unsigned WaitForBackgroundCooks();
}
