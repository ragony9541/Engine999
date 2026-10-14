#include "Engine/assets/HairCurves.h"
#include <iostream>
#include <stdexcept>
int wmain(int argc,wchar_t** argv){try{
 if(argc!=3)throw std::runtime_error("Usage: HairConverter input.e999curves output.E999");
 const std::filesystem::path input=argv[1],output=argv[2];auto companion=e999::HairCurveSidecar(output);
 if(std::filesystem::exists(output)||std::filesystem::exists(companion))throw std::runtime_error("Choose a new output filename; existing hair assets are preserved.");
 auto asset=e999::LoadHairCurves(input);e999::E999File::Save(output,asset);
 try{std::filesystem::copy_file(input,companion);}catch(...){std::error_code ignored;std::filesystem::remove(output,ignored);throw;}
 std::cout<<"RTXCR curve conversion: "<<asset.meshes[0].indices.size()/3<<" triangles.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
