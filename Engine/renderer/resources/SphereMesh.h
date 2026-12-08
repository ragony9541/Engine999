#pragma once

#include "Mesh.h"
#include <memory>

namespace e999
{
    struct SphereMesh
    {
        static std::shared_ptr<Mesh> Create(const GraphicsDevice& device, GraphicsContext& context,
            unsigned rings = 128, unsigned segments = 256);
    };
}
