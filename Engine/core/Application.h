#pragma once
#include "Window.h"
#include "EngineControls.h"
#include "ViewportOverlay.h"
#include "Engine/authoring/AuthoringSession.h"
#include <functional>
namespace e999 {
class GraphicsDevice;struct AuthoredResidentAssets;
struct ApplicationHost {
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




