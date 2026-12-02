// Native game module (Sdk/include/Engine999/Game.h, Engine/scripting/NativeModule): a project's Native/Game.cpp is built
// into Native/bin/Game.dll with the installed Visual Studio tools when Run starts, then runs after each Ruby tick:
// it moves an object, changes a graphics setting with the Engine.rb key, and exchanges messages with Ruby
// (native.message -> message(), api->send -> on_native). A broken source reports the compiler error instead of loading.
#include "Engine/scripting/RubyRunner.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
int main(){try{
 wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const auto root=std::filesystem::path(temp)/(L"e999-native-"+std::to_wstring(GetCurrentProcessId()));
 std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Scripts");std::filesystem::create_directories(root/"Native");
 struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
 {std::ofstream(root/"Scripts"/"Engine.rb")<<"def start\n native.message('hello', 'from ruby')\nend\ndef on_native(event, payload)\n puts \"native says #{event}: #{payload}\"\nend\n";}
 {std::ofstream(root/"Native"/"Game.cpp")<<R"(#include <Engine999/Game.h>
#include <string>
static uint64_t box=0;
static void Start(const E999Api* api){box=api->find(api->context,"Box");api->log(api->context,box?"native start: found Box":"native start: no Box");
 if(!api->set_graphics(api->context,"rt_lens","vintage"))api->log(api->context,api->last_error(api->context));
 if(api->set_graphics(api->context,"rt_lens","not_a_lens"))api->log(api->context,"invalid lens accepted");}
static void Update(const E999Api* api,double dt){float p[3];if(api->get_position(api->context,box,p)){p[0]+=float(dt);api->set_position(api->context,box,p);}}
static void Message(const E999Api* api,const char* event,const char* payload){std::string reply=std::string(payload)+"!";api->send(api->context,"reply",reply.c_str());(void)event;}
E999_GAME_MODULE_EXPORT const E999GameModule* E999GetGameModule(uint32_t version){static E999GameModule m{E999_GAME_API_VERSION,sizeof(E999GameModule),Start,Update,nullptr,Message};return version==E999_GAME_API_VERSION?&m:nullptr;}
)";}
 AuthoringSession session;session.assetRoot=root;AuthoringObject box;box.id=1;box.name="Box";box.position={0,1,0};session.objects.push_back(box);session.nextId=2;
 EngineControls control;RubyRunner ruby;ruby.ClearState();std::string log;
 ruby.Start(root,session,&control);
 const auto start=GetTickCount64();while(GetTickCount64()-start<20000){if(!ruby.Tick(session,1.0/60,log))throw std::runtime_error(log);if(log.find("native says reply: from ruby!")!=std::string::npos&&session.objects[0].position[0]>.2f)break;Sleep(2);}
 ruby.Stop();std::cout<<log;
 Need(log.find("Native build: Native/bin/Game.dll")!=std::string::npos,"Native module was not built");
 Need(log.find("native start: found Box")!=std::string::npos,"Native start did not find the object");
 Need(control.rtCinema.lens==2,"Native set_graphics did not set rt.lens = :vintage");
 Need(log.find("invalid lens accepted")==std::string::npos,"Invalid graphics value accepted");
 Need(log.find("native says reply: from ruby!")!=std::string::npos,"Ruby <-> native messages did not round-trip");
 Need(session.objects[0].position[0]>.2f,"Native update did not move the object");
 // A compile error is reported (Native/bin/obj/build.log) and nothing is loaded.
 std::filesystem::remove_all(root/"Native"/"bin");{std::ofstream(root/"Native"/"Game.cpp")<<"this is not C++\n";}
 std::string broken;ruby.Start(root,session,&control);ruby.Tick(session,0,broken);ruby.Stop();
 Need(broken.find("Native build failed")!=std::string::npos,"Broken native source was not reported: "+broken);
 std::cout<<"Native module build, load, update, graphics and Ruby messages passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
