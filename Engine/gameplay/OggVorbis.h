#pragma once
#include <cstdint>
#include <vector>
namespace e999 {
// Decodes a whole .ogg (Vorbis) file to interleaved 16-bit PCM. False for invalid data.
bool DecodeOggVorbis(const std::vector<unsigned char>& bytes,int& channels,int& sampleRate,std::vector<std::int16_t>& samples);
}
