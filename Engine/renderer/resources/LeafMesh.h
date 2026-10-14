#pragma once

#include "Mesh.h"
#include <memory>

namespace e999
{
    struct LeafMesh
    {
        static std::shared_ptr<Mesh> Create(const D3D12Device& device, D3D12CommandContext& context);
    };
}
