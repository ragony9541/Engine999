#pragma once
#include "D3D12Device.h"
#include <DirectXMath.h>
#include <memory>
#include <string>
namespace e999 {
// DLSS 4.5 runtime: SR, Ray Reconstruction and FG. The independent RT renderer supplies all inputs.
class D3D12Dlss {
public:
 D3D12Dlss();~D3D12Dlss();
 void Initialize();void Shutdown();void Attach(ID3D12Device*,LUID);
 HRESULT CreateFactory(UINT,REFIID,void**);HRESULT CreateDevice(IUnknown*,D3D_FEATURE_LEVEL,REFIID,void**);
 void Begin(unsigned);void SimulationEnd();void Submit(bool end);void Present(bool end);
 void Configure(unsigned quality,unsigned model,UINT width,UINT height,UINT& inputWidth,UINT& inputHeight);
 void Evaluate(ID3D12GraphicsCommandList*,ID3D12Resource* color,ID3D12Resource* depth,ID3D12Resource* motion,ID3D12Resource* output,
  const DirectX::XMFLOAT4X4& vp,const DirectX::XMFLOAT4X4& previous,const DirectX::XMFLOAT3& eye,float jitterX,float jitterY,bool reset,ID3D12Resource* normalRoughness=nullptr,ID3D12Resource* diffuseAlbedo=nullptr,ID3D12Resource* specularAlbedo=nullptr,ID3D12Resource* specularDistance=nullptr);
 void TagGeneration(ID3D12GraphicsCommandList*,ID3D12Resource* back,ID3D12Resource* depth,ID3D12Resource* motion,UINT inputWidth,UINT inputHeight,UINT outputWidth,UINT outputHeight,unsigned multiplier,bool preserveAspect,ID3D12Resource* hudless=nullptr,ID3D12Resource* ui=nullptr);
 Microsoft::WRL::ComPtr<IUnknown> NativeInterface(IUnknown* object);
 void DisableGeneration();void FreeSuperResolution();
 void SetRayReconstruction(bool enabled);bool RayReconstructionSupported()const;bool RayReconstructionActive()const;
 // RayReconstructionBroken: every RR model failed this session (the fallback ladder reached SR).
 bool RayReconstructionBroken()const;
 // Reconstructing: Configure left DLSS on (RR or SR). EvaluateFailed: the last evaluation failed and RR / SR is now off.
 bool Reconstructing()const;bool EvaluateFailed()const;
 bool Available()const;bool SuperResolutionSupported()const;bool GenerationSupported()const;
 unsigned MaxMultiplier()const;unsigned ActiveMultiplier()const;UINT64 PresentedFrames()const;const std::string& Message()const;
private:
 struct Impl;std::unique_ptr<Impl> m;
};
}
