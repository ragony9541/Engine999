#pragma once
#include "D3D12Device.h"
#include <DirectXMath.h>
#include <memory>
#include <array>
namespace e999 {
class D3D12Nrd {
public:
 explicit D3D12Nrd(ID3D12Device*);~D3D12Nrd();
 void Resize(UINT width,UINT height);
 void Record(ID3D12GraphicsCommandList*,UINT slot,const std::array<ID3D12Resource*,7>& inputs,const DirectX::XMFLOAT4X4& vp,const DirectX::XMFLOAT4X4& previousVp,float jitterX,float jitterY,UINT frame,bool reset);
 UINT64 DispatchCount()const;
private:struct Impl;std::unique_ptr<Impl> m;
};
}
