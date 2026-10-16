#pragma once
#include "D3D12Device.h"
#include "Engine/core/ViewportOverlay.h"
#include <array>
namespace e999 {
// Common display-only resampling; scene rendering remains raster OR RT.
class D3D12DisplayScaler {
public:
 explicit D3D12DisplayScaler(const D3D12Device&);
 void Resize(UINT renderWidth,UINT renderHeight,UINT displayWidth,UINT displayHeight);
 void ResizeDisplay(UINT width,UINT height);
 ID3D12Resource* Source() const { return m_Source.Get(); }
 D3D12_CPU_DESCRIPTOR_HANDLE Rtv() const { return m_Rtv->GetCPUDescriptorHandleForHeapStart(); }
 void Record(ID3D12GraphicsCommandList*,ID3D12Resource* back,bool preserveAspect);
 void SetOverlay(ViewportOverlay image){m_Overlay=std::move(image);}
 // HDR (C-5): source and output become linear scRGB FP16 (no sRGB encode); editor overlay
 // pixels are linearised and scaled by paperScale (paper white / 80 nits). GPU must be idle.
 void SetHdr(bool enabled,float paperScale);bool IsHdr()const{return m_Hdr;}
 bool preserveAspect=true;
private:
 Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
 Microsoft::WRL::ComPtr<ID3D12RootSignature> m_Root;
 Microsoft::WRL::ComPtr<ID3D12PipelineState> m_State,m_OverlayState,m_OverlayHdrState;bool m_Hdr=false;float m_PaperScale=2.5f;
 Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_Heap,m_Rtv,m_OverlayRtv;
 Microsoft::WRL::ComPtr<ID3D12Resource> m_Source,m_Scaled;
 UINT m_RenderWidth=0,m_RenderHeight=0,m_DisplayWidth=0,m_DisplayHeight=0,m_Stride=0;
 struct OverlayFrame {Microsoft::WRL::ComPtr<ID3D12Resource> texture,upload,vertices;Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap;UINT width=0,height=0,pitch=0;size_t vertexCapacity=0;std::shared_ptr<const std::vector<ViewportOverlayVertex>> vertexData;bool readable=false;std::shared_ptr<const std::vector<std::uint8_t>> pixels;};
 std::array<OverlayFrame,2> m_OverlayFrames;unsigned m_OverlayIndex=0;ViewportOverlay m_Overlay;
 void DrawOverlay(ID3D12GraphicsCommandList*,ID3D12DescriptorHeap*,const float*);
 ID3D12DescriptorHeap* UploadOverlay(ID3D12GraphicsCommandList*);
};
}
