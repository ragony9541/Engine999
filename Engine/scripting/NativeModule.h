#pragma once
// Native game module (Sdk/include/Engine999/Game.h): a project's Native/*.cpp built into Native/bin/Game.dll and run
// inside the engine process each frame after the Ruby tick. Its only job is per-game engine optimisation (culling,
// animation rate, engine settings from the frame's timings); game rules stay in Ruby. RubyRunner owns it, so every host
// (editor Run, Engine.exe, tests) gets it with the scripts.
#include "Engine/authoring/AuthoringSession.h"
#include "Engine/authoring/Hierarchy.h"
#include "Engine/core/EngineControls.h"
#include <DirectXMath.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
struct E999Api;struct E999GameModule;
namespace e999 {
class NativeModule {
public:
 // Builds Native/bin/Game.dll when a Native source (.cpp / .h) is newer than it, then loads a private copy (the original
 // stays writable for the next build). Returns null when the project has no Native folder. Build or load errors are
 // appended to `log` and also return null.
 static std::unique_ptr<NativeModule> Open(const std::filesystem::path& projectRoot,std::string& log);
 // Compiles with the newest Visual Studio C++ toolset (vswhere). false and the compiler output in `log` on failure.
 static bool Build(const std::filesystem::path& projectRoot,std::string& log);
 // Builds when stale (as Open does) without loading; true when Native/bin/Game.dll exists afterwards. Game export uses it.
 static bool EnsureBuilt(const std::filesystem::path& projectRoot,std::string& log);
 ~NativeModule();
 // applyGraphics: the script bridge's graphics setter (same validation as Engine.rb). controls->frameReport is the
 // frame the module reads.
 void Bind(EngineControls* controls,std::function<void(EngineControls&,const std::string&,const std::string&)> applyGraphics){m_Controls=controls;m_ApplyGraphics=std::move(applyGraphics);}
 // One frame: start on the first call, then update(dt).
 void Update(AuthoringSession&,double dt,std::string& log);
 // Engine side of E999Api (public for the C callbacks).
 AuthoringSession* session=nullptr;EngineControls* Controls()const{return m_Controls;}
 std::string logText,error,nameBuffer;double time=0;
 void Apply(const std::string& key,const std::string& value);
 AuthoringObject* Find(std::uint64_t id);
 DirectX::XMFLOAT4X4 World(std::uint64_t id);
private:
 NativeModule()=default;
 void* m_Library=nullptr;std::filesystem::path m_Copy;const E999GameModule* m_Module=nullptr;std::unique_ptr<E999Api> m_Api;bool m_Started=false;
 EngineControls* m_Controls=nullptr;std::function<void(EngineControls&,const std::string&,const std::string&)> m_ApplyGraphics;
 std::unordered_map<std::uint64_t,size_t> m_Index;std::optional<hierarchy::WorldTable> m_Worlds;
};
}
