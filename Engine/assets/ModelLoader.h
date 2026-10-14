#pragma once

#include "Engine/world/Scene.h"
#include <filesystem>

namespace e999
{
    class D3D12Device;
    class D3D12CommandContext;

    class ModelLoader
    {
    public:
        static Scene Load(const D3D12Device& device, D3D12CommandContext& context,
            const std::filesystem::path& path);
    };
}
