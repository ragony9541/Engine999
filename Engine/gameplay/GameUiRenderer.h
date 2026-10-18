#pragma once
#include <array>
#include "Engine/core/EngineControls.h"
#include "Engine/renderer/D3D12/D3D12Device.h"
#include "Engine/renderer/D3D12/D3D12FrameOverlay.h"
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>
namespace e999 {
// GPU game UI (B-10). Direct2D/DirectWrite draw the script's UI nodes into a premultiplied
// BGRA layer through D3D11On12 on the frame queue (only when the nodes or size change); the
// frame command list then blends the layer over the back buffer. Layout is a 1280x720
// virtual canvas letterboxed into the window, like the previous Win32 UI. With frame
// generation the pre-UI image and the UI layer are tagged as HUD-less colour / UI so
// DLSS-G does not interpolate the UI.
class GameUiRenderer:public D3D12FrameOverlay {
public:
 GameUiRenderer(const D3D12Device& device,ID3D12CommandQueue* queue);
 ~GameUiRenderer()override;
 GameUiRenderer(const GameUiRenderer&)=delete;GameUiRenderer& operator=(const GameUiRenderer&)=delete;
 // Draws the layer for this back-buffer size if anything changed. Call before recording the frame.
 void Prepare(const std::map<std::string,GameUiNode>& nodes,UINT width,UINT height,const std::filesystem::path& assetRoot,const std::vector<std::string>& fonts);
 bool Visible()const override;
 void Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,bool keepHudless)override;
 ID3D12Resource* Hudless()const override;ID3D12Resource* Layer()const override;
 // Window pixel (x, y): consumed is true over any visible node; button is the topmost button id.
 struct Hit{bool consumed=false;std::string button;};
 Hit HitTest(float x,float y)const;
 // Window pixel -> 1280x720 UI canvas coordinates (the letterboxed canvas Prepare draws).
 static std::array<float,2> CanvasPoint(float x,float y,UINT width,UINT height);
 unsigned Count()const;std::uint64_t Draws()const;
 // HDR back buffers (FP16 scRGB): the layer is linearised and scaled to paper white / 80.
 void SetPaperWhiteScale(float scale);
private:struct Impl;std::unique_ptr<Impl> m_Impl;
};
}
