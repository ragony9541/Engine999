#pragma once

#include "Engine/renderer/D3D12/D3D12Buffer.h"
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
    class Mesh
    {
    public:
        Mesh(const D3D12Device& device, D3D12CommandContext& context,
            const std::vector<MeshVertex>& vertices, const std::vector<std::uint16_t>& indices);
        Mesh(const D3D12Device& device, D3D12CommandContext& context,
            const std::vector<MeshVertex>& vertices, const std::vector<std::uint32_t>& indices);
        void SetMorphs(const D3D12Device&,D3D12CommandContext&,const std::vector<MorphVertex>&);
        D3D12_VERTEX_BUFFER_VIEW GetMorphView()const;
        void SetBounds(const std::vector<MeshVertex>& vertices){ComputeBounds(vertices);}
        D3D12_VERTEX_BUFFER_VIEW GetVertexView() const;
        D3D12_INDEX_BUFFER_VIEW GetIndexView() const;
        bool IsVisible(DirectX::FXMMATRIX localToClip, float windStrength) const;
        UINT GetIndexCount() const { return m_IndexCount; }
        ID3D12Resource* GetVertexResource() const { return m_VertexBuffer.GetResource(); }
        ID3D12Resource* GetMorphResource()const{return m_MorphBuffer->GetResource();}
        ID3D12Resource* GetIndexResource() const { return m_IndexBuffer.GetResource(); }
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
        DirectX::XMFLOAT3 m_Min{}, m_Max{};
        std::unique_ptr<D3D12Buffer> m_NativeCurveVertices;
        std::unique_ptr<D3D12Buffer> m_MorphBuffer;bool m_HasMorphs=false;
        std::shared_ptr<const std::vector<MeshVertex>> m_SourceVertices;std::shared_ptr<const std::vector<std::uint32_t>> m_SourceIndices;
        D3D12Buffer m_VertexBuffer;
        D3D12Buffer m_IndexBuffer;
        UINT m_IndexCount;
        DXGI_FORMAT m_IndexFormat = DXGI_FORMAT_R16_UINT;
    };
}

