#include "NativeModule.h"
#include "Sdk/include/Engine999/Game.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <sstream>
namespace e999 {
namespace fs=std::filesystem;
namespace {
fs::path ExecutableDirectory(){wchar_t path[32768]{};const DWORD n=GetModuleFileNameW(nullptr,path,32768);return n&&n<32768?fs::path(path).parent_path():fs::current_path();}
// Engine SDK headers: <exe>/Sdk/include (installed and build trees); the source tree as a fallback for development.
fs::path SdkInclude(){for(auto dir=ExecutableDirectory();!dir.empty();dir=dir.parent_path()){if(fs::exists(dir/"Sdk"/"include"/"Engine999"/"Game.h"))return dir/"Sdk"/"include";if(dir==dir.parent_path())break;}return {};}
std::vector<fs::path> Sources(const fs::path& native,bool headers){std::vector<fs::path> files;std::error_code ec;
 for(fs::recursive_directory_iterator it(native,ec),end;it!=end;it.increment(ec)){if(ec)break;const auto& p=it->path();if(it->is_directory()&&p.filename()=="bin"){it.disable_recursion_pending();continue;}
  auto ext=p.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),::towlower);if(ext==L".cpp"||ext==L".cc"||(headers&&(ext==L".h"||ext==L".hpp")))files.push_back(p);}
 std::sort(files.begin(),files.end());return files;}
std::wstring Quote(const fs::path& p){return L"\""+p.wstring()+L"\"";}
// Runs a command line through cmd.exe and returns its exit code; stdout + stderr go to `output`.
int RunCommand(const std::wstring& command,const fs::path& outputFile,std::string& output){
 SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE file=CreateFileW(outputFile.c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);if(file==INVALID_HANDLE_VALUE)return -1;
 STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;si.hStdOutput=file;si.hStdError=file;si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
 std::wstring line=L"cmd.exe /d /s /c \""+command+L"\"";PROCESS_INFORMATION pi{};
 if(!CreateProcessW(nullptr,line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){CloseHandle(file);return -1;}
 WaitForSingleObject(pi.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);CloseHandle(file);
 std::ifstream in(outputFile,std::ios::binary);std::stringstream text;text<<in.rdbuf();output=text.str();return int(code);}
fs::path VcVars(std::string& log){
 wchar_t programs[MAX_PATH]{};if(!GetEnvironmentVariableW(L"ProgramFiles(x86)",programs,MAX_PATH)){log+="Native build: ProgramFiles(x86) is not set.\n";return {};}
 const fs::path vswhere=fs::path(programs)/"Microsoft Visual Studio"/"Installer"/"vswhere.exe";if(!fs::exists(vswhere)){log+="Native build: Visual Studio is not installed (vswhere.exe missing). Install Visual Studio with \"Desktop development with C++\".\n";return {};}
 std::string out;const auto temp=fs::temp_directory_path()/L"e999-vswhere.txt";
 if(RunCommand(Quote(vswhere)+L" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath",temp,out)!=0){log+="Native build: vswhere failed.\n";return {};}
 while(!out.empty()&&(out.back()=='\n'||out.back()=='\r'||out.back()==' '))out.pop_back();const auto first=out.find_first_of("\r\n");if(first!=std::string::npos)out.resize(first);
 const fs::path vcvars=fs::u8path(out)/"VC"/"Auxiliary"/"Build"/"vcvars64.bat";if(out.empty()||!fs::exists(vcvars)){log+="Native build: no Visual Studio with the C++ x64 tools was found.\n";return {};}
 return vcvars;}
fs::file_time_type Newest(const std::vector<fs::path>& files){fs::file_time_type newest{};for(auto& f:files){std::error_code ec;const auto t=fs::last_write_time(f,ec);if(!ec&&t>newest)newest=t;}return newest;}
NativeModule& Self(void* context){return *static_cast<NativeModule*>(context);}
}
bool NativeModule::Build(const fs::path& root,std::string& log){
 const auto native=root/"Native",bin=native/"bin",obj=bin/"obj";const auto sources=Sources(native,false);if(sources.empty()){log+="Native build: no .cpp files in Native.\n";return false;}
 const auto include=SdkInclude();if(include.empty()){log+="Native build: Engine999 SDK headers (Sdk/include) not found next to the engine.\n";return false;}
 const auto vcvars=VcVars(log);if(vcvars.empty())return false;
 std::error_code ec;fs::create_directories(obj,ec);
 std::wstring command=L"call "+Quote(vcvars)+L" >nul && cl /nologo /LD /O2 /std:c++17 /EHsc /MD /utf-8 /W3 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I"+Quote(include)+L" /I"+Quote(native)+L" /Fo"+Quote(obj.wstring()+L"/")+L" /Fe"+Quote(bin/"Game.dll");
 for(auto& s:sources)command+=L" "+Quote(s);command+=L" /link /NOLOGO /INCREMENTAL:NO";
 std::string output;const int code=RunCommand(command,obj/"build.log",output);
 if(code!=0||!fs::exists(bin/"Game.dll")){log+="Native build failed (Native/bin/obj/build.log):\n"+output+"\n";return false;}
 log+="Native build: Native/bin/Game.dll ("+std::to_string(sources.size())+" source"+(sources.size()==1?"":"s")+").\n";return true;}
bool NativeModule::EnsureBuilt(const fs::path& root,std::string& log){
 const auto native=root/"Native",dll=native/"bin"/"Game.dll";if(!fs::is_directory(native))return false;
 const auto sources=Sources(native,true);std::error_code ec;const bool stale=!sources.empty()&&(!fs::exists(dll)||Newest(sources)>fs::last_write_time(dll,ec));
 if(stale&&!Build(root,log))return false;return fs::exists(dll);}
std::unique_ptr<NativeModule> NativeModule::Open(const fs::path& root,std::string& log){
 const auto native=root/"Native",dll=native/"bin"/"Game.dll";if(!fs::is_directory(native))return nullptr;
 if(!EnsureBuilt(root,log))return nullptr;std::error_code ec;
 // Load a copy so Native/bin/Game.dll can be rebuilt while the game runs.
 static std::atomic<unsigned> serial{0};const auto copies=fs::temp_directory_path()/L"Engine999Native";fs::create_directories(copies,ec);
 std::unique_ptr<NativeModule> m(new NativeModule());m->m_Copy=copies/(L"Game-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(++serial)+L".dll");
 fs::copy_file(dll,m->m_Copy,fs::copy_options::overwrite_existing,ec);if(ec){log+="Native module: could not copy Game.dll ("+ec.message()+").\n";return nullptr;}
 HMODULE library=LoadLibraryW(m->m_Copy.c_str());if(!library){log+="Native module: Game.dll did not load (error "+std::to_string(GetLastError())+").\n";return nullptr;}m->m_Library=library;
 const auto entry=reinterpret_cast<E999GetGameModuleFunction>(GetProcAddress(library,"E999GetGameModule"));
 if(!entry){log+="Native module: Game.dll exports no E999GetGameModule (use E999_GAME_MODULE_EXPORT).\n";return nullptr;}
 const E999GameModule* module=nullptr;try{module=entry(E999_GAME_API_VERSION);}catch(...){}
 if(!module||module->version!=E999_GAME_API_VERSION||module->size<sizeof(E999GameModule)){log+="Native module: Game.dll refused or was built for another API version (engine "+std::to_string(E999_GAME_API_VERSION)+").\n";return nullptr;}
 m->m_Module=module;auto api=std::make_unique<E999Api>();std::memset(api.get(),0,sizeof(E999Api));api->version=E999_GAME_API_VERSION;api->size=sizeof(E999Api);api->context=m.get();
 api->log=[](void* c,const char* text){Self(c).logText+=text?text:"";Self(c).logText+="\n";};
 api->time=[](void* c){return Self(c).time;};
 api->frame_stats=[](void* c,E999FrameStats* out){if(!out)return;std::memset(out,0,sizeof(*out));auto* controls=Self(c).Controls();if(!controls)return;const auto& r=controls->frameReport;
  for(int k=0;k<3;++k){out->camera_position[k]=r.cameraPosition[size_t(k)];out->camera_forward[k]=r.cameraForward[size_t(k)];}out->frame_milliseconds=r.frameMilliseconds;out->gpu_milliseconds=r.gpuMilliseconds;
  for(size_t k=0;k<12;++k)out->gpu_passes[k]=r.gpuPasses[k];out->render_objects=r.renderObjects;out->skinned_objects=r.skinnedObjects;out->hidden_objects=r.hiddenObjects;};
 api->object_count=[](void* c)->uint32_t{auto* s=Self(c).session;return s?uint32_t(s->objects.size()):0;};
 api->object_id=[](void* c,uint32_t i)->uint64_t{auto* s=Self(c).session;return s&&i<s->objects.size()?s->objects[i].id:0;};
 api->find=[](void* c,const char* name)->uint64_t{auto* s=Self(c).session;if(!s||!name)return 0;for(auto& o:s->objects)if(o.name==name)return o.id;return 0;};
 api->object_name=[](void* c,uint64_t id)->const char*{auto& m=Self(c);auto* o=m.Find(id);m.nameBuffer=o?o->name:"";return m.nameBuffer.c_str();};
 api->world_position=[](void* c,uint64_t id,float out[3]){auto& m=Self(c);if(!out||!m.Find(id))return 0;const auto world=m.World(id);out[0]=world._41;out[1]=world._42;out[2]=world._43;return 1;};
 api->is_character=[](void* c,uint64_t id){auto* s=Self(c).session;return s&&s->skeletal.count(id)?1:0;};
 api->set_hidden=[](void* c,uint64_t id,int hidden){auto& m=Self(c);if(!m.Find(id))return 0;auto& hint=m.session->runtimeHints[id];if(hint.hidden!=(hidden!=0)){hint.hidden=hidden!=0;m.session->Changed();}return 1;};
 api->set_animation_interval=[](void* c,uint64_t id,uint32_t frames){auto& m=Self(c);if(!m.Find(id)||frames<1||frames>60){m.error="set_animation_interval needs a known id and 1..60 frames";return 0;}m.session->runtimeHints[id].animationInterval=frames;return 1;};
 api->set_graphics=[](void* c,const char* key,const char* value){auto& m=Self(c);m.error.clear();if(!key||!value){m.error="set_graphics needs a key and a value";return 0;}m.Apply(key,value);return m.error.empty()?1:0;};
 api->last_error=[](void* c)->const char*{return Self(c).error.c_str();};
 m->m_Api=std::move(api);log+="Native module loaded: Native/bin/Game.dll\n";return m;}
NativeModule::~NativeModule(){
 if(m_Module&&m_Started&&m_Module->stop){try{m_Module->stop(m_Api.get());}catch(...){}}
 if(m_Library)FreeLibrary(static_cast<HMODULE>(m_Library));std::error_code ec;if(!m_Copy.empty())fs::remove(m_Copy,ec);}
// Per-frame lookups: an id index and a lazy world table (modules query every object each frame; linear finds were O(n^2)).
AuthoringObject* NativeModule::Find(std::uint64_t id){if(!session||!id)return nullptr;if(m_Index.empty()){m_Index.reserve(session->objects.size());for(size_t i=0;i<session->objects.size();++i)m_Index.emplace(session->objects[i].id,i);}auto found=m_Index.find(id);return found==m_Index.end()?nullptr:&session->objects[found->second];}
DirectX::XMFLOAT4X4 NativeModule::World(std::uint64_t id){if(!m_Worlds)m_Worlds.emplace(session->objects);DirectX::XMFLOAT4X4 m;DirectX::XMStoreFloat4x4(&m,m_Worlds->World(id));return m;}
void NativeModule::Apply(const std::string& key,const std::string& value){
 if(!m_Controls||!m_ApplyGraphics){error="Graphics settings are not available here.";return;}
 try{m_ApplyGraphics(*m_Controls,key,value);}catch(const std::exception& e){error=key+": "+e.what();}}
void NativeModule::Update(AuthoringSession& s,double dt,std::string& log){
 session=&s;time+=std::max(0.0,dt);m_Index.clear();m_Worlds.reset();
 auto guard=[&](const char* stage,auto&& call){try{call();}catch(const std::exception& e){log+=std::string("Native ")+stage+" threw: "+e.what()+"\n";}catch(...){log+=std::string("Native ")+stage+" threw an exception.\n";}};
 if(!m_Started){m_Started=true;if(m_Module->start)guard("start",[&]{m_Module->start(m_Api.get());});}
 if(m_Module->update&&dt>0)guard("update",[&]{m_Module->update(m_Api.get(),dt);});
 m_Index.clear();m_Worlds.reset();if(!logText.empty()){log+=logText;logText.clear();}session=nullptr;}
}
