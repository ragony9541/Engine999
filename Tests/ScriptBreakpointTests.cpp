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
 // A suspended breakpoint is resumed (continue) unless the test drives the debugger itself.
 bool autoContinue=true;
 auto tick=[&](double dt){const auto start=GetTickCount64();bool sent=false;while(GetTickCount64()-start<5000){if(!ruby.Tick(session,sent?0:dt,log))throw std::runtime_error(log);sent=true;if(ruby.Suspended()){if(!autoContinue)return;Need(control.paused,"Suspended breakpoint did not pause Run");ruby.Debug("continue");}if(ruby.Ready()&&!ruby.Pending())return;Sleep(1);}throw std::runtime_error("Ruby tick timed out: "+log);};
 auto waitBreak=[&](const std::string& where){const auto start=GetTickCount64();while(GetTickCount64()-start<5000){if(!ruby.Tick(session,0,log))throw std::runtime_error(log);if(ruby.Suspended()&&control.scriptBreak.find(where)!=std::string::npos)return;Sleep(1);}throw std::runtime_error("Debugger did not stop at "+where+": "+control.scriptBreak);};
 tick(0);session.playing=true;tick(1.0/60);tick(1.0/60);
 std::cout<<"break: "<<control.scriptBreak<<'\n';
 Need(control.paused,"Breakpoint did not pause Run");
 Need(control.scriptBreak.find("Engine.rb\t6\n")!=std::string::npos,"Breakpoint location missing");
 Need(control.scriptBreak.find("bonus = ")!=std::string::npos&&control.scriptBreak.find("@score = ")!=std::string::npos&&control.scriptBreak.find("dt = ")!=std::string::npos,"Breakpoint variables missing");
 control.scriptBreak.clear();control.paused=false;ruby.SetBreakpoints({});tick(1.0/60);tick(1.0/60);
 Need(control.scriptBreak.empty()&&!control.paused,"Cleared breakpoint still reported");
 // Hot reload: the saved file replaces update in the running object; @score keeps its value.
 {std::ofstream(script)<<"def start\n @score=0\nend\ndef update(dt)\n @score+=1000\n marker=@score\nend\n";} // line 6: marker=...
 log.clear();ruby.ReloadScript(script);ruby.SetBreakpoints({{std::filesystem::absolute(script).lexically_normal(),{6}}});tick(1.0/60);
 std::cout<<"reload log: "<<log<<"break: "<<control.scriptBreak<<'\n';
 Need(log.find("Hot reload: Engine.rb")!=std::string::npos,"Hot reload was not reported");
 const auto at=control.scriptBreak.find("@score = ");Need(at!=std::string::npos,"Reloaded code did not run");const int score=std::stoi(control.scriptBreak.substr(at+9));
 Need(score>1000&&score<1100,"Hot reload lost the running state (score "+std::to_string(score)+")");
 {std::ofstream(script)<<"def update(dt)\n  oops(\nend\n";}log.clear();ruby.ReloadScript(script);tick(1.0/60);Need(log.find("Hot reload failed")!=std::string::npos,"Syntax error was not reported");control.scriptBreak.clear();tick(1.0/60);Need(!control.scriptBreak.empty(),"Previous code was not kept after a failed reload");
 // Debugger: the script is held on line 5, step over reaches line 6 with the new local, continue finishes.
 {std::ofstream(script)<<"def start\n @score=0\nend\ndef update(dt)\n bonus=@score+5\n @score=bonus\nend\n";}ruby.ReloadScript(script);control.scriptBreak.clear();ruby.SetBreakpoints({{std::filesystem::absolute(script).lexically_normal(),{5}}});
 autoContinue=false;tick(1.0/60);waitBreak("Engine.rb\t5\n");Need(control.scriptBreak.find("bonus = nil")!=std::string::npos,"Line 5 should be held before bonus is assigned");
 const auto held=GetTickCount64();Sleep(2500);std::string idle;Need(ruby.Tick(session,0,idle)&&ruby.Suspended()&&ruby.Pending(),"Suspended script timed out or resumed by itself");
 control.scriptBreak.clear();ruby.Debug("next");waitBreak("Engine.rb\t6\n");Need(control.scriptBreak.find("bonus = ")!=std::string::npos&&control.scriptBreak.find("bonus = nil")==std::string::npos,"Step over did not run line 5");
 ruby.SetBreakpoints({});control.scriptBreak.clear();ruby.Debug("continue");autoContinue=true;tick(0);tick(1.0/60);Need(!ruby.Suspended(),"Continue did not release the script");(void)held;
 ruby.Stop();std::cout<<"Script breakpoints (location, variables, pause, clear), hot reload (state kept, syntax error keeps old code) and debugger (held line, no timeout, step over, continue) passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
