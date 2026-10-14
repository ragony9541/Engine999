#include "SphereMesh.h"
#include <DirectXMath.h>
#include <cmath>
#include <stdexcept>

namespace e999
{
    std::shared_ptr<Mesh> SphereMesh::Create(const D3D12Device& device, D3D12CommandContext& context, unsigned rings, unsigned segments)
    {
        if (rings < 4 || segments < 8 || (std::uint64_t(rings)+1)*(std::uint64_t(segments)+1)>65536)
            throw std::invalid_argument("Sphere tessellation exceeds 16-bit vertex range.");
        std::vector<MeshVertex> vertices;
        std::vector<std::uint16_t> indices;
        for (unsigned int y = 0; y <= rings; ++y)
        {
            const float v = static_cast<float>(y) / rings;
            const float theta = v * DirectX::XM_PI;
            for (unsigned int x = 0; x <= segments; ++x)
            {
                const float u = static_cast<float>(x) / segments;
                const float phi = u * DirectX::XM_2PI;
                const float nx = std::sin(theta) * std::cos(phi);
                const float ny = std::cos(theta);
                const float nz = std::sin(theta) * std::sin(phi);
                vertices.push_back({ { nx * 0.5f, ny * 0.5f, nz * 0.5f }, { 1, 1, 1, 1 }, { nx, ny, nz }, { u, v } });
            }
        }
        for (unsigned int y = 0; y < rings; ++y)
        {
            for (unsigned int x = 0; x < segments; ++x)
            {
                const auto a = static_cast<std::uint16_t>(y * (segments + 1) + x);
                const auto b = static_cast<std::uint16_t>(a + segments + 1);
                if (y > 0) indices.insert(indices.end(), { a, static_cast<std::uint16_t>(a + 1), b });
                if (y + 1 < rings) indices.insert(indices.end(), { static_cast<std::uint16_t>(a + 1), static_cast<std::uint16_t>(b + 1), b });
            }
        }
        return std::make_shared<Mesh>(device, context, vertices, indices);
    }
}
