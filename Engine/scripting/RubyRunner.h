#pragma once
#include <set>
#include <map>
#include "Engine/authoring/AuthoringSession.h"
#include "Engine/core/Window.h"
#include "Engine/core/EngineControls.h"
#include <array>
#include <filesystem>
#include <ostream>
#include <string>
#include <unordered_map>
#include <memory>
#include "Engine/gameplay/GameNetwork.h"
#include "Engine/scripting/NativeModule.h"
namespace e999 {
class RubyRunner {
public:
 ~RubyRunner(){Stop();}
 // uiOnly (editor Game UI preview): runs the game scripts on a session copy with saves in a
 // scratch folder and keeps only UI, entity and error replies; every other command is ignored.
 void Start(const std::filesystem::path& root,const AuthoringSession&,EngineControls* graphics=nullptr,bool preview=false,int previewRenderer=0,bool uiOnly=false);
 bool UiOnly()const{return m_UiOnly;}
 void Stop();
 // Editor breakpoints: absolute script path -> 1-based lines (empty set clears); sent with the next tick.
 void SetBreakpoints(const std::map<std::filesystem::path,std::set<int>>& breakpoints);
 // A breakpoint suspended the script on its line (the tick waits, no timeout); Debug resumes it.
 bool Suspended()const{return m_Suspended;}
 void Debug(const std::string& command);
 // Hot reload during Run: re-evaluates a saved script in its running objects (state kept); Engine.rb
 // also re-applies configure_graphics. Sent with the next tick; the result is logged.
 void ReloadScript(const std::filesystem::path& file);
 bool Tick(AuthoringSession&,double dt,std::string& log);
 bool Active()const{return m_Process!=nullptr;}
 void ClearState(){m_StateJson.clear();}
 bool Pending()const{return m_Pending;}
 bool Ready()const{return m_Ready;}
private:
 void Write(const std::string&);
 // Entity values (position, rotation, scale, colour) and world position the Ruby worker
 // last knew. Ticks send only entities that differ (A-7); Ruby replies only entities its
 // scripts changed, and replies merge field-wise against these values.
 struct KnownEntity{std::array<float,12> values{};std::array<float,3> world{};};
 std::unordered_map<std::uint64_t,KnownEntity> m_Known;
 void SendEntities(std::ostream&,const AuthoringSession&);
 HANDLE m_Process=nullptr,m_Input=nullptr,m_Output=nullptr,m_Job=nullptr;
 std::string m_StateJson;std::filesystem::path m_StateRoot;std::map<std::string,GameUiNode> m_UiStaging;
 std::string m_Buffer;bool m_Pending=false,m_Suspended=false;
 ULONGLONG m_Sent=0;
 double m_Accumulated=0;
 std::array<bool,256> m_Pressed{};float m_MouseX=0,m_MouseY=0,m_Wheel=0;std::string m_Text,m_BreakpointPacket;std::map<std::filesystem::path,std::set<int>> m_Breakpoints;
 EngineControls* m_Graphics=nullptr;bool m_Ready=false;bool m_Preview=false,m_UiOnly=false;
 // Script networking (NET commands); created on first use, closed by Stop().
 std::unique_ptr<GameNetwork> m_Network;std::vector<std::string> m_NetErrors;
 void NetCommand(const std::string& line);void NetTick(std::ostream&);
 // Native optimisation module (NativeModule.h) and its load / build log for the next tick.
 std::unique_ptr<NativeModule> m_Native;std::string m_NativeLog;
 bool TickRuby(AuthoringSession&,double dt,std::string& log);
};
}

