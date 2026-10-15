#pragma once
#include <d3d12.h>
namespace e999 {
// Screen-space layer composited at the end of a frame's command list (the game UI). With
// keepHudless the overlay first copies the finished image so frame generation can be given
// the HUD-less colour and the layer separately.
class D3D12FrameOverlay {
public:
 virtual ~D3D12FrameOverlay()=default;
 virtual bool Visible()const=0;
 virtual void Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,bool keepHudless)=0;
 virtual ID3D12Resource* Hudless()const=0;
 virtual ID3D12Resource* Layer()const=0;
};
}
