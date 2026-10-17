#include "Mesh.h"
#include <string>
#include <limits>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace e999
{
    void Mesh::SetNativeCurveVertices(const D3D12Device& device,D3D12CommandContext& context,const std::vector<MeshVertex>& endpoints){
        if(endpoints.empty()||endpoints.size()%2||endpoints.size()>200000)throw std::invalid_argument("Native curves require 1..100000 endpoint pairs.");
        for(const auto& endpoint:endpoints){for(float position:endpoint.position)if(!std::isfinite(position))throw std::invalid_argument("Nonfinite native curve endpoint.");if(!std::isfinite(endpoint.uv[1])||endpoint.uv[1]<.00001f||endpoint.uv[1]>1)throw std::invalid_argument("Invalid native curve radius.");}
        for(size_t i=0;i<endpoints.size();i+=2){double lengthSquared=0;for(unsigned axis=0;axis<3;++axis){double delta=double(endpoints[i+1].position[axis])-endpoints[i].position[axis];lengthSquared+=delta*delta;}if(lengthSquared<1e-12)throw std::invalid_argument("Zero length native curve segment.");}
        auto data=std::make_unique<D3D12Buffer>(device,context,endpoints.data(),UINT(endpoints.size()*sizeof(MeshVertex)),D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        for(const auto& endpoint:endpoints){m_Min.x=std::min(m_Min.x,endpoint.position[0]-endpoint.uv[1]);m_Min.y=std::min(m_Min.y,endpoint.position[1]-endpoint.uv[1]);m_Min.z=std::min(m_Min.z,endpoint.position[2]-endpoint.uv[1]);m_Max.x=std::max(m_Max.x,endpoint.position[0]+endpoint.uv[1]);m_Max.y=std::max(m_Max.y,endpoint.position[1]+endpoint.uv[1]);m_Max.z=std::max(m_Max.z,endpoint.position[2]+endpoint.uv[1]);}
        m_NativeCurveVertices=std::move(data);
    }
    D3D12_VERTEX_BUFFER_VIEW Mesh::GetNativeCurveView()const{
        if(!m_NativeCurveVertices)return {};
        return {m_NativeCurveVertices->GetGpuAddress(),m_NativeCurveVertices->GetSizeInBytes(),sizeof(MeshVertex)};
    }
    namespace
    {
        template<class Index> UINT VertexBytes(const std::vector<MeshVertex>& vertices, const std::vector<Index>& indices)
        {
            if (vertices.empty() || indices.empty() || indices.size() % 3 != 0)
                throw std::invalid_argument("Mesh requires vertices and triangle indices.");
            if (vertices.size() > UINT_MAX / sizeof(MeshVertex) || indices.size() > UINT_MAX / sizeof(Index))
                throw std::invalid_argument("Mesh is too large.");
            for (const auto& vertex : vertices)
                for (float value : vertex.position)
                    if (!std::isfinite(value)) throw std::invalid_argument("Non-finite mesh position.");
            for (auto index : indices)
                if (index >= vertices.size())
                    throw std::invalid_argument("Mesh index " + std::to_string(index) + " is out of range (" + std::to_string(vertices.size()) + " vertices).");
            return static_cast<UINT>(vertices.size() * sizeof(MeshVertex));
        }
    }

    Mesh::Mesh(const D3D12Device& device, D3D12CommandContext& context,
        const std::vector<MeshVertex>& vertices, const std::vector<std::uint16_t>& indices)
        : m_VertexBuffer(device, context, vertices.data(), VertexBytes(vertices, indices), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        m_IndexBuffer(device, context, indices.data(), static_cast<UINT>(indices.size() * sizeof(std::uint16_t)), D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        m_IndexCount(static_cast<UINT>(indices.size()))
    {
        ComputeBounds(vertices);SetMorphs(device,context,{});
    }

    Mesh::Mesh(const D3D12Device& device, D3D12CommandContext& context,
        const std::vector<MeshVertex>& vertices, const std::vector<std::uint32_t>& indices)
        : m_VertexBuffer(device, context, vertices.data(), VertexBytes(vertices, indices), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        m_IndexBuffer(device, context, indices.data(), static_cast<UINT>(indices.size() * sizeof(std::uint32_t)), D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        m_IndexCount(static_cast<UINT>(indices.size())), m_IndexFormat(DXGI_FORMAT_R32_UINT)
    {
        ComputeBounds(vertices);SetMorphs(device,context,{});
    }
    void Mesh::SetMorphs(const D3D12Device& device,D3D12CommandContext& context,const std::vector<MorphVertex>& vertices){MorphVertex zero{};m_HasMorphs=!vertices.empty();m_MorphBuffer=std::make_unique<D3D12Buffer>(device,context,vertices.empty()?&zero:vertices.data(),UINT(vertices.empty()?sizeof(zero):vertices.size()*sizeof(MorphVertex)),D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);}
    D3D12_VERTEX_BUFFER_VIEW Mesh::GetMorphView()const{return {m_MorphBuffer->GetGpuAddress(),m_MorphBuffer->GetSizeInBytes(),m_HasMorphs?UINT(sizeof(MorphVertex)):0};}
    void Mesh::ComputeBounds(const std::vector<MeshVertex>& vertices)
    {
        m_Min = m_Max = {vertices[0].position[0],vertices[0].position[1],vertices[0].position[2]};
        for (const auto& vertex : vertices)
        {
            m_Min.x = std::min(m_Min.x,vertex.position[0]);
            m_Min.y = std::min(m_Min.y,vertex.position[1]);
            m_Min.z = std::min(m_Min.z,vertex.position[2]);
            m_Max.x = std::max(m_Max.x,vertex.position[0]);
            m_Max.y = std::max(m_Max.y,vertex.position[1]);
            m_Max.z = std::max(m_Max.z,vertex.position[2]);
        }
    }

    bool Mesh::IsVisible(DirectX::FXMMATRIX localToClip, float windStrength) const
    {
        using namespace DirectX;
        const float height = std::max(m_Max.y+0.5f,0.0f);
        const float sway = std::clamp(windStrength,0.0f,0.5f)*height*height*1.25f;
        const XMFLOAT3 low{m_Min.x-sway*0.35f,m_Min.y,m_Min.z-sway};
        const XMFLOAT3 high{m_Max.x+sway*0.35f,m_Max.y,m_Max.z+sway};
        unsigned outside = 63;
        for (unsigned corner=0;corner<8;++corner)
        {
            XMFLOAT4 p;
            XMStoreFloat4(&p,XMVector4Transform(XMVectorSet(corner&1 ? high.x : low.x,
                corner&2 ? high.y : low.y,corner&4 ? high.z : low.z,1),localToClip));
            const float margin = 0.0001f*std::max(1.0f,std::abs(p.w));
            unsigned mask = (p.x < -p.w-margin ? 1u : 0u) | (p.x > p.w+margin ? 2u : 0u)
                | (p.y < -p.w-margin ? 4u : 0u) | (p.y > p.w+margin ? 8u : 0u)
                | (p.z < -margin ? 16u : 0u) | (p.z > p.w+margin ? 32u : 0u);
            outside &= mask;
        }
        return outside == 0;
    }

    D3D12_VERTEX_BUFFER_VIEW Mesh::GetVertexView() const
    {
        return { m_VertexBuffer.GetGpuAddress(), m_VertexBuffer.GetSizeInBytes(), sizeof(MeshVertex) };
    }

    D3D12_INDEX_BUFFER_VIEW Mesh::GetIndexView() const
    {
        return { m_IndexBuffer.GetGpuAddress(), m_IndexBuffer.GetSizeInBytes(), m_IndexFormat };
    }
}
