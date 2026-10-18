// Script breakpoints (editor F9): a breakpoint line in Engine.rb reports the script's local and
// instance variables once per tick and pauses Run; clearing the breakpoint stops the reports.
#include "Engine/scripting/RubyRunner.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
int main(){try{
 wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const auto root=std::filesystem::path(temp)/(L"e999-breakpoints-"+std::to_wstring(GetCurrentProcessId()));
 std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Scripts");struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
 const auto script=root/"Scripts"/"Engine.rb";
 {std::ofstream(script)<<"def start\n @score=0\nend\ndef update(dt)\n bonus=@score+5\n @score=bonus\nend\n";} // line 5: bonus=...
 AuthoringSession session;session.assetRoot=root;EngineControls control;RubyRunner ruby;ruby.ClearState();
 ruby.SetBreakpoints({{std::filesystem::absolute(script).lexically_normal(),{6}}});ruby.Start(root,session,&control);std::string log;
 auto tick=[&](double dt){const auto start=GetTickCount64();bool sent=false;while(GetTickCount64()-start<5000){if(!ruby.Tick(session,sent?0:dt,log))throw std::runtime_error(log);sent=true;if(ruby.Ready()&&!ruby.Pending())return;Sleep(1);}throw std::runtime_error("Ruby tick timed out: "+log);};
 tick(0);session.playing=true;tick(1.0/60);tick(1.0/60);
 std::cout<<"break: "<<control.scriptBreak<<'\n';
 Need(control.paused,"Breakpoint did not pause Run");
 Need(control.scriptBreak.find("Engine.rb\t6\n")!=std::string::npos,"Breakpoint location missing");
 Need(control.scriptBreak.find("bonus = ")!=std::string::npos&&control.scriptBreak.find("@score = ")!=std::string::npos&&control.scriptBreak.find("dt = ")!=std::string::npos,"Breakpoint variables missing");
 control.scriptBreak.clear();control.paused=false;ruby.SetBreakpoints({});tick(1.0/60);tick(1.0/60);
 Need(control.scriptBreak.empty()&&!control.paused,"Cleared breakpoint still reported");
 ruby.Stop();std::cout<<"Script breakpoints: location, locals / instance variables, pause, clear passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
