#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <wrl/client.h>
#include <vector>
namespace e999 {
class D3D12Device;class D3D12CommandContext;class Mesh;
// Native NVIDIA cluster operations. Full-resolution clusters; no screen-space substitute.
class D3D12MegaGeometry {
public:
 static bool Supported(ID3D12Device*);
 Microsoft::WRL::ComPtr<ID3D12Resource> Build(const D3D12Device&,D3D12CommandContext&,const Mesh&);
 UINT ClusterCount()const{return m_Clusters;}
private:
 Microsoft::WRL::ComPtr<ID3D12Resource> m_Clas,m_Addresses,m_Positions;
 UINT m_Clusters=0;
};
}
