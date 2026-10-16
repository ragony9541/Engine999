// Material graph (B-5): text roundtrip, validation (unknown types, ranges, dangling links,
// cycles), node values (checker, bricks, noise tiling, ramp normal, texture sampling with sRGB
// decode) and baking into the material slots with the right encodings.
#include "Engine/assets/MaterialGraph.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#define NOMINMAX
#include <windows.h>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static bool Rejects(const std::string& text){try{MaterialGraph::Parse(text);}catch(const std::exception&){return true;}return false;}
int main(){try{
 wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);const auto root=std::filesystem::path(executable).parent_path()/"tests"/"material-graph";std::filesystem::create_directories(root/"Assets"/"Textures");
 // Starter graph roundtrip.
 const auto starter=MaterialGraph::Starter();const auto text=starter.Serialize();const auto parsed=MaterialGraph::Parse(text);Need(parsed==starter&&parsed.Serialize()==text,"Starter graph text roundtrip failed");
 starter.Save(root/"Assets"/"Bricks.e999matgraph");Need(MaterialGraph::Load(root/"Assets"/"Bricks.e999matgraph")==starter,"Graph file roundtrip failed");
 // Validation.
 const std::string head="E999MATGRAPH 1\nsize 64\n";
 Need(Rejects(head+"node 1 sparkle 0 0\n"),"Unknown node type accepted");
 Need(Rejects(head+"node 1 noise 0 0 octaves=20\n"),"Out-of-range octaves accepted");
 Need(Rejects(head+"node 1 noise 0 0 octaves=2.5\n"),"Fractional octaves accepted");
 Need(Rejects(head+"node 1 add 0 0 a=7\n"),"Dangling link accepted");
 Need(Rejects(head+"node 1 add 0 0 a=2\nnode 2 add 0 0 a=1\n"),"Cycle accepted");
 Need(Rejects(head+"node 1 add 0 0 a=1\n"),"Self link accepted");
 Need(Rejects(head+"node 1 add 0 0 colour=1\n"),"Unknown parameter accepted");
 Need(Rejects(head+"node 1 color 0 0 color=1,1\n"),"Wrong vector size accepted");
 Need(Rejects(head+"node 1 output 0 0\nnode 2 output 0 0\n"),"Two outputs accepted");
 Need(Rejects(head+"node 1 texture 0 0 path=\"../secret.png\"\n"),"Path outside Assets accepted");
 Need(Rejects("E999MATGRAPH 1\nsize 8\n"),"Tiny size accepted");Need(Rejects("hello\n"),"Missing header accepted");
 // Node values.
 auto graph=MaterialGraph::Parse(head+"node 1 checker 0 0 scale=2\nnode 2 bricks 0 0 rows=2 columns=1 mortar=0.2 bevel=0\nnode 3 noise 0 0 scale=4 octaves=3\nnode 4 gradient 0 0\nnode 5 normal 0 0 height=4 strength=32\nnode 6 uv 0 0 scale=2,2\nnode 7 checker 0 0 uv=6 scale=2\nnode 8 remap 0 0 a=4 from=0,1 to=1,3\n");
 auto at=[&](std::uint32_t n,float u,float v){return EvaluateMaterialGraph(graph,root,n,u,v);};
 Need(at(1,.25f,.25f)[0]==0&&at(1,.75f,.25f)[0]==1&&at(1,.75f,.75f)[0]==0,"Checker values wrong");
 Need(at(7,.25f,.25f)[0]==0&&at(7,.375f,.125f)[0]==1,"UV scale did not feed the checker");
 Need(at(2,.5f,.25f)[0]==1&&at(2,.5f,.01f)[0]==0&&at(2,.5f,.49f)[0]==0,"Brick mask wrong");
 Need(std::abs(at(3,0.0005f,.3f)[0]-at(3,.9995f,.3f)[0])<.02f&&std::abs(at(3,.3f,.0005f)[0]-at(3,.3f,.9995f)[0])<.02f,"Noise does not tile");
 {float lo=1,hi=0;for(int i=0;i<64;++i){const float n=at(3,i/64.f,std::fmod(i*.37f,1.f))[0];lo=std::min(lo,n);hi=std::max(hi,n);}Need(lo>=0&&hi<=1&&hi-lo>.3f,"Noise range wrong");}
 {const auto n=at(5,.4f,.5f);std::cout<<"ramp normal "<<n[0]<<','<<n[1]<<','<<n[2]<<'\n';Need(n[0]<.45f&&std::abs(n[1]-.5f)<.01f&&n[2]>.5f,"Ramp normal did not tilt against the slope");}
 Need(std::abs(at(8,.5f,.5f)[0]-2)<.01f,"Remap wrong");
 // Texture node: a 2x1 image, left 50% grey sRGB (128) -> linear ~0.216.
 {
  // Write a tiny BMP so ImageData can read it (24-bit, bottom-up).
  const auto bmp=root/"Assets"/"Textures"/"grey.bmp";std::ofstream out(bmp,std::ios::binary);const std::uint32_t rowBytes=8,pixels=rowBytes,fileSize=54+pixels;unsigned char header[54]{'B','M'};
  auto u32=[&](int o,std::uint32_t v){for(int k=0;k<4;++k)header[o+k]=std::uint8_t(v>>(8*k));};u32(2,fileSize);u32(10,54);u32(14,40);u32(18,2);u32(22,1);header[26]=1;header[28]=24;u32(34,pixels);
  out.write(reinterpret_cast<char*>(header),54);const unsigned char row[8]{128,128,128,0,0,255,0,0};out.write(reinterpret_cast<const char*>(row),8);out.close();
  auto textured=MaterialGraph::Parse(head+"node 1 texture 0 0 path=\"Assets/Textures/grey.bmp\"\nnode 2 texture 0 0 path=\"Assets/Textures/grey.bmp\" srgb=0\n");
  const auto linear=EvaluateMaterialGraph(textured,root,1,.25f,.5f),raw=EvaluateMaterialGraph(textured,root,2,.25f,.5f);std::cout<<"texture sRGB "<<linear[0]<<" raw "<<raw[0]<<'\n';
  Need(std::abs(linear[0]-.2158f)<.01f&&std::abs(raw[0]-128/255.f)<.01f,"Texture sampling / sRGB decode wrong");}
 // Bake: starter graph has albedo, normal, roughness and height; values are encoded per slot.
 const unsigned side=512;const auto bake=BakeMaterialGraph(starter,root,side);
 Need(bake.size==side&&bake.Has(0)&&bake.Has(1)&&bake.Has(2)&&!bake.Has(3)&&!bake.Has(4)&&!bake.Has(5)&&bake.Has(6),"Baked slots wrong");
 double normalZ=0,mortarRough=0,brickRough=0;unsigned mortar=0,brick=0;for(size_t i=0;i<size_t(side)*side;++i){normalZ+=bake.maps[1][i*4+2];const bool isMortar=bake.maps[6][i*4]==0;(isMortar?mortarRough:brickRough)+=bake.maps[2][i*4];(isMortar?mortar:brick)++;}
 std::cout<<"bake: mean normal z "<<normalZ/(side*side)<<", roughness mortar "<<mortarRough/std::max(mortar,1u)<<" brick "<<brickRough/std::max(brick,1u)<<", mortar texels "<<mortar<<'\n';
 Need(normalZ/(side*side)>200&&mortar>5000&&brick>mortar&&mortarRough/mortar>brickRough/brick+20,"Baked maps do not follow the graph");
 // Same graph bakes identically (deterministic, multithreaded).
 Need(BakeMaterialGraph(starter,root,side).maps==bake.maps,"Bake is not deterministic");
 std::cout<<"Material graph parse / validation / evaluation / bake passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
