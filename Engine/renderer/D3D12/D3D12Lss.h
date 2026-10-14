#pragma once
#include "D3D12Device.h"
namespace e999 {
// Native linear swept sphere geometry. Each pair of MeshVertex endpoints stores
// its radius in UV.y (byte offset 44); this also survives GPU wind deformation.
class D3D12Lss {
public:
    static bool Supported(ID3D12Device*);
    static D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO Prebuild(ID3D12Device5*,const D3D12_VERTEX_BUFFER_VIEW&,bool dynamic);
    static void RecordBlas(ID3D12GraphicsCommandList4*,const D3D12_VERTEX_BUFFER_VIEW&,D3D12_GPU_VIRTUAL_ADDRESS destination,D3D12_GPU_VIRTUAL_ADDRESS scratch,bool dynamic,bool update=false);
};
}
