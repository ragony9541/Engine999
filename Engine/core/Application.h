#pragma once
#include "Window.h"
#include "EngineControls.h"
#include "ViewportOverlay.h"
#include "Engine/authoring/AuthoringSession.h"
#include <functional>
struct ID3D12Resource;
namespace e999 {
class D3D12CommandContext;
class GraphicsDevice;struct AuthoredResidentAssets;
struct ApplicationHost {
 double cinemaStep=0;
 unsigned cinemaSamples=0;
 bool cinemaRR=false;
 std::uint64_t cinemaPlane=0;
 std::filesystem::path cinemaTexture;
 std::function<void(D3D12CommandContext&,ID3D12Resource*,ID3D12Resource*,ID3D12Resource*,ID3D12Resource*)> cinemaGuides;
 std::function<void(D3D12CommandContext&,ID3D12Resource*,ID3D12Resource*)> cinemaWrite;
 GraphicsDevice* renderDevice=nullptr; // Borrowed from editor across preview/play sessions.
 std::shared_ptr<AuthoredResidentAssets> residentAssets; // Models / textures kept between sessions on renderDevice (editor).
 HWND viewportParent=nullptr;
 Window* window=nullptr; // Borrowed so a standalone game keeps its window across scene switches.
 bool validateGpu=false;
 bool previewOnly=false;
 bool escapeQuits=true;
 std::function<void()> escape;
 std::function<bool(const MSG&)> filter;
 std::function<bool(const MSG&)> pointer;
 AuthoringSession* authoring=nullptr;
 EngineControls* controls=nullptr;
 std::function<void(HWND)> viewportReady;
 std::function<void()> viewportClosing;
 std::function<void(const EngineStatus&)> update;
 std::function<void(const EngineStatus&)> frameReady;
 std::function<ViewportOverlay(const EngineStatus&)> overlay;
};
class Application {
public:
 void Run(const ApplicationHost& host = {});
 void Quit();
private:
 bool m_Running=false;
};
}




