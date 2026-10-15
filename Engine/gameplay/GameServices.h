#pragma once
#include <array>
#include <map>
#include <vector>
#include <string>
#include <filesystem>
#include <memory>
#include <cstdint>
namespace e999 {
struct GameUiNode {
 unsigned order=0;std::string kind,text;std::array<float,4> rect{0,0,100,30};
 std::array<float,4> color{.08f,.08f,.1f,1};float value=0;bool visible=true;
 bool operator==(const GameUiNode& o)const{return order==o.order&&kind==o.kind&&text==o.text&&rect==o.rect&&color==o.color&&value==o.value&&visible==o.visible;}
};
struct AudioCommand {std::string kind,path;std::uint64_t id=0;float volume=1,pitch=1;bool loop=false,spatial=false;std::array<float,3> position{};};
struct AudioMeter {float amplitude=0;double seconds=0;};
class GameAudio {
public:GameAudio();~GameAudio();void Update(const std::filesystem::path&,std::vector<AudioCommand>&,const std::array<float,3>& listener,const std::array<float,3>& right,bool paused,std::vector<std::uint64_t>* finished=nullptr,std::map<std::uint64_t,AudioMeter>* meters=nullptr);unsigned Voices()const;
private:struct Impl;std::unique_ptr<Impl> m_Impl;
};
// Stable project identity is bundled with the game, never the extraction path.
std::filesystem::path EnsureGameIdentity(const std::filesystem::path& root);
// Decodes a WAV/MP3/M4A/WMA file exactly as playback does (validation, tests, editor info).
struct AudioClipInfo{unsigned channels=0,sampleRate=0;std::size_t frames=0;float peak=0;};
AudioClipInfo ProbeAudioFile(const std::filesystem::path& file);
}
