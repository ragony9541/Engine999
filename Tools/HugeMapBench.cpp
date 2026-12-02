// Huge-map benchmark project generator (diagnostic tool, not a CTest). Writes a project that stresses what the game
// direction needs (very large maps, many objects, lights and animated characters): a 4 km ground, a grid of Sponza
// copies far apart, thousands of props, hundreds of point lights and walking mannequins, and a camera that flies over
// it. Run it with Engine.exe --project ... and E999_FRAME_PROFILE=1 / E999_BENCH_LOG to get per-section timings.
//   HugeMapBench <project folder> <Sponza.E999> <Mannequin.E999> [grid=5] [props=3000] [lights=300] [walkers=64]
#include "Engine/authoring/ProjectDocument.h"
#include <windows.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
using namespace e999;
namespace fs=std::filesystem;
static void Link(const fs::path& from,const fs::path& to){std::error_code ec;fs::remove(to,ec);if(!CreateHardLinkW(to.c_str(),from.c_str(),nullptr))fs::copy_file(from,to,fs::copy_options::overwrite_existing);}
int wmain(int argc,wchar_t** argv){try{
 if(argc<4){std::cerr<<"usage: HugeMapBench <project folder> <Sponza.E999> <Mannequin.E999> [grid] [props] [lights] [walkers]\n";return 2;}
 const fs::path root=argv[1];const int grid=argc>4?std::stoi(argv[4]):5,props=argc>5?std::stoi(argv[5]):3000,lights=argc>6?std::stoi(argv[6]):300,walkers=argc>7?std::stoi(argv[7]):64;
 fs::create_directories(root/"Assets"/"Models");fs::create_directories(root/"Scripts");
 Link(argv[2],root/"Assets"/"Models"/"Sponza.E999");
 // Converted models keep their textures in <name>_textures next to the .E999.
 for(int m=2;m<=3;++m){const fs::path textures=fs::path(argv[m]).parent_path()/(fs::path(argv[m]).stem().wstring()+L"_textures");if(fs::is_directory(textures)){fs::create_directories(root/"Assets"/"Models"/textures.filename());for(auto& f:fs::directory_iterator(textures))if(f.is_regular_file())Link(f.path(),root/"Assets"/"Models"/textures.filename()/f.path().filename());}}Link(argv[3],root/"Assets"/"Models"/"Mannequin.E999");
 ProjectDocument doc;doc.root=root;auto& s=doc.session;s.assetRoot=root;s.sceneName="HugeMap";s.defaultLights=true;std::uint64_t next=1;
 auto add=[&](unsigned primitive,const std::string& name,std::array<float,3> position,std::array<float,3> scale)->AuthoringObject&{AuthoringObject o;o.id=next++;o.primitive=primitive;o.name=name;o.position=position;o.scale=scale;s.objects.push_back(o);return s.objects.back();};
 {auto& g=add(0,"Ground",{0,-.5f,0},{4000,1,4000});g.color={.35f,.38f,.32f};g.roughness=.9f;}
 const float spacing=260;for(int x=0;x<grid;++x)for(int z=0;z<grid;++z){auto& o=add(2,"Sponza_"+std::to_string(x)+"_"+std::to_string(z),{(x-(grid-1)*.5f)*spacing,0,(z-(grid-1)*.5f)*spacing},{1,1,1});o.model="Assets/Models/Sponza.E999";}
 std::mt19937 rng(1234);std::uniform_real_distribution<float> u(-1,1),u01(0,1);
 for(int i=0;i<props;++i){const float h=1+u01(rng)*12;auto& o=add(i%3==0?1:0,"Prop"+std::to_string(i),{u(rng)*1800,h*.5f,u(rng)*1800},{1+u01(rng)*6,h,1+u01(rng)*6});o.color={.4f+.4f*u01(rng),.4f+.3f*u01(rng),.3f+.3f*u01(rng)};o.rotation={0,u(rng)*3.14159f,0};}
 for(int i=0;i<lights;++i){auto& o=add(4,"Lamp"+std::to_string(i),{u(rng)*1500,3+u01(rng)*4,u(rng)*1500},{1,1,1});o.color={1,.75f+.25f*u01(rng),.5f+.4f*u01(rng)};o.lightIntensity=60;o.lightRange=20;}
 for(int i=0;i<walkers;++i){auto& o=add(2,"Walker"+std::to_string(i),{u(rng)*60,0,u(rng)*60},{1,1,1});o.model="Assets/Models/Mannequin.E999";o.rotation={0,u(rng)*3.14159f,0};}
 {auto& c=add(6,"Camera",{0,40,-600},{1,1,1});c.primaryCamera=true;c.cameraFov=60;}
 s.nextId=next;doc.Save(root/"HugeMap.e999project");
 std::ofstream(root/"Scripts"/"Engine.rb")<<R"(# Huge-map benchmark: the camera flies a circle over the map, walkers play their walk clip.
def configure_graphics
  graphics.preset = :auto
  graphics.gpu_profiling = true
  graphics.resolution = :window
  graphics.sky = true
  graphics.time_of_day = 15.0
  graphics.clouds = 0.4
end

def start
  @t = 0.0
  @walkers = (0...)"<<walkers<<R"().map { |i| find("Walker#{i}") }.compact
  @walkers.each { |w| skeletal.play(w.id, 'Walk') }
end

def update(dt)
  @t += dt
  a = @t * 0.08
  eye = [Math.sin(a) * 600, 35 + 25 * Math.sin(@t * 0.21), -Math.cos(a) * 600]
  ahead = [Math.sin(a + 0.25) * 600, 15, -Math.cos(a + 0.25) * 600]
  camera.look_at(eye, ahead)
end
)";
 std::cout<<"Wrote "<<s.objects.size()<<" objects to "<<(root/"HugeMap.e999project").u8string()<<'\n';return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
