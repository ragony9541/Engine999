#pragma once

#include "Engine/world/Scene.h"
#include "E999File.h"
#include "HairCurves.h"
#include <filesystem>

namespace e999
{
    class D3D12Device;
    class D3D12CommandContext;
    class TextureStreamer;

    // CPU side of a model: the decoded .E999 file and its native hair curves (if any).
    struct ModelSource
    {
        ModelAsset asset;
        HairCurveData curves;
    };

    class ModelLoader
    {
    public:
        // With a streamer, non-alpha-tested textures are requested asynchronously: material
        // slots start empty and record their TextureRequest (see TextureStreamer::Apply).
        static Scene Load(const D3D12Device& device, D3D12CommandContext& context,
            const std::filesystem::path& path, TextureStreamer* streamer = nullptr);
        // File reading and decoding only (no GPU work); safe on a worker thread.
        static ModelSource Read(const std::filesystem::path& path);
        // GPU meshes, textures and materials from a source returned by Read (render thread).
        static Scene Build(const D3D12Device& device, D3D12CommandContext& context,
            const std::filesystem::path& path, const ModelSource& source, TextureStreamer* streamer = nullptr);
    };
}
