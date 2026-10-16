// Navmesh through Ruby (B-3): Engine.rb bakes the navmesh from the scene's static colliders
// (a floor and a wall with a gap) with nav.build, then nav.walk moves an agent entity to the
// far side. The agent must arrive and pass through the gap; an invalid setting raises.
#define NOMINMAX
#include "Engine/scripting/RubyRunner.h"
#include "Engine/physics/PhysicsWorld.h"
#include "Engine/core/EngineControls.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <windows.h>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static AuthoringObject Box(std::uint64_t id,std::array<float,3> position,std::array<float,3> scale,BodyType body){AuthoringObject o;o.id=id;o.name="box"+std::to_string(id);o.primitive=0;o.position=position;o.scale=scale;o.body=body;return o;}
int main(int argc,char** argv){try{
 const bool cpu=argc>1&&std::string(argv[1])=="--cpu-physics";
 const auto root=std::filesystem::temp_directory_path()/(L"Engine999-nav-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(root/L"Scripts");
 struct Cleanup{std::filesystem::path p;~Cleanup(){std::error_code e;std::filesystem::remove_all(p,e);}} cleanup{root};
 AuthoringSession scene;scene.assetRoot=root;scene.sceneName="Nav.e999project";scene.playing=true;
 scene.objects.push_back(Box(1,{0,-.1f,0},{20,.2f,20},BodyType::Static));      // floor, top at y = 0
 scene.objects.push_back(Box(2,{0,1.5f,-2},{1,3,16},BodyType::Static));        // wall z -10..6
 scene.objects.push_back(Box(3,{0,1.5f,9},{1,3,2},BodyType::Static));          // wall z 8..10 (gap 6..8)
 AuthoringObject agent;agent.id=9;agent.name="agent";agent.primitive=1;agent.position={-5,0,-5};agent.scale={.5f,.5f,.5f};scene.objects.push_back(agent);
 {std::ofstream out(root/L"Scripts/Engine.rb",std::ios::binary);out<<R"(def start
 raise 'bad settings accepted' unless (begin; nav.build(slope: 120); false; rescue RuntimeError; true; end)
 nav.build(radius: 0.4, height: 1.8, climb: 0.4, slope: 45, cell: 0.2)
 @phase = :build
end
def update(dt)
 if @phase == :build && nav.ready?
  puts "navmesh ready #{nav.polygons} polygons"
  @request = nav.walk(9, [5, 0, -5], speed: 6)
  @phase = :walk
 elsif @phase == :build && !nav.building?
  raise "navmesh failed: #{nav.error}"
 end
 if @phase == :walk && @request.ready? && !nav.walking?(9)
  puts "walk done found=#{@request.found?} corners=#{@request.points.size}"
  @phase = :done
 end
end
)";}
 PhysicsWorld physics;if(cpu)physics.SetBackend(PhysicsWorld::Backend::CpuOnly);
 EngineControls controls;RubyRunner ruby;ruby.ClearState();ruby.Start(root,scene,&controls);std::string log,all;
 auto start=GetTickCount64();while(!ruby.Ready()&&GetTickCount64()-start<5000){Need(ruby.Tick(scene,0,log),log);all+=log;log.clear();Sleep(1);}Need(ruby.Ready(),"Ruby did not start: "+all);
 float maxZ=-100;bool done=false;const double dt=1.0/30;
 for(int frame=0;frame<900&&!done;++frame){Need(ruby.Tick(scene,dt,log),log);all+=log;log.clear();physics.Step(scene,dt);
  for(auto& o:scene.objects)if(o.id==9)maxZ=std::max(maxZ,o.position[2]);done=all.find("walk done")!=std::string::npos;Sleep(1);}
 ruby.Stop();std::cout<<all;
 std::array<float,3> end{};for(auto& o:scene.objects)if(o.id==9)end=o.position;
 std::cout<<"agent end "<<end[0]<<", "<<end[1]<<", "<<end[2]<<"; furthest z "<<maxZ<<'\n';
 Need(all.find("navmesh ready")!=std::string::npos,"Navmesh was not built from the static colliders");Need(done&&all.find("found=true")!=std::string::npos,"Walk did not finish with a complete path");
 Need(std::abs(end[0]-5)<.3f&&std::abs(end[2]+5)<.3f&&std::abs(end[1])<.3f,"Agent did not arrive");Need(maxZ>5.4f,"Agent did not go through the gap");
 std::cout<<"Ruby nav.build / nav.walk through static colliders passed ("<<(cpu?"CPU":"default")<<" physics).\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
