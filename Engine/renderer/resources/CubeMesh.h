#pragma once

#include <array>
#include "Mesh.h"
#include <cstdint>

namespace e999
{
    using CubeVertex = MeshVertex;

    struct CubeMesh
    {
        static const std::array<CubeVertex, 24> Vertices;
        static const std::array<std::uint16_t, 36> Indices;
    };
}


