#pragma once

#include "Engine/world/Scene.h"
#include <filesystem>

namespace e999
{
    class D3D12Device;
    class D3D12CommandContext;
    class TextureStreamer;

    class ModelLoader
    {
    public:
        // With a streamer, non-alpha-tested textures are requested asynchronously: material
        // slots start empty and record their TextureRequest (see TextureStreamer::Apply).
        static Scene Load(const D3D12Device& device, D3D12CommandContext& context,
            const std::filesystem::path& path, TextureStreamer* streamer = nullptr);
    };
}
