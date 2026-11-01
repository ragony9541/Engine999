// A standalone game keeps one window across scene.load.
#include "Engine/authoring/ProjectDocument.h"
#include <Windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
using namespace e999;
struct Search{DWORD process;std::set<HWND>* seen;};
static BOOL CALLBACK Collect(HWND window,LPARAM value){auto& search=*reinterpret_cast<Search*>(value);DWORD owner=0;GetWindowThreadProcessId(window,&owner);wchar_t name[64]{};GetClassNameW(window,name,64);if(owner==search.process&&std::wstring(name)==L"E999WindowClass"&&IsWindowVisible(window))search.seen->insert(window);return TRUE;}
int wmain(int,wchar_t** argv){try{
 const auto root=std::filesystem::temp_directory_path()/(L"EngineSceneSwitch-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(root/"Scripts");const auto marker=root/"second-scene.txt";
 ProjectDocument document;document.Empty();document.Add(0);document.Save(root/"First.e999project");document.Save(root/"Second.e999project");
 {std::ofstream script(root/"Scripts/Engine.rb");auto path=marker.generic_u8string();script<<"def update(dt)\n @frames=(@frames||0)+1\n return if @frames<30\n if state['switched']\n  File.write('"<<path<<"','ok')\n else\n  state['switched']=true\n  scene.load('Second.e999project')\n end\nend\n";}
 const auto engine=std::filesystem::path(argv[0]).parent_path()/L"Engine.exe";std::wstring command=L"\""+engine.wstring()+L"\" --project \""+(root/"First.e999project").wstring()+L"\"";
 STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};if(!CreateProcessW(engine.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,engine.parent_path().c_str(),&startup,&process))throw std::runtime_error("Engine.exe failed to start.");
 std::set<HWND> seen;Search search{process.dwProcessId,&seen};bool switched=false,alive=true;const auto begin=GetTickCount64();
 while(GetTickCount64()-begin<120000){EnumWindows(Collect,reinterpret_cast<LPARAM>(&search));if(WaitForSingleObject(process.hProcess,0)==WAIT_OBJECT_0){alive=false;break;}if(std::filesystem::exists(marker)){switched=true;break;}Sleep(5);}
 const bool same=seen.size()==1&&IsWindow(*seen.begin());
 TerminateProcess(process.hProcess,0);WaitForSingleObject(process.hProcess,5000);CloseHandle(process.hThread);CloseHandle(process.hProcess);std::error_code ignored;std::filesystem::remove_all(root,ignored);
 if(!alive)throw std::runtime_error("Engine.exe exited during the scene switch.");if(!switched)throw std::runtime_error("The second scene never ran.");if(!same)throw std::runtime_error("Scene switch replaced the game window: "+std::to_string(seen.size())+" windows.");
 std::cout<<"Scene switch kept one window.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
