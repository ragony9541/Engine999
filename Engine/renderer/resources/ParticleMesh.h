#pragma once
#include "Mesh.h"
#include <memory>

namespace e999
{
    class D3D12Device;
    class D3D12CommandContext;

    // Octahedron template for a particle cloud: 6 vertices / 8 triangles per particle. Vertex
    // positions hold the unit offset direction (also the smooth normal); the RT particle pass
    // writes position = particle centre + direction * radius into the deformed vertex buffer.
    std::shared_ptr<Mesh> CreateParticleMesh(const D3D12Device& device, D3D12CommandContext& context, unsigned capacity);
    constexpr unsigned ParticleVerticesPerParticle = 6, ParticleTrianglesPerParticle = 8;
}
