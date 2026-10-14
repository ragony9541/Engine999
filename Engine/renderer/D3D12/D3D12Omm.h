#pragma once
#include "D3D12Device.h"
#include <dxgi1_6.h>
#include <nvapi.h>
#include <vector>
#include <memory>
#include <mutex>
namespace e999 {
class D3D12CommandContext;
class Mesh;
struct Material;
class OmmPipelineScope {
public:
    OmmPipelineScope(ID3D12Device*,bool enabled,bool lss=false);
    ~OmmPipelineScope();
private:
    std::unique_lock<std::mutex> m_Lock;
    Microsoft::WRL::ComPtr<ID3D12Device5> m_Device;
};
// Owns native opacity arrays and triangle mapping for the lifetime of a BLAS.
class D3D12Omm {
public:
    static bool Supported(ID3D12Device*);
    static std::shared_ptr<D3D12Omm> BakeMesh(const D3D12Device&,D3D12CommandContext&,const Mesh&,const Material&,UINT level);
    static std::shared_ptr<D3D12Omm> Bake(const D3D12Device&,D3D12CommandContext&,
        const std::vector<float>& alpha,UINT width,UINT height,
        const std::vector<float>& uv,const std::vector<UINT>& indices,float cutoff,UINT level);
    NVAPI_D3D12_RAYTRACING_GEOMETRY_OMM_ATTACHMENT_DESC Attachment()const;
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO Prebuild(ID3D12Device5*,const D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC&,bool dynamic)const;
    void RecordBlas(ID3D12GraphicsCommandList4*,const D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC&,D3D12_GPU_VIRTUAL_ADDRESS destination,D3D12_GPU_VIRTUAL_ADDRESS scratch,bool dynamic,bool update=false)const;
    UINT Micromaps()const{return m_Micromaps;}
private:
    Microsoft::WRL::ComPtr<ID3D12Resource> m_Array,m_Indices;
    std::vector<NVAPI_D3D12_RAYTRACING_OPACITY_MICROMAP_USAGE_COUNT> m_Usage;
    UINT m_Micromaps=0;
};
}
