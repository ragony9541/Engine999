#pragma once
#include <cstdint>
#include <vector>
namespace e999 {
// Decodes a whole .ogg (Vorbis) file to interleaved 16-bit PCM. False for invalid data.
bool DecodeOggVorbis(const std::vector<unsigned char>& bytes,int& channels,int& sampleRate,std::vector<std::int16_t>& samples);
// Incremental decoder for streamed music: keeps the compressed file in memory and decodes on demand.
class OggVorbisStream {
public:
 OggVorbisStream()=default;OggVorbisStream(const OggVorbisStream&)=delete;OggVorbisStream& operator=(const OggVorbisStream&)=delete;~OggVorbisStream();
 bool Open(std::vector<unsigned char> bytes);
 // Interleaved 16-bit frames written to out (frames * channels values); 0 at the end.
 int Read(std::int16_t* out,int frames);
 void Rewind();
 int channels=0,sampleRate=0;std::uint64_t frames=0;
private:
 std::vector<unsigned char> m_Bytes;void* m_Handle=nullptr;
};
}
