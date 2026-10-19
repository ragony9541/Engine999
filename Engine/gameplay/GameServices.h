#pragma once
#include <array>
#include <map>
#include <vector>
#include <string>
#include <filesystem>
#include <functional>
#include <memory>
#include <cstdint>
namespace e999 {
struct GameUiNode {
 unsigned order=0;std::string kind,text;std::array<float,4> rect{0,0,100,30};
 std::array<float,4> color{.08f,.08f,.1f,1};float value=0;bool visible=true;
 // B-8/B-10: text colour, size (0 = 45% of the rect height), alignment 0 left / 1 centre /
 // 2 right, font family (system or a loaded font file) and image path (kind "image").
 std::array<float,4> textColor{.96f,.96f,.97f,1};float fontSize=0;unsigned align=0;std::string font,image;
 bool operator==(const GameUiNode& o)const{return order==o.order&&kind==o.kind&&text==o.text&&rect==o.rect&&color==o.color&&value==o.value&&visible==o.visible&&textColor==o.textColor&&fontSize==o.fontSize&&align==o.align&&font==o.font&&image==o.image;}
};
// kind: play / stop / stop_all / update / fade (volume = target, pitch = seconds, loop = stop at the end) /
// bus (path = sfx|music|voice|ui, volume) / preload (path) / reverb / occlusion.
// play: bus routes the sound, stream 0 = decode whole, 1 = stream from disk, 2 = auto (music bus or large files), fade = fade-in seconds.
struct AudioCommand {std::string kind,path;std::uint64_t id=0;float volume=1,pitch=1;bool loop=false,spatial=false;std::array<float,3> position{};std::string bus="sfx";int stream=2;float fade=0;};
struct AudioMeter {float amplitude=0;double seconds=0;};
class GameAudio {
public:GameAudio();~GameAudio();// blocked(listener, point): true when level geometry lies between them (audio occlusion; optional).
 void Update(const std::filesystem::path&,std::vector<AudioCommand>&,const std::array<float,3>& listener,const std::array<float,3>& right,bool paused,std::vector<std::uint64_t>* finished=nullptr,std::map<std::uint64_t,AudioMeter>* meters=nullptr,const std::function<bool(const std::array<float,3>&,const std::array<float,3>&)>& blocked={});
 // Current smoothed occlusion 0..1 of a voice (tests / debugging), -1 if unknown.
 float Occlusion(std::uint64_t id)const;unsigned Voices()const;
 // Tests / profiling: hardware (XAudio2) voices, streamed voices, decoded clips held in the cache and their bytes.
 unsigned ActiveVoices()const;unsigned StreamingVoices()const;unsigned CachedClips()const;std::size_t CachedBytes()const;
private:struct Impl;std::unique_ptr<Impl> m_Impl;
};
// Stable project identity is bundled with the game, never the extraction path.
std::filesystem::path EnsureGameIdentity(const std::filesystem::path& root);
// Decodes a WAV/MP3/M4A/WMA file exactly as playback does (validation, tests, editor info).
struct AudioClipInfo{unsigned channels=0,sampleRate=0;std::size_t frames=0;float peak=0;};
AudioClipInfo ProbeAudioFile(const std::filesystem::path& file);
}
