#pragma once
#include <DirectXMath.h>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace e999
{
    // Particle systems (B-3). Simulation: PhysX GPU PBD particles (fluid or granular, colliding
    // with the scene's rigid bodies); without CUDA a CPU ballistic integrator with ray-cast
    // collisions. Rendering: each live particle is an octahedron (RT rebuilds its BLAS, Raster draws a vertex stream)
    // every frame. Limits: 8 systems, 65536 particles in total.
    struct ParticleSystemSettings
    {
        static constexpr unsigned MaxSystems = 8, MaxTotalParticles = 65536;
        std::string name;
        unsigned capacity = 4096;          // 16..65536
        float radius = 0.05f;              // 0.005..1 m
        std::array<float, 3> color{ 1, 1, 1 };
        float emissive = 0;                // 0..1000, glow without casting light
        float roughness = 0.4f, metallic = 0;
        bool fluid = false;                // PBD fluid density constraints (water) vs granular
        float lifetime = 5;                // 0.05..600 s
        float viscosity = 0.01f, cohesion = 0.01f; // PBD material, 0..10
        bool stains = false;               // particles that come to rest become stains (SurfaceEffects)
        bool operator==(const ParticleSystemSettings& o) const
        {
            return name == o.name && capacity == o.capacity && radius == o.radius && color == o.color && emissive == o.emissive && roughness == o.roughness
                && metallic == o.metallic && fluid == o.fluid && lifetime == o.lifetime && viscosity == o.viscosity && cohesion == o.cohesion && stains == o.stains;
        }
        bool operator!=(const ParticleSystemSettings& o) const { return !(*this == o); }
    };
    struct ParticleEmit
    {
        std::string system;
        std::array<float, 3> position{}, velocity{};
        unsigned count = 1;                // 1..65536 per command
        float spread = 0.2f;               // random position/velocity jitter 0..100
    };
    // Cloth (P5): simulated vertices of one model part, in that part's mesh space and vertex order (one entry per mesh
    // vertex). Physics updates it in place; Raster draws these positions / normals instead of the mesh's, RT deforms the
    // part's BLAS from them (previous = last step, for motion vectors).
    struct ClothDeformation
    {
        std::vector<DirectX::XMFLOAT3> positions, previous, normals;
        std::uint64_t revision = 0;
        // Torn cloth: the mesh index list with torn triangles made degenerate (empty = the mesh's own); topology counts changes.
        std::vector<std::uint32_t> indices;std::uint64_t topology = 0;
    };
    // Simulation output consumed by the renderer (shared pointer, updated in place).
    struct ParticleCloud
    {
        ParticleSystemSettings settings;
        std::vector<DirectX::XMFLOAT4> positions; // xyz, w = 1 alive / 0 free
        std::vector<DirectX::XMFLOAT4> previous;  // previous-step positions (motion vectors)
        unsigned alive = 0;
        std::uint64_t revision = 0;
    };
}
