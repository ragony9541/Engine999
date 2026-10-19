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
OggVorbisStream::~OggVorbisStream(){if(m_Handle)stb_vorbis_close(static_cast<stb_vorbis*>(m_Handle));}
bool OggVorbisStream::Open(std::vector<unsigned char> bytes){
 if(m_Handle){stb_vorbis_close(static_cast<stb_vorbis*>(m_Handle));m_Handle=nullptr;}
 if(bytes.empty()||bytes.size()>std::size_t(std::numeric_limits<int>::max()))return false;m_Bytes=std::move(bytes);
 int error=0;auto* vorbis=stb_vorbis_open_memory(m_Bytes.data(),int(m_Bytes.size()),&error,nullptr);if(!vorbis)return false;
 const auto info=stb_vorbis_get_info(vorbis);channels=info.channels;sampleRate=int(info.sample_rate);frames=stb_vorbis_stream_length_in_samples(vorbis);m_Handle=vorbis;return channels>0;
}
int OggVorbisStream::Read(std::int16_t* out,int count){
 if(!m_Handle||count<=0)return 0;return stb_vorbis_get_samples_short_interleaved(static_cast<stb_vorbis*>(m_Handle),channels,out,count*channels);
}
void OggVorbisStream::Rewind(){if(m_Handle)stb_vorbis_seek_start(static_cast<stb_vorbis*>(m_Handle));}
}
