// Native optimisation module (Sdk/include/Engine999/Game.h, Engine/scripting/NativeModule): a project's Native/Game.cpp
// is built into Native/bin/Game.dll with the installed Visual Studio tools when Run starts, then runs after each Ruby
// tick. It reads the frame (objects, world positions, the engine's frame report) and applies optimisation hints:
// set_hidden culls a far object (runtime hint only, the object itself is unchanged), set_animation_interval slows a
// character, set_graphics changes an engine setting with the Engine.rb key. A broken source reports the compiler error.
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
 {std::ofstream(root/"Scripts"/"Engine.rb")<<"def start\n puts 'ruby started'\nend\n";}
 {std::ofstream(root/"Native"/"Game.cpp")<<R"(#include <Engine999/Game.h>
#include <string>
static void Start(const E999Api* api){
 if(!api->set_graphics(api->context,"rt_mega_geometry_error","4"))api->log(api->context,api->last_error(api->context));
 if(api->set_graphics(api->context,"rt_lens","not_a_lens"))api->log(api->context,"invalid value accepted");}
static void Update(const E999Api* api,double){
 E999FrameStats frame;api->frame_stats(api->context,&frame);
 for(uint32_t i=0;i<api->object_count(api->context);++i){uint64_t id=api->object_id(api->context,i);float p[3];if(!api->world_position(api->context,id,p))continue;
  float dx=p[0]-frame.camera_position[0],dz=p[2]-frame.camera_position[2];const bool distant=dx*dx+dz*dz>500.f*500.f;
  api->set_hidden(api->context,id,distant?1:0);if(distant)api->set_animation_interval(api->context,id,4);}
 static bool once=false;if(!once){once=true;std::string line="native sees "+std::to_string(api->object_count(api->context))+" objects, far child at x="+[&]{float p[3]{};api->world_position(api->context,api->find(api->context,"FarChild"),p);return std::to_string(int(p[0]));}();api->log(api->context,line.c_str());}}
E999_GAME_MODULE_EXPORT const E999GameModule* E999GetGameModule(uint32_t version){static E999GameModule m{E999_GAME_API_VERSION,sizeof(E999GameModule),Start,Update,nullptr};return version==E999_GAME_API_VERSION?&m:nullptr;}
)";}
 // Near (origin) and far (a child 900 m away through its parent): world positions follow the hierarchy.
 AuthoringSession session;session.assetRoot=root;
 AuthoringObject close;close.id=1;close.name="Near";close.position={0,0,0};session.objects.push_back(close);
 AuthoringObject parent;parent.id=2;parent.name="FarParent";parent.position={600,0,0};session.objects.push_back(parent);
 AuthoringObject child;child.id=3;child.parent=2;child.name="FarChild";child.position={300,0,0};session.objects.push_back(child);session.nextId=4;
 EngineControls control;control.frameReport.cameraPosition={0,2,0};RubyRunner ruby;ruby.ClearState();std::string log;
 ruby.Start(root,session,&control);
 const auto start=GetTickCount64();while(GetTickCount64()-start<20000){if(!ruby.Tick(session,1.0/60,log))throw std::runtime_error(log);if(log.find("native sees")!=std::string::npos&&session.runtimeHints.count(3))break;Sleep(2);}
 ruby.Stop();std::cout<<log;
 Need(log.find("Native build: Native/bin/Game.dll")!=std::string::npos,"Native module was not built");
 Need(log.find("native sees 3 objects, far child at x=900")!=std::string::npos,"Native module did not read objects / world positions");
 Need(control.rtMegaGeometryError==4,"Native set_graphics did not change rt.mega_geometry_error");
 Need(log.find("invalid value accepted")==std::string::npos,"Invalid graphics value accepted");
 Need(session.runtimeHints.count(3)&&session.runtimeHints[3].hidden&&session.runtimeHints[3].animationInterval==4,"Far object was not culled / slowed");
 Need(!session.runtimeHints[1].hidden,"Near object was culled");
 Need(session.objects[2].position[0]==300&&session.objects[2].enabled,"Native module changed game state");
 // A compile error is reported (Native/bin/obj/build.log) and nothing is loaded.
 std::filesystem::remove_all(root/"Native"/"bin");{std::ofstream(root/"Native"/"Game.cpp")<<"this is not C++\n";}
 std::string broken;ruby.Start(root,session,&control);ruby.Tick(session,0,broken);ruby.Stop();
 Need(broken.find("Native build failed")!=std::string::npos,"Broken native source was not reported: "+broken);
 std::cout<<"Native optimisation module: build, load, frame read, culling / animation hints, settings and errors passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
