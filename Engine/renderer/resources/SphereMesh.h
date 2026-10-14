#pragma once

#include "Mesh.h"
#include <memory>

namespace e999
{
    struct SphereMesh
    {
        static std::shared_ptr<Mesh> Create(const D3D12Device& device, D3D12CommandContext& context,
            unsigned rings = 128, unsigned segments = 256);
    };
}
