// OpenEXR reading through tinyexr's single-header loader (BSD-3, pinned 3.2.0 in
// Tools/FetchGameLibraries.ps1) with its bundled miniz for ZIP compression.
#include "ExrImage.h"
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define TINYEXR_USE_MINIZ 1
#define TINYEXR_USE_THREAD 0
#define TINYEXR_USE_OPENMP 0
#define TINYEXR_IMPLEMENTATION
#include "tinyexr.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
namespace e999 {
ExrImage LoadExrImage(const std::filesystem::path& path,std::size_t maxPixels){
 std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("Cannot open EXR "+path.u8string());
 std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),{});if(bytes.empty()||bytes.size()>1024ull*1024*1024)throw std::runtime_error("EXR must be 1 byte..1 GiB: "+path.u8string());
 float* rgba=nullptr;int width=0,height=0;const char* error=nullptr;
 if(LoadEXRFromMemory(&rgba,&width,&height,bytes.data(),bytes.size(),&error)!=TINYEXR_SUCCESS){const std::string message=error?error:"unknown error";if(error)FreeEXRErrorMessage(error);std::free(rgba);throw std::runtime_error("Cannot decode EXR "+path.u8string()+": "+message);}
 ExrImage image;image.width=width;image.height=height;
 if(width<=0||height<=0||std::size_t(width)*std::size_t(height)>maxPixels){std::free(rgba);throw std::runtime_error("EXR is empty or too large: "+path.u8string());}
 image.rgba.assign(rgba,rgba+std::size_t(width)*height*4);std::free(rgba);
 for(float& v:image.rgba)if(!std::isfinite(v))v=0;
 return image;
}
}
#include <fstream>
#include <memory>
void e999::SaveCinemaExr(const std::filesystem::path& path,const float* rgba,int w,int h,bool half){
 unsigned char* data=nullptr;
 const char* error=nullptr;
 const int size=SaveEXRToMemory(rgba,w,h,4,half?1:0,&data,&error);
 std::unique_ptr<unsigned char,decltype(&std::free)> owner(data,std::free);
 if(size<=0){
  std::string message=error?error:"Cinema EXR encode failed";
  if(error)FreeEXRErrorMessage(error);
  throw std::runtime_error(message);
 }
 std::ofstream file(path,std::ios::binary);
 file.exceptions(std::ios::badbit|std::ios::failbit);
 file.write(reinterpret_cast<const char*>(data),size);
 file.close();
}
