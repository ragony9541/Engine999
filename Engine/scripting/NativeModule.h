#pragma once
// Native game module (Sdk/include/Engine999/Game.h): a project's Native/*.cpp built into Native/bin/Game.dll and run
// inside the engine process each frame after the Ruby tick. RubyRunner owns it, so every host (editor Run, Engine.exe,
// tests) gets it with the scripts.
#include "Engine/authoring/AuthoringSession.h"
#include "Engine/core/EngineControls.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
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
 // applyGraphics: the script bridge's graphics setter (same validation as Engine.rb).
 void Bind(EngineControls* controls,std::function<void(EngineControls&,const std::string&,const std::string&)> applyGraphics){m_Controls=controls;m_ApplyGraphics=std::move(applyGraphics);}
 // One frame: start on the first call, then update(dt). Messages from Ruby are delivered first.
 void Update(AuthoringSession&,double dt,std::string& log);
 void Message(const std::string& event,const std::string& payload){m_Inbox.emplace_back(event,payload);}
 // Messages for Ruby (on_native) since the last call.
 std::vector<std::pair<std::string,std::string>> TakeOutbox(){return std::move(m_Outbox);}
 // Engine side of E999Api (public for the C callbacks).
 AuthoringSession* session=nullptr;EngineControls* Controls()const{return m_Controls;}
 std::string logText,error,nameBuffer;double time=0;
 void Apply(const std::string& key,const std::string& value);
 void Send(std::string event,std::string payload){m_Outbox.emplace_back(std::move(event),std::move(payload));}
 AuthoringObject* Find(std::uint64_t id);
private:
 NativeModule()=default;
 void* m_Library=nullptr;std::filesystem::path m_Copy;const E999GameModule* m_Module=nullptr;std::unique_ptr<E999Api> m_Api;bool m_Started=false;
 EngineControls* m_Controls=nullptr;std::function<void(EngineControls&,const std::string&,const std::string&)> m_ApplyGraphics;
 std::vector<std::pair<std::string,std::string>> m_Inbox,m_Outbox;
};
}
