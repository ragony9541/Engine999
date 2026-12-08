#pragma once

#include "Engine/renderer/D3D12/D3D12Buffer.h"
#include "Engine/renderer/GraphicsContext.h"
#include <d3d11.h>
#include <cstdint>
#include <DirectXMath.h>
#include <vector>
#include <memory>
#include "Engine/assets/E999File.h"

namespace e999
{
    struct MeshVertex
    {
        float position[3];
        float color[4];
        float normal[3];
        float uv[2];
        std::uint32_t joints[4]{};float weights[4]{};
        // C-10: UV tangent (xyz, w = +-1) from glTF / MikkTSpace; w = 0 means none, and the
        // renderers derive the tangent from screen / triangle UV derivatives instead.
        float tangent[4]{};
    };
    static_assert(sizeof(MeshVertex) == 96, "RT shaders read vertex attributes at fixed byte offsets (tangent at 80).");

    struct MorphVertex {float position[MaxMorphTargets][3]{},normal[MaxMorphTargets][3]{};};
    // Reorders triangles so that runs of Mesh::ClusterTriangles are spatially compact (coarse Morton
    // cells, original order kept inside a cell for vertex reuse). Large static meshes are loaded in
    // this order so the raster renderer can cull them per cluster.
    void SpatialTriangleOrder(const std::vector<MeshVertex>& vertices, std::vector<std::uint32_t>& indices);
    class Mesh
    {
    public:
        // device and context: the same backend (D3D12: default-heap buffers; D3D11: immutable buffers).
        Mesh(const GraphicsDevice& device, GraphicsContext& context,
            const std::vector<MeshVertex>& vertices, const std::vector<std::uint16_t>& indices);
        Mesh(const GraphicsDevice& device, GraphicsContext& context,
            const std::vector<MeshVertex>& vertices, const std::vector<std::uint32_t>& indices,
            const std::vector<std::vector<std::uint32_t>>& lodIndices = {});
        // LOD of base: base's vertex and index buffers (shared, not copied), drawing indices, stored in base's index
        // buffer from firstIndex on (lodIndices above); vertices are base's source vertices (cluster bounds).
        // Bounds are base's.
        Mesh(const Mesh& base, const std::vector<MeshVertex>& vertices, const std::vector<std::uint32_t>& indices, UINT firstIndex);
        void SetMorphs(const GraphicsDevice&,GraphicsContext&,const std::vector<MorphVertex>&);
        GraphicsBackend Backend() const { return m_Backend; }
        // D3D11 meshes: buffers and the index layout (D3D12 meshes use the views below).
        ID3D11Buffer* GetD3D11VertexBuffer() const { return m_D3D11Vertices.Get(); }
        ID3D11Buffer* GetD3D11IndexBuffer() const { return m_D3D11Indices.Get(); }
        ID3D11Buffer* GetD3D11MorphBuffer() const { return m_D3D11Morphs.Get(); }
        bool HasMorphs() const { return m_HasMorphs; }
        DXGI_FORMAT GetIndexFormat() const { return m_IndexFormat; }
        UINT GetIndexOffset() const { return m_IndexOffset; } // bytes (LODs)
        D3D12_VERTEX_BUFFER_VIEW GetMorphView()const;
        void SetBounds(const std::vector<MeshVertex>& vertices){ComputeBounds(vertices);}
        D3D12_VERTEX_BUFFER_VIEW GetVertexView() const;
        D3D12_INDEX_BUFFER_VIEW GetIndexView() const;
        bool IsVisible(DirectX::FXMMATRIX localToClip, float windStrength) const;
        // Index ranges of ClusterTriangles triangles with their bounds; empty for meshes under two clusters.
        struct Cluster { UINT firstIndex, indexCount; DirectX::XMFLOAT3 minimum, maximum; };
        static constexpr UINT ClusterTriangles = 8192;
        const std::vector<Cluster>& GetClusters() const { return m_Clusters; }
        bool IsClusterVisible(const Cluster& cluster, DirectX::FXMMATRIX localToClip, float windStrength) const;
        UINT GetIndexCount() const { return m_IndexCount; }
        UINT GetVertexCount() const { return m_VertexBytes / static_cast<UINT>(sizeof(MeshVertex)); } // whole buffer (LODs share it)
        ID3D12Resource* GetVertexResource() const { return m_VertexBuffer->GetResource(); }
        ID3D12Resource* GetMorphResource()const{return m_MorphBuffer->GetResource();}
        ID3D12Resource* GetIndexResource() const { return m_IndexBuffer->GetResource(); }
        const DirectX::XMFLOAT3& GetMinimum() const { return m_Min; }
        const DirectX::XMFLOAT3& GetMaximum() const { return m_Max; }
        void SetNativeCurveVertices(const D3D12Device&,D3D12CommandContext&,const std::vector<MeshVertex>&);
        bool HasNativeCurves()const{return m_NativeCurveVertices!=nullptr;}
        // CPU copy kept for RT cluster LOD (C-8): static meshes with at least LodMinimumTriangles.
        static constexpr UINT LodMinimumTriangles = 4096;
        void SetSourceData(std::shared_ptr<const std::vector<MeshVertex>> vertices,std::shared_ptr<const std::vector<std::uint32_t>> indices){m_SourceVertices=std::move(vertices);m_SourceIndices=std::move(indices);}
        const std::shared_ptr<const std::vector<MeshVertex>>& SourceVertices()const{return m_SourceVertices;}
        const std::shared_ptr<const std::vector<std::uint32_t>>& SourceIndices()const{return m_SourceIndices;}
        D3D12_VERTEX_BUFFER_VIEW GetNativeCurveView()const;
        ID3D12Resource* GetNativeCurveResource()const{return m_NativeCurveVertices?m_NativeCurveVertices->GetResource():nullptr;}

    private:
        void ComputeBounds(const std::vector<MeshVertex>& vertices);
        void CreateBuffers(const GraphicsDevice& device, GraphicsContext& context, const void* vertices, UINT vertexBytes, const void* indices, UINT indexBytes);
        template<class Index> void BuildClusters(const std::vector<MeshVertex>& vertices, const std::vector<Index>& indices, UINT clusterTriangles = ClusterTriangles);
        bool IsBoxVisible(DirectX::XMFLOAT3 low, DirectX::XMFLOAT3 high, DirectX::FXMMATRIX localToClip, float windStrength) const;
        DirectX::XMFLOAT3 m_Min{}, m_Max{};
        std::vector<Cluster> m_Clusters;
        std::unique_ptr<D3D12Buffer> m_NativeCurveVertices;
        std::shared_ptr<const D3D12Buffer> m_MorphBuffer;bool m_HasMorphs=false; // meshes without morphs share one zero buffer per device
        std::shared_ptr<const std::vector<MeshVertex>> m_SourceVertices;std::shared_ptr<const std::vector<std::uint32_t>> m_SourceIndices;
        std::shared_ptr<const D3D12Buffer> m_VertexBuffer; // shared by the mesh's LODs
        std::shared_ptr<const D3D12Buffer> m_IndexBuffer; // also holds the LODs' indices
        UINT m_IndexOffset = 0; // bytes (LODs)
        GraphicsBackend m_Backend = GraphicsBackend::D3D12;
        UINT m_VertexBytes = 0, m_IndexBytes = 0; // whole buffers (shared with LODs)
        Microsoft::WRL::ComPtr<ID3D11Buffer> m_D3D11Vertices, m_D3D11Indices, m_D3D11Morphs;
        UINT m_IndexCount;
        DXGI_FORMAT m_IndexFormat = DXGI_FORMAT_R16_UINT;
    };
}

