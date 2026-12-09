#include "Mesh.h"
#include "Engine/renderer/D3D11/D3D11Context.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include <string>
#include <limits>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <stdexcept>
#include <map>
#include <mutex>

namespace e999
{
    void Mesh::SetNativeCurveVertices(const D3D12Device& device,D3D12CommandContext& context,const std::vector<MeshVertex>& endpoints){
        if(endpoints.empty()||endpoints.size()%2||endpoints.size()>200000)throw std::invalid_argument("Native curves require 1..100000 endpoint pairs.");
        for(const auto& endpoint:endpoints){for(float position:endpoint.position)if(!std::isfinite(position))throw std::invalid_argument("Nonfinite native curve endpoint.");if(!std::isfinite(endpoint.uv[1])||endpoint.uv[1]<.00001f||endpoint.uv[1]>1)throw std::invalid_argument("Invalid native curve radius.");}
        for(size_t i=0;i<endpoints.size();i+=2){double lengthSquared=0;for(unsigned axis=0;axis<3;++axis){double delta=double(endpoints[i+1].position[axis])-endpoints[i].position[axis];lengthSquared+=delta*delta;}if(lengthSquared<1e-12)throw std::invalid_argument("Zero length native curve segment.");}
        auto data=std::make_unique<D3D12Buffer>(device,context,endpoints.data(),UINT(endpoints.size()*sizeof(MeshVertex)),D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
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

    void Mesh::CreateBuffers(const GraphicsDevice& device, GraphicsContext& context, const void* vertices, UINT vertexBytes, const void* indices, UINT indexBytes)
    {
        if (device.Backend() != context.Backend()) throw std::invalid_argument("Mesh device and context use different graphics APIs.");
        m_Backend = device.Backend();
        m_VertexBytes = vertexBytes;
        m_IndexBytes = indexBytes;
        if (m_Backend == GraphicsBackend::D3D11)
        {
            auto& d3d11 = D3D11Context::From(context);
            m_D3D11Vertices = d3d11.CreateImmutableBuffer(vertices, vertexBytes, D3D11_BIND_VERTEX_BUFFER);
            m_D3D11Indices = d3d11.CreateImmutableBuffer(indices, indexBytes, D3D11_BIND_INDEX_BUFFER);
            return;
        }
        const auto& d3d12 = D3D12Device::From(device);
        auto& list = D3D12CommandContext::From(context);
        m_VertexBuffer = std::make_shared<const D3D12Buffer>(d3d12, list, vertices, vertexBytes, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        m_IndexBuffer = std::make_shared<const D3D12Buffer>(d3d12, list, indices, indexBytes, D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }

    Mesh::Mesh(const GraphicsDevice& device, GraphicsContext& context,
        const std::vector<MeshVertex>& vertices, const std::vector<std::uint16_t>& indices)
        : m_IndexCount(static_cast<UINT>(indices.size()))
    {
        CreateBuffers(device, context, vertices.data(), VertexBytes(vertices, indices), indices.data(), static_cast<UINT>(indices.size() * sizeof(std::uint16_t)));
        ComputeBounds(vertices);BuildClusters(vertices,indices);SetMorphs(device,context,{});
    }

    Mesh::Mesh(const GraphicsDevice& device, GraphicsContext& context,
        const std::vector<MeshVertex>& vertices, const std::vector<std::uint32_t>& indices,
        const std::vector<std::vector<std::uint32_t>>& lodIndices)
        : m_IndexCount(static_cast<UINT>(indices.size())), m_IndexFormat(DXGI_FORMAT_R32_UINT)
    {
        const UINT vertexBytes = VertexBytes(vertices, indices);
        if (lodIndices.empty())
            CreateBuffers(device, context, vertices.data(), vertexBytes, indices.data(), static_cast<UINT>(indices.size() * sizeof(std::uint32_t)));
        else
        {
            // LOD index lists follow the mesh's own indices in one buffer (one resource per mesh, not per level).
            std::vector<std::uint32_t> joined(indices);
            for (const auto& lod : lodIndices)
            {
                if (lod.empty() || lod.size() % 3 || *std::max_element(lod.begin(), lod.end()) >= vertices.size())
                    throw std::invalid_argument("LOD indices out of range.");
                joined.insert(joined.end(), lod.begin(), lod.end());
            }
            if (joined.size() > UINT_MAX / sizeof(std::uint32_t)) throw std::invalid_argument("Mesh is too large.");
            CreateBuffers(device, context, vertices.data(), vertexBytes, joined.data(), static_cast<UINT>(joined.size() * sizeof(std::uint32_t)));
        }
        ComputeBounds(vertices);BuildClusters(vertices,indices);SetMorphs(device,context,{});
    }    Mesh::Mesh(const Mesh& base, const std::vector<MeshVertex>& vertices, const std::vector<std::uint32_t>& indices, UINT firstIndex)
        : m_Min(base.m_Min), m_Max(base.m_Max), m_MorphBuffer(base.m_MorphBuffer), m_HasMorphs(base.m_HasMorphs),
        m_VertexBuffer(base.m_VertexBuffer), m_IndexBuffer(base.m_IndexBuffer), m_IndexOffset(firstIndex * UINT(sizeof(std::uint32_t))),
        m_IndexCount(static_cast<UINT>(indices.size())), m_IndexFormat(DXGI_FORMAT_R32_UINT), m_Backend(base.m_Backend),
        m_VertexBytes(base.m_VertexBytes), m_IndexBytes(base.m_IndexBytes), m_D3D11Vertices(base.m_D3D11Vertices), m_D3D11Indices(base.m_D3D11Indices), m_D3D11Morphs(base.m_D3D11Morphs)
    {
        if (base.m_IndexFormat != DXGI_FORMAT_R32_UINT || base.m_IndexOffset || indices.empty() || indices.size() % 3
            || vertices.size() * sizeof(MeshVertex) != base.m_VertexBytes
            || (UINT64(firstIndex) + indices.size()) * sizeof(std::uint32_t) > base.m_IndexBytes)
            throw std::invalid_argument("LOD must lie in the base mesh's index buffer.");
        // As many clusters as the base (the simplified triangles keep the base's spatial order).
        const size_t triangles = indices.size() / 3, clusters = base.m_Clusters.size();
        BuildClusters(vertices,indices,clusters ? static_cast<UINT>(std::max<size_t>(256,(triangles+clusters-1)/clusters)) : ClusterTriangles);
    }    template<class Index> void Mesh::BuildClusters(const std::vector<MeshVertex>& vertices, const std::vector<Index>& indices, UINT clusterTriangles)
    {
        const size_t triangles=indices.size()/3;
        if (triangles<2*clusterTriangles) return;
        for (size_t first=0;first<triangles;first+=clusterTriangles)
        {
            const size_t count=std::min<size_t>(clusterTriangles,triangles-first);
            Cluster cluster{static_cast<UINT>(first*3),static_cast<UINT>(count*3),{FLT_MAX,FLT_MAX,FLT_MAX},{-FLT_MAX,-FLT_MAX,-FLT_MAX}};
            for (size_t i=first*3;i<(first+count)*3;++i)
            {
                const float* p=vertices[indices[i]].position;
                cluster.minimum={std::min(cluster.minimum.x,p[0]),std::min(cluster.minimum.y,p[1]),std::min(cluster.minimum.z,p[2])};
                cluster.maximum={std::max(cluster.maximum.x,p[0]),std::max(cluster.maximum.y,p[1]),std::max(cluster.maximum.z,p[2])};
            }
            m_Clusters.push_back(cluster);
        }
    }
    void SpatialTriangleOrder(const std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices)
    {
        const size_t triangles=indices.size()/3;
        if (triangles<2*Mesh::ClusterTriangles || vertices.empty()) return;
        float low[3]={FLT_MAX,FLT_MAX,FLT_MAX},high[3]={-FLT_MAX,-FLT_MAX,-FLT_MAX};
        for (const auto& v:vertices) for (int a=0;a<3;++a){low[a]=std::min(low[a],v.position[a]);high[a]=std::max(high[a],v.position[a]);}
        // 5 bits per axis (32768 cells): fine enough for clusters, coarse enough to keep source order.
        const auto spread=[](std::uint32_t v){v&=31u;v=(v|(v<<8))&0x0300F00Fu;v=(v|(v<<4))&0x030C30C3u;v=(v|(v<<2))&0x09249249u;return v;};
        std::vector<std::pair<std::uint32_t,std::uint32_t>> keys(triangles);
        for (size_t t=0;t<triangles;++t)
        {
            std::uint32_t cell[3];
            for (int a=0;a<3;++a)
            {
                const float centre=(vertices[indices[t*3]].position[a]+vertices[indices[t*3+1]].position[a]+vertices[indices[t*3+2]].position[a])/3;
                const float extent=high[a]-low[a];
                cell[a]=extent>0?std::min(31u,static_cast<std::uint32_t>((centre-low[a])/extent*32)):0u;
            }
            keys[t]={spread(cell[0])|(spread(cell[1])<<1)|(spread(cell[2])<<2),static_cast<std::uint32_t>(t)};
        }
        std::stable_sort(keys.begin(),keys.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        std::vector<std::uint32_t> ordered(indices.size());
        for (size_t t=0;t<triangles;++t) std::copy_n(indices.begin()+keys[t].second*3,3,ordered.begin()+t*3);
        indices.swap(ordered);
    }
    void Mesh::SetMorphs(const GraphicsDevice& graphicsDevice,GraphicsContext& graphicsContext,const std::vector<MorphVertex>& vertices){
        if(graphicsDevice.Backend()==GraphicsBackend::D3D11){
            // D3D11: meshes without morphs bind no morph stream (the renderer binds a shared zero buffer).
            m_HasMorphs=!vertices.empty();m_D3D11Morphs.Reset();
            if(m_HasMorphs)m_D3D11Morphs=D3D11Context::From(graphicsContext).CreateImmutableBuffer(vertices.data(),UINT(vertices.size()*sizeof(MorphVertex)),D3D11_BIND_VERTEX_BUFFER);
            return;}
        const auto& device=D3D12Device::From(graphicsDevice);auto& context=D3D12CommandContext::From(graphicsContext);
        constexpr auto state=D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;m_HasMorphs=!vertices.empty();
        if(m_HasMorphs){m_MorphBuffer=std::make_shared<D3D12Buffer>(device,context,vertices.data(),UINT(vertices.size()*sizeof(MorphVertex)),state);return;}
        // One zero buffer per device for every mesh without morphs (a level of 9000 meshes made 9000 of them).
        static std::mutex mutex;static std::map<ID3D12Device*,std::weak_ptr<const D3D12Buffer>> zeros;std::lock_guard lock(mutex);
        auto& shared=zeros[device.GetDevice()];if(auto existing=shared.lock()){m_MorphBuffer=std::move(existing);return;}
        MorphVertex zero{};auto created=std::make_shared<const D3D12Buffer>(device,context,&zero,UINT(sizeof(zero)),state);shared=created;m_MorphBuffer=std::move(created);}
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
        return IsBoxVisible(m_Min,m_Max,localToClip,windStrength);
    }
    bool Mesh::IsClusterVisible(const Cluster& cluster, DirectX::FXMMATRIX localToClip, float windStrength) const
    {
        return IsBoxVisible(cluster.minimum,cluster.maximum,localToClip,windStrength);
    }
    bool Mesh::IsBoxVisible(DirectX::XMFLOAT3 minimum, DirectX::XMFLOAT3 maximum, DirectX::FXMMATRIX localToClip, float windStrength) const
    {
        using namespace DirectX;
        // Wind sway grows with height above the mesh origin (whole-mesh top, so clusters bend like the mesh).
        const float height = std::max(m_Max.y+0.5f,0.0f);
        const float sway = std::clamp(windStrength,0.0f,0.5f)*height*height*1.25f;
        const XMFLOAT3 low{minimum.x-sway*0.35f,minimum.y,minimum.z-sway};
        const XMFLOAT3 high{maximum.x+sway*0.35f,maximum.y,maximum.z+sway};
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
        return { m_VertexBuffer->GetGpuAddress(), m_VertexBuffer->GetSizeInBytes(), sizeof(MeshVertex) };
    }

    D3D12_INDEX_BUFFER_VIEW Mesh::GetIndexView() const
    {
        return { m_IndexBuffer->GetGpuAddress() + m_IndexOffset, m_IndexCount * (m_IndexFormat == DXGI_FORMAT_R32_UINT ? 4u : 2u), m_IndexFormat };
    }
}
