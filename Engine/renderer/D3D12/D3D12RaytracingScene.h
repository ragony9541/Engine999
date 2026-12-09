#pragma once

#include "D3D12Device.h"
#include "D3D12MegaGeometry.h"
#include "D3D12ClusterLod.h"
#include <vector>
#include <memory>
#include <array>
#include <DirectXMath.h>

namespace e999
{
    class Scene;
    struct SceneObject;
    class Mesh;
    class D3D12CommandContext;
    class D3D12Omm;

    class D3D12RaytracingScene
    {
    public:
        bool Build(const D3D12Device& device, D3D12CommandContext& context, const Scene& scene, bool includeGlass=false,bool megaGeometry=false,bool omm=false,UINT ommLevel=6,bool nativeHair=false);
        bool CanUpdate(const Scene& scene,bool includeGlass,bool megaGeometry=false,bool omm=false,UINT ommLevel=6,bool nativeHair=false)const;
        bool NativeCurveMesh(UINT mesh)const{return m_CurveMeshes.at(mesh);}
        UINT NativeCurveSegments()const{return m_CurveSegments;}
        UINT OpacityMicromaps()const{return m_OpacityMicromaps;}
        bool Update(ID3D12GraphicsCommandList* list,const Scene& scene,UINT slot,float windTime=0,bool windEnabled=true);
        D3D12_GPU_VIRTUAL_ADDRESS PreviousAddress()const{return m_PreviousTop?m_PreviousTop->GetGPUVirtualAddress():GetAddress();}
        D3D12_GPU_VIRTUAL_ADDRESS GetAddress() const { return m_Top ? m_Top->GetGPUVirtualAddress() : 0; }
        UINT GetInstanceCount() const { return m_InstanceCount; }
        UINT GetMeshCount() const { return static_cast<UINT>(m_Bottom.size()); }
        UINT GetExcludedCount() const { return m_ExcludedCount; }
        UINT ObjectMeshIndex(UINT id)const{return m_ObjectMeshes.at(id);}
        ID3D12Resource* VertexResource(UINT mesh)const;
        D3D12_VERTEX_BUFFER_VIEW VertexView(UINT mesh)const;
        UINT MegaGeometryClusters()const{return m_ClusterCount;}
        bool HasDeformation()const{return bool(m_SkinState);}
        ID3D12Resource* GetResource() const { return m_Top.Get(); }
        // Cluster LOD (C-8): with MegaGeometry, static meshes of at least Mesh::LodMinimumTriangles
        // (not alpha-tested / emissive) get a per-instance DAG cut by screen error; errorPixels 0
        // keeps full resolution. SetView each frame before Update (eye in world space,
        // projectionScale = render height / 2 * projection[1][1]); at most 64 cuts rebuild per frame.
        void SetClusterLod(float errorPixels){m_LodError=errorPixels;}
        void SetView(const DirectX::XMFLOAT3& eye,float projectionScale){m_ViewEye=eye;m_ViewScale=projectionScale;}
        struct IndexSource{ID3D12Resource* resource=nullptr;UINT count=0;DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;};
        IndexSource Indices(UINT mesh)const;
        // Bind-pose vertices (MeshVertex, 96 bytes) of a mesh: hybrid raster hit shading reads normals and UVs here.
        ID3D12Resource* BindPoseVertices(UINT mesh)const{return mesh<m_Meshes.size()&&!m_CurveMeshes[mesh]?SourceVertexResource(mesh):nullptr;}
        UINT LodInstances()const;UINT LodTriangles()const;UINT64 LodRebuilds()const{return m_LodRebuilds;}

    private:
        void CapturePrevious(ID3D12GraphicsCommandList*,UINT slot);
        void InitializeDeformation(const D3D12Device&,D3D12CommandContext&,const Scene&);
        bool Deform(ID3D12GraphicsCommandList*,const Scene&,UINT slot,float windTime=0,bool windEnabled=true);
        ID3D12Resource* SourceVertexResource(UINT mesh)const;
        D3D12_VERTEX_BUFFER_VIEW SourceVertexView(UINT mesh)const;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_SkinRoot;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_SkinState;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_Deformed,m_BlasScratch;
        std::vector<std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2>> m_BoneUpload;
        std::vector<std::array<DirectX::XMFLOAT4X4,256>> m_LastBones,m_LastNormals;
        std::vector<std::array<float,12>> m_LastMorphs;
        std::vector<DirectX::XMFLOAT4> m_LastWind;
 // Deform batching: 1 while a mesh still needs a pass to settle its previous positions; per-job skin constants (144 bytes).
 std::vector<unsigned char> m_DeformSettling;std::vector<std::array<std::uint32_t,36>> m_SkinParameters;
        std::vector<int> m_DynamicObjects;std::vector<bool> m_DeformedReadable;
        // Particle clouds: expanded by RtParticles.cso and rebuilt (not refit) when they move.
        std::vector<bool> m_ParticleMeshes,m_ParticleStill;std::vector<std::uint64_t> m_ParticleRevision;std::vector<std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2>> m_ParticleUpload;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_ParticleRoot;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_ParticleState;
        bool DeformParticles(ID3D12GraphicsCommandList*,const SceneObject&,size_t mesh,UINT slot);
        // Cloth (P5): simulated vertices uploaded per frame (position, previous, normal as float4) and written by RtSkin.cso
        // in its cloth mode, then the BLAS is refitted.
        std::vector<std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2>> m_ClothUpload;std::vector<std::uint64_t> m_ClothRevision,m_ClothTopology;std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_ClothIndices,m_RetiredClothIndices;std::vector<bool> m_ClothRebuild;
        bool DeformCloth(ID3D12GraphicsCommandList*,const SceneObject&,size_t mesh,UINT slot);
        void RefitBottom(ID3D12GraphicsCommandList*,size_t mesh);
        std::vector<UINT> m_ObjectMeshes;
        std::vector<bool> m_CurveMeshes;bool m_NativeHair=false;UINT m_CurveSegments=0;
        std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> m_Geometry;

        Microsoft::WRL::ComPtr<ID3D12Resource> m_Top;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_PreviousTop,m_PreviousScratch;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_PreviousBottom;
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_PreviousUpload;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_Bottom;
        std::vector<std::shared_ptr<const Mesh>> m_Meshes;
        std::vector<D3D12_RAYTRACING_INSTANCE_DESC> m_Instances;std::vector<const Mesh*> m_InstanceMeshes;
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_InstanceUpload;
        std::array<std::vector<UINT>,2> m_InstanceDirty;std::array<std::vector<unsigned char>,2> m_InstanceDirtyFlag;std::array<bool,2> m_InstanceFull{true,true};
        Microsoft::WRL::ComPtr<ID3D12Resource> m_UpdateScratch;size_t m_ObjectCount=0;
        UINT m_InstanceCount = 0, m_ExcludedCount = 0,m_ClusterCount=0;bool m_MegaGeometry=false;
        std::vector<std::shared_ptr<D3D12MegaGeometry>> m_ClusterBackends;
        std::vector<std::shared_ptr<D3D12ClusterLodMesh>> m_LodMeshes;std::vector<std::shared_ptr<D3D12ClusterLodInstance>> m_LodInstances;
        float m_LodError=0,m_LodBuiltError=-1;DirectX::XMFLOAT3 m_ViewEye{};float m_ViewScale=0;UINT64 m_LodRebuilds=0;Microsoft::WRL::ComPtr<ID3D12Device5> m_RayDevice;
        bool LodEligible(const SceneObject&,const Mesh&,bool megaGeometry,bool omm)const;
        DirectX::XMFLOAT3 ObjectCamera(const SceneObject&)const;
        std::vector<std::shared_ptr<D3D12Omm>> m_OmmBackends;
        std::vector<UINT> m_BakeObjects;
        std::vector<uint64_t> m_OmmMaterials;
        bool m_Omm=false;UINT m_OmmLevel=6,m_OpacityMicromaps=0;
    };
}



