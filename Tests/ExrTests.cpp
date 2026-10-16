// OpenEXR input (tinyexr): float EXR terrain heightmaps (first channel 0..1, clamped, same
// precision as 16-bit sources) and 2:1 EXR environment panoramas (linear RGB, negatives
// clamped). Wrong aspect and corrupt files are rejected.
#include "Engine/assets/ExrImage.h"
#include "Engine/assets/Terrain.h"
#include "Engine/renderer/resources/HdrImage.h"
#include "tinyexr.h"
#include <cmath>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#define NOMINMAX
#include <windows.h>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static void Write(const std::filesystem::path& file,int width,int height,const std::vector<float>& rgba,bool half){
 const char* error=nullptr;if(SaveEXR(rgba.data(),width,height,4,half?1:0,file.u8string().c_str(),&error)!=TINYEXR_SUCCESS){std::string message=error?error:"?";if(error)FreeEXRErrorMessage(error);throw std::runtime_error("SaveEXR failed: "+message);}
}
static bool Rejects(const std::function<void()>& f){try{f();}catch(const std::exception&){return true;}return false;}
int main(){try{
 wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);const auto root=std::filesystem::path(executable).parent_path()/"tests"/"exr";std::filesystem::create_directories(root);
 // Heightmap 5 x 4: a ramp along x, with one value above 1 and one below 0.
 const int w=5,h=4;std::vector<float> heights(size_t(w)*h*4,1.f);
 for(int y=0;y<h;++y)for(int x=0;x<w;++x){float v=x/float(w-1);heights[(size_t(y)*w+x)*4]=v;}
 heights[0]=-0.5f;heights[((size_t(h)-1)*w+(w-1))*4]=3.f;Write(root/"ramp.exr",w,h,heights,false);
 const auto image=LoadExrImage(root/"ramp.exr");Need(image.width==w&&image.height==h&&std::abs(image.rgba[2*4]-.5f)<1e-6f,"EXR float roundtrip failed");
 {std::ofstream d(root/"ramp.e999terrain");d<<"E999TERRAIN 1\nheightmap ramp.exr\nsize 40 30\nheight 10\nchunk 64\n";}
 const auto terrain=LoadTerrain(root/"ramp.e999terrain");Need(terrain&&terrain->rows==unsigned(w)&&terrain->columns==unsigned(h),"EXR terrain size wrong");
 // Image pixel (x,y) -> row x, column h-1-y. Middle of the ramp is half the height; clamped ends are 0 and full height.
 const float middle=terrain->Sample(2,1),low=terrain->Sample(0,h-1),high=terrain->Sample(w-1,0);
 std::cout<<"EXR terrain heights: middle "<<middle<<", clamped low "<<low<<", clamped high "<<high<<'\n';
 Need(std::abs(middle-5.f)<.01f&&std::abs(low)<1e-4f&&std::abs(high-10.f)<1e-3f,"EXR terrain heights wrong");
 // Panorama 8 x 4 (half floats), one negative channel.
 std::vector<float> sky(8*4*4,0);for(int i=0;i<8*4;++i){sky[i*4]=2.5f;sky[i*4+1]=.25f;sky[i*4+2]=-.1f;sky[i*4+3]=1;}Write(root/"sky.exr",8,4,sky,true);
 const auto panorama=HdrImage::Load(root/"sky.exr");Need(panorama.width==8&&panorama.height==4&&std::abs(panorama.pixels[0]-2.5f)<1e-3f&&std::abs(panorama.pixels[1]-.25f)<1e-3f&&panorama.pixels[2]==0,"EXR panorama values wrong");
 Write(root/"square.exr",4,4,std::vector<float>(4*4*4,1.f),false);Need(Rejects([&]{HdrImage::Load(root/"square.exr");}),"Non 2:1 EXR panorama accepted");
 {std::ofstream(root/"broken.exr",std::ios::binary)<<"v/1 not an exr";}Need(Rejects([&]{LoadExrImage(root/"broken.exr");}),"Corrupt EXR accepted");
 std::cout<<"EXR float heightmap / panorama / rejection passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
