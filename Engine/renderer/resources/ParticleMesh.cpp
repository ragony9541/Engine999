#include "ParticleMesh.h"
#include <stdexcept>

namespace e999
{
    std::shared_ptr<Mesh> CreateParticleMesh(const D3D12Device& device, D3D12CommandContext& context, unsigned capacity)
    {
        if (capacity == 0 || capacity > 65536) throw std::invalid_argument("Particle mesh capacity must be 1..65536.");
        static const float directions[6][3] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
        // Counter-clockwise seen from outside (LH): +x,+y,+z ... faces of the octahedron.
        static const std::uint32_t faces[8][3] = { {0,2,4},{4,2,1},{1,2,5},{5,2,0},{0,4,3},{4,1,3},{1,5,3},{5,0,3} };
        std::vector<MeshVertex> vertices(size_t(capacity) * ParticleVerticesPerParticle);
        std::vector<std::uint32_t> indices;indices.reserve(size_t(capacity) * ParticleTrianglesPerParticle * 3);
        for (unsigned particle = 0; particle < capacity; ++particle)
        {
            for (unsigned v = 0; v < ParticleVerticesPerParticle; ++v)
            {
                auto& vertex = vertices[size_t(particle) * ParticleVerticesPerParticle + v];
                for (int axis = 0; axis < 3; ++axis) { vertex.position[axis] = directions[v][axis]; vertex.normal[axis] = directions[v][axis]; }
                vertex.color[0] = vertex.color[1] = vertex.color[2] = vertex.color[3] = 1;
                vertex.uv[0] = .5f + .5f * directions[v][0]; vertex.uv[1] = .5f - .5f * directions[v][1];
            }
            for (const auto& face : faces) for (std::uint32_t corner : face) indices.push_back(particle * ParticleVerticesPerParticle + corner);
        }
        return std::make_shared<Mesh>(device, context, vertices, indices);
    }
}
