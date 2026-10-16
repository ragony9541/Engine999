#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Engine/assets/ClusterLod.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <DirectXMath.h>
#include <array>
#include <memory>
#include <vector>
namespace e999 {
class D3D12Device;class D3D12CommandContext;class Mesh;
// Runtime cluster LOD for RT (C-8, RTX Mega Geometry). Per mesh: a meshoptimizer cluster DAG,
// a combined index buffer (cluster c owns triangles c*64..c*64+63, padded), and one native
// CLAS per cluster, built once. Per instance: a screen-error cut of the DAG and a BLAS built
// from the selected CLAS addresses (two alternating buffers so the previous-frame TLAS keeps
// a valid BLAS). Primitive mapping (GeometryIndex + PrimitiveIndex) addresses the combined
// index buffer, so shading reads the right triangle at every LOD.
class D3D12ClusterLodMesh {
public:
 D3D12ClusterLodMesh(const D3D12Device&,D3D12CommandContext&,const Mesh&);
 const ClusterLod& Hierarchy()const{return m_Hierarchy;}
 ID3D12Resource* IndexResource()const{return m_Indices.Get();}
 UINT IndexCount()const{return m_IndexCount;}
 UINT Clusters()const{return UINT(m_Addresses.size());}
 D3D12_GPU_VIRTUAL_ADDRESS Clas(UINT cluster)const{return m_Addresses[cluster];}
 // Object-space bounding sphere (selection hysteresis).
 DirectX::XMFLOAT4 Sphere()const{return m_Sphere;}
private:
 ClusterLod m_Hierarchy;Microsoft::WRL::ComPtr<ID3D12Resource> m_Indices,m_Positions,m_Clas;std::vector<D3D12_GPU_VIRTUAL_ADDRESS> m_Addresses;UINT m_IndexCount=0;DirectX::XMFLOAT4 m_Sphere{};
};
class D3D12ClusterLodInstance {
public:
 explicit D3D12ClusterLodInstance(std::shared_ptr<const D3D12ClusterLodMesh> mesh):m_Mesh(std::move(mesh)){}
 // Camera in object space; projectionScale = render height / 2 * projection[1][1]. True when
 // the cut changed (the caller then records Build). The finest cut is used until the first view.
 bool Select(const DirectX::XMFLOAT3& camera,float projectionScale,float errorPixels);
 void SelectFinest();
 // Records the BLAS from the current cut into the next buffer and returns its address.
 D3D12_GPU_VIRTUAL_ADDRESS Build(ID3D12Device5*,ID3D12GraphicsCommandList4*,UINT slot);
 D3D12_GPU_VIRTUAL_ADDRESS Address()const{return m_Address;}
 UINT SelectedClusters()const{return UINT(m_Selected.size());}
 UINT SelectedTriangles()const{return m_Triangles;}
private:
 std::shared_ptr<const D3D12ClusterLodMesh> m_Mesh;std::vector<std::uint32_t> m_Selected;UINT m_Triangles=0;
 std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_Blas,m_Upload;std::array<UINT64,2> m_BlasBytes{},m_UploadBytes{};Microsoft::WRL::ComPtr<ID3D12Resource> m_Scratch,m_Destination;UINT64 m_ScratchBytes=0;
 unsigned m_Next=0;D3D12_GPU_VIRTUAL_ADDRESS m_Address=0;DirectX::XMFLOAT3 m_LastCamera{1e30f,1e30f,1e30f};float m_LastScale=0,m_LastError=0;
};
}
