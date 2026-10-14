#include "LeafMesh.h"

namespace e999
{
    std::shared_ptr<Mesh> LeafMesh::Create(const D3D12Device& device, D3D12CommandContext& context)
    {
        std::vector<MeshVertex> vertices;
        std::vector<std::uint16_t> indices;
        constexpr int columns = 4, rows = 16;
        for (int y = 0; y <= rows; ++y)
            for (int x = 0; x <= columns; ++x)
            {
                const float u = static_cast<float>(x)/columns;
                const float v = static_cast<float>(y)/rows;
                vertices.push_back({{u-0.5f,v-0.5f,0},{1,1,1,1},{0,0,-1},{u,1-v}});
            }
        for (int y = 0; y < rows; ++y)
            for (int x = 0; x < columns; ++x)
            {
                const auto a = static_cast<std::uint16_t>(y*(columns+1)+x);
                const auto b = static_cast<std::uint16_t>(a+columns+1);
                const auto c = static_cast<std::uint16_t>(b+1);
                const auto d = static_cast<std::uint16_t>(a+1);
                indices.insert(indices.end(), {a,b,c,a,c,d});
            }
        return std::make_shared<Mesh>(device, context, vertices, indices);
    }
}
