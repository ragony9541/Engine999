// OGG Vorbis decode (B-2 follow-up) through stb_vorbis 1.22 (public domain / MIT, pinned in
// Tools/FetchGameLibraries.ps1). stb_vorbis defines short macros, so it is compiled only here.
#include "OggVorbis.h"
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define STB_VORBIS_NO_STDIO
#include "stb_vorbis.c"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <cstdlib>
#include <limits>
namespace e999 {
bool DecodeOggVorbis(const std::vector<unsigned char>& bytes,int& channels,int& sampleRate,std::vector<std::int16_t>& samples){
 if(bytes.empty()||bytes.size()>std::size_t(std::numeric_limits<int>::max()))return false;
 short* output=nullptr;channels=0;sampleRate=0;
 const int frames=stb_vorbis_decode_memory(bytes.data(),int(bytes.size()),&channels,&sampleRate,&output);
 if(frames<=0||!output||channels<=0){std::free(output);return false;}
 samples.assign(output,output+std::size_t(frames)*std::size_t(channels));std::free(output);return true;
}
}
