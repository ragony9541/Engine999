// Fluids through the real Run path: a script calls fluid.emitter in start, the Application creates
// FluidSimulation on its device/queue and both renderers composite it (D3D12 validation on).
// Raster and RT runs each check that the emitter reached Flow and that blocks are simulated, then
// graphics.<profile>.fluid = false from the script releases the simulation.
#include "Engine/core/Application.h"
#include "Engine/scripting/RubyRunner.h"
#include "Engine/assets/E999File.h"
#include "Engine/assets/Terrain.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
int main(){try{
 std::cout.setf(std::ios::unitbuf);
 wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const auto root=std::filesystem::path(temp)/(L"e999-fluid-runtime-"+std::to_wstring(GetCurrentProcessId()));
 std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Scripts");
 struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
 // After 1.5 s of simulation the script turns fluids off in the active profile.
 {std::ofstream(root/"Scripts"/"Engine.rb")<<"def start\n fluid.emitter('torch', position: [0,0.3,0], radius: 0.15, velocity: [0,2,0])\n @t=0\nend\n"
   "def update(dt)\n @t+=dt\n if @t>1.5\n  graphics.raster.fluid=false\n  graphics.rt.fluid=false\n end\nend\n";}
 // Smoke obstacles from assets: a static model (bounding box) and a terrain (8x8 boxes).
 {std::filesystem::create_directories(root/"Assets");ModelAsset box;AssetMesh mesh;mesh.name="box";for(auto p:std::vector<std::array<float,3>>{{-1,0,-1},{1,0,-1},{1,1,1},{-1,1,1}}){AssetVertex v;v.position=p;mesh.vertices.push_back(v);}mesh.indices={0,2,1,0,3,2};box.meshes.push_back(mesh);
  AssetMaterial material;material.name="m";box.materials={material};AssetObject object;object.name="o";box.objects={object};E999File::Save(root/"Assets"/"Box.E999",box);
  {std::ofstream raw(root/"Assets"/"Hills.r16",std::ios::binary);for(int y=0;y<17;++y)for(int x=0;x<17;++x){const std::uint16_t h=std::uint16_t((x*x+y*y)*100);raw.write(reinterpret_cast<const char*>(&h),2);}}
  TerrainDescription terrain;terrain.heightmap="Hills.r16";terrain.sizeX=terrain.sizeZ=20;terrain.height=4;terrain.chunk=16;WriteTerrainDescription(root/"Assets"/"Hills.e999terrain",terrain);} for(const bool rt:{false,true}){
  AuthoringSession session;session.assetRoot=root;AuthoringObject floor;floor.id=1;floor.name="Floor";floor.position={0,-.05f,0};floor.scale={6,.1f,6};session.objects.push_back(floor);AuthoringObject model;model.id=2;model.name="Box";model.primitive=2;model.model="Assets/Box.E999";model.position={3,0,0};model.body=BodyType::Static;session.objects.push_back(model);AuthoringObject hills;hills.id=3;hills.name="Hills";hills.primitive=2;hills.model="Assets/Hills.e999terrain";hills.position={0,-4,0};session.objects.push_back(hills);session.nextId=4;
  EngineControls control;control.renderWidth=640;control.renderHeight=360;control.renderer=rt?RendererMode::RayTracing:RendererMode::Raster;control.Changed();
  RubyRunner ruby;ruby.ClearState();ruby.Start(root,session,&control);std::string log;const auto start=GetTickCount64();
  while(!ruby.Ready()&&GetTickCount64()-start<10000){if(!ruby.Tick(session,0,log))throw std::runtime_error(log);Sleep(1);}
  if(!ruby.Ready())throw std::runtime_error("Fluid script did not start: "+log);
  session.playing=true;double previous=0;unsigned maxBlocks=0,emitters=0,colliders=0;bool released=false,done=false;std::string message;
  ApplicationHost host;host.authoring=&session;host.controls=&control;host.validateGpu=true;
  host.update=[&](const EngineStatus& status){
   if(!ruby.Tick(session,std::max(0.0,status.simulationSeconds-previous),log))throw std::runtime_error(log);previous=status.simulationSeconds;
   maxBlocks=std::max(maxBlocks,status.fluidBlocks);colliders=std::max(colliders,status.fluidColliders);emitters=std::max(emitters,status.fluidEmitters);if(!status.message.empty())message=status.message;
   if(status.simulationSeconds>1.9&&maxBlocks>0&&status.fluidBlocks==0&&status.fluidEmitters==0)released=true;
   if(released||status.simulationSeconds>6){done=true;control.running=false;}
  };
  Application app;app.Run(host);ruby.Stop();
  const char* name=rt?"RT":"Raster";
  std::cout<<name<<": emitters "<<emitters<<", peak Flow blocks "<<maxBlocks<<", released after fluid=false "<<(released?"yes":"no")<<(message.empty()?"":", status: "+message)<<'\n';
  if(message.find("Flow")!=std::string::npos&&message.find("unavailable")!=std::string::npos)throw std::runtime_error(std::string(name)+": "+message);
  if(!done||emitters!=1||maxBlocks==0)throw std::runtime_error(std::string(name)+": the script's fluid emitter was not simulated");
  std::cout<<name<<": smoke colliders "<<colliders<<" (floor has no body; model box 1 + terrain 64)\n";if(colliders!=65)throw std::runtime_error(std::string(name)+": model / terrain smoke colliders missing");
  if(!released)throw std::runtime_error(std::string(name)+": graphics fluid=false did not release the simulation");
 }
 std::cout<<"Script fluid emitters simulate and composite during Run (Raster and RT, D3D12 validation) passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
