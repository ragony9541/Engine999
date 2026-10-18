#define NOMINMAX
#include "GameServices.h"
#include "OggVorbis.h"
#include <Windows.h>
#include <xaudio2.h>
#include <xaudio2fx.h>
#include <chrono>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <cstring>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
namespace e999 {
namespace {void Need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct Wave {WAVEFORMATEX format{};std::vector<unsigned char> bytes;std::vector<float> envelope;};
Wave ReadWave(const std::filesystem::path& file){
 std::ifstream in(file,std::ios::binary);Need(bool(in),"Audio WAV file is missing.");in.seekg(0,std::ios::end);auto size=in.tellg();Need(size>=12&&size<=64*1024*1024,"WAV size must be 12 bytes..64 MiB.");in.seekg(0);std::vector<unsigned char> bytes(static_cast<size_t>(size));in.read(reinterpret_cast<char*>(bytes.data()),size);Need(bool(in),"Cannot read WAV.");
 Need(!std::memcmp(bytes.data(),"RIFF",4)&&!std::memcmp(bytes.data()+8,"WAVE",4),"Audio supports RIFF WAV.");Wave wave;bool format=false,data=false;
 for(size_t offset=12;offset+8<=bytes.size();){unsigned length;std::memcpy(&length,bytes.data()+offset+4,4);auto begin=offset+8;Need(length<=bytes.size()-begin,"Corrupt WAV chunk.");if(!std::memcmp(bytes.data()+offset,"fmt ",4)){Need(length>=16,"Invalid WAV format.");std::memcpy(&wave.format,bytes.data()+begin,16);wave.format.cbSize=0;format=true;}else if(!std::memcmp(bytes.data()+offset,"data",4)){wave.bytes.assign(bytes.begin()+begin,bytes.begin()+begin+length);data=true;}offset=begin+length+(length&1);}
 const auto& f=wave.format;Need(format&&data&&!wave.bytes.empty()&&(f.wFormatTag==WAVE_FORMAT_PCM||f.wFormatTag==WAVE_FORMAT_IEEE_FLOAT)&&f.nChannels>=1&&f.nChannels<=2&&f.nSamplesPerSec>=8000&&f.nSamplesPerSec<=192000&&((f.wFormatTag==WAVE_FORMAT_PCM&&(f.wBitsPerSample==8||f.wBitsPerSample==16||f.wBitsPerSample==24||f.wBitsPerSample==32))||(f.wFormatTag==WAVE_FORMAT_IEEE_FLOAT&&f.wBitsPerSample==32))&&f.nBlockAlign==f.nChannels*f.wBitsPerSample/8&&f.nAvgBytesPerSec==f.nSamplesPerSec*f.nBlockAlign&&wave.bytes.size()%f.nBlockAlign==0,"WAV requires mono/stereo PCM or float32.");size_t frames=wave.bytes.size()/f.nBlockAlign,window=std::max<DWORD>(1,f.nSamplesPerSec/100);for(size_t start=0;start<frames;start+=window){double energy=0;size_t end=std::min(frames,start+window);for(size_t frame=start;frame<end;++frame)for(unsigned channel=0;channel<f.nChannels;++channel){auto* sample=wave.bytes.data()+frame*f.nBlockAlign+channel*f.wBitsPerSample/8;double value=0;if(f.wFormatTag==WAVE_FORMAT_IEEE_FLOAT){float v;std::memcpy(&v,sample,4);value=std::isfinite(v)?std::clamp(v,-1.f,1.f):0;}else if(f.wBitsPerSample==8)value=(int(sample[0])-128)/128.0;else if(f.wBitsPerSample==16){std::int16_t v;std::memcpy(&v,sample,2);value=v/32768.0;}else if(f.wBitsPerSample==24){std::int32_t v=int(sample[0])|(int(sample[1])<<8)|(int(sample[2])<<16);if(v&0x800000)v|=int(0xff000000);value=v/8388608.0;}else {std::int32_t v;std::memcpy(&v,sample,4);value=v/2147483648.0;}energy+=value*value;}wave.envelope.push_back(float(std::sqrt(energy/((end-start)*f.nChannels))));}return wave;
}
// MP3/AAC(.m4a)/WMA decode through Media Foundation (part of Windows) to 16-bit PCM, B-2.
bool Compressed(const std::filesystem::path& file){auto ext=file.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),[](wchar_t c){return wchar_t(towlower(c));});return ext==L".mp3"||ext==L".m4a"||ext==L".wma";}
Wave ReadCompressed(const std::filesystem::path& file){
 Need(std::filesystem::is_regular_file(file),"Audio file is missing.");Need(std::filesystem::file_size(file)<=256ull*1024*1024,"Compressed audio must be <=256 MiB.");
 struct Platform{HRESULT result=MFStartup(MF_VERSION,MFSTARTUP_LITE);~Platform(){if(SUCCEEDED(result))MFShutdown();}} platform;Need(SUCCEEDED(platform.result),"Media Foundation is unavailable.");
 Microsoft::WRL::ComPtr<IMFSourceReader> reader;Need(SUCCEEDED(MFCreateSourceReaderFromURL(file.c_str(),nullptr,&reader)),"Cannot open compressed audio.");
 reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS),FALSE);reader->SetStreamSelection(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),TRUE);
 Microsoft::WRL::ComPtr<IMFMediaType> pcm;MFCreateMediaType(&pcm);pcm->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);pcm->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM);pcm->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);
 Need(SUCCEEDED(reader->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),nullptr,pcm.Get())),"Compressed audio cannot be decoded to PCM.");
 Microsoft::WRL::ComPtr<IMFMediaType> actual;Need(SUCCEEDED(reader->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),&actual)),"Decoded audio format unavailable.");
 WAVEFORMATEX* format=nullptr;UINT32 size=0;Need(SUCCEEDED(MFCreateWaveFormatExFromMFMediaType(actual.Get(),&format,&size)),"Decoded audio format unavailable.");Wave wave;std::memcpy(&wave.format,format,sizeof(WAVEFORMATEX));CoTaskMemFree(format);wave.format.wFormatTag=WAVE_FORMAT_PCM;wave.format.cbSize=0;
 Need(wave.format.nChannels>=1&&wave.format.nChannels<=2&&wave.format.wBitsPerSample==16,"Compressed audio must be mono or stereo.");
 while(true){DWORD flags=0;Microsoft::WRL::ComPtr<IMFSample> sample;Need(SUCCEEDED(reader->ReadSample(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),0,nullptr,&flags,nullptr,&sample)),"Audio decoding failed.");if(flags&MF_SOURCE_READERF_ENDOFSTREAM)break;if(!sample)continue;
  Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;Need(SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)),"Audio decoding failed.");BYTE* data=nullptr;DWORD length=0;Need(SUCCEEDED(buffer->Lock(&data,nullptr,&length)),"Audio decoding failed.");wave.bytes.insert(wave.bytes.end(),data,data+length);buffer->Unlock();Need(wave.bytes.size()<=512ull*1024*1024,"Decoded audio exceeds 512 MiB.");}
 Need(!wave.bytes.empty(),"Compressed audio has no samples.");wave.bytes.resize(wave.bytes.size()-wave.bytes.size()%wave.format.nBlockAlign);
 const size_t frames=wave.bytes.size()/wave.format.nBlockAlign,window=std::max<DWORD>(1,wave.format.nSamplesPerSec/100);
 for(size_t start=0;start<frames;start+=window){double energy=0;size_t end=std::min(frames,start+window);for(size_t frame=start;frame<end;++frame)for(unsigned channel=0;channel<wave.format.nChannels;++channel){std::int16_t v;std::memcpy(&v,wave.bytes.data()+frame*wave.format.nBlockAlign+channel*2,2);energy+=(v/32768.0)*(v/32768.0);}wave.envelope.push_back(float(std::sqrt(energy/((end-start)*wave.format.nChannels))));}
 return wave;
}
bool Ogg(const std::filesystem::path& file){auto ext=file.extension().wstring();std::transform(ext.begin(),ext.end(),ext.begin(),[](wchar_t c){return wchar_t(towlower(c));});return ext==L".ogg";}
// OGG Vorbis through stb_vorbis (OggVorbis.cpp): same limits as the Media Foundation formats.
Wave ReadOgg(const std::filesystem::path& file){
 Need(std::filesystem::is_regular_file(file),"Audio file is missing.");Need(std::filesystem::file_size(file)<=256ull*1024*1024,"Compressed audio must be <=256 MiB.");
 std::ifstream in(file,std::ios::binary);std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),{});Need(bytes.size()>=4&&!std::memcmp(bytes.data(),"OggS",4),"Audio .ogg file is not Ogg.");
 int channels=0,rate=0;std::vector<std::int16_t> samples;Need(DecodeOggVorbis(bytes,channels,rate,samples),"Cannot decode OGG Vorbis audio.");
 Need(channels>=1&&channels<=2&&rate>=8000&&rate<=192000,"OGG audio must be mono or stereo, 8..192 kHz.");Need(samples.size()*2<=512ull*1024*1024,"Decoded audio exceeds 512 MiB.");
 Wave wave;auto& f=wave.format;f.wFormatTag=WAVE_FORMAT_PCM;f.nChannels=WORD(channels);f.nSamplesPerSec=DWORD(rate);f.wBitsPerSample=16;f.nBlockAlign=WORD(channels*2);f.nAvgBytesPerSec=f.nSamplesPerSec*f.nBlockAlign;f.cbSize=0;
 wave.bytes.resize(samples.size()*2);std::memcpy(wave.bytes.data(),samples.data(),wave.bytes.size());
 const size_t frames=samples.size()/channels,window=std::max<DWORD>(1,f.nSamplesPerSec/100);
 for(size_t start=0;start<frames;start+=window){double energy=0;size_t end=std::min(frames,start+window);for(size_t i=start*channels;i<end*channels;++i)energy+=(samples[i]/32768.0)*(samples[i]/32768.0);wave.envelope.push_back(float(std::sqrt(energy/((end-start)*channels))));}
 return wave;
}
Wave ReadAudio(const std::filesystem::path& file){return Ogg(file)?ReadOgg(file):Compressed(file)?ReadCompressed(file):ReadWave(file);}
std::filesystem::path Asset(const std::filesystem::path& root,const std::string& ref){auto relative=std::filesystem::u8path(ref);Need(!relative.is_absolute()&&!relative.empty()&&*relative.begin()==L"Assets"&&(relative.extension()==L".wav"||Compressed(relative)||Ogg(relative)),"Audio path must be Assets/... .wav, .ogg, .mp3, .m4a or .wma.");for(auto& part:relative)Need(part!=L".."&&part!=L"."&&part.wstring().find(L':')==std::wstring::npos,"Invalid audio path.");auto resolved=std::filesystem::weakly_canonical(root/relative);auto rel=resolved.lexically_relative(std::filesystem::weakly_canonical(root));Need(!rel.empty()&&*rel.begin()!=L"..","Audio escapes project.");return resolved;}
}
struct GameAudio::Impl {
 struct Apartment {HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(result))CoUninitialize();}} apartment;
 IXAudio2* engine=nullptr;IXAudio2MasteringVoice* master=nullptr;unsigned channels=0,sampleRate=48000;
 // Room reverb (XAudio2 I3DL2 reverb) on a stereo submix every voice also sends to; volume = wet mix.
 IXAudio2SubmixVoice* reverb=nullptr;bool occlusion=true;std::chrono::steady_clock::time_point last=std::chrono::steady_clock::now();
 struct Voice {IXAudio2SourceVoice* voice=nullptr;Wave wave;AudioCommand command;float occluded=0;~Voice(){if(voice)voice->DestroyVoice();}};
 std::map<std::uint64_t,std::unique_ptr<Voice>> voices;
 Impl(){Need(SUCCEEDED(XAudio2Create(&engine,0)),"XAudio2 initialization failed.");auto result=engine->CreateMasteringVoice(&master);if(FAILED(result)){engine->Release();engine=nullptr;throw std::runtime_error("Cannot open audio output device. HRESULT: "+std::to_string(unsigned(result)));}XAUDIO2_VOICE_DETAILS details;master->GetVoiceDetails(&details);channels=details.InputChannels;sampleRate=details.InputSampleRate;
  IUnknown* effect=nullptr;if(SUCCEEDED(XAudio2CreateReverb(&effect,0))){XAUDIO2_EFFECT_DESCRIPTOR descriptor{effect,TRUE,2};XAUDIO2_EFFECT_CHAIN chain{1,&descriptor};if(FAILED(engine->CreateSubmixVoice(&reverb,2,sampleRate,0,0,nullptr,&chain)))reverb=nullptr;effect->Release();if(reverb)reverb->SetVolume(0);}}
 ~Impl(){voices.clear();if(reverb)reverb->DestroyVoice();if(master)master->DestroyVoice();if(engine)engine->Release();}
 void Play(const std::filesystem::path& root,const AudioCommand& command){Need(voices.size()<64||voices.count(command.id),"Audio voice limit is 64.");auto next=std::make_unique<Voice>();next->command=command;next->wave=ReadAudio(Asset(root,command.path));Need(!command.spatial||next->wave.format.nChannels==1,"Spatial audio must be mono.");
  XAUDIO2_SEND_DESCRIPTOR sends[2]={{0,master},{0,reverb}};XAUDIO2_VOICE_SENDS list{reverb?2u:1u,sends};
  Need(SUCCEEDED(engine->CreateSourceVoice(&next->voice,&next->wave.format,XAUDIO2_VOICE_USEFILTER,4.0f,nullptr,&list)),"Audio voice creation failed.");XAUDIO2_BUFFER buffer{};buffer.AudioBytes=unsigned(next->wave.bytes.size());buffer.pAudioData=next->wave.bytes.data();buffer.Flags=XAUDIO2_END_OF_STREAM;buffer.LoopCount=command.loop?XAUDIO2_LOOP_INFINITE:0;Need(SUCCEEDED(next->voice->SubmitSourceBuffer(&buffer)),"Audio buffer submission failed.");voices[command.id]=std::move(next);}
 void Reverb(const std::string& preset,float mix){
  if(!reverb)return;if(preset=="off"||mix<=0){Need(SUCCEEDED(reverb->SetVolume(0)),"Cannot set reverb.");return;}
  XAUDIO2FX_REVERB_I3DL2_PARAMETERS room=XAUDIO2FX_I3DL2_PRESET_ROOM;
  if(preset=="hall")room=XAUDIO2FX_I3DL2_PRESET_CONCERTHALL;else if(preset=="cave")room=XAUDIO2FX_I3DL2_PRESET_CAVE;else if(preset=="forest")room=XAUDIO2FX_I3DL2_PRESET_FOREST;else if(preset=="underwater")room=XAUDIO2FX_I3DL2_PRESET_UNDERWATER;
  room.WetDryMix=100;XAUDIO2FX_REVERB_PARAMETERS native{};ReverbConvertI3DL2ToNative(&room,&native);
  Need(SUCCEEDED(reverb->SetEffectParameters(0,&native,sizeof(native)))&&SUCCEEDED(reverb->SetVolume(mix)),"Cannot set reverb.");}
};
GameAudio::GameAudio()=default;GameAudio::~GameAudio()=default;
unsigned GameAudio::Voices()const{return m_Impl?unsigned(m_Impl->voices.size()):0;}
float GameAudio::Occlusion(std::uint64_t id)const{if(!m_Impl)return -1;auto found=m_Impl->voices.find(id);return found==m_Impl->voices.end()?-1.f:found->second->occluded;}
void GameAudio::Update(const std::filesystem::path& root,std::vector<AudioCommand>& commands,const std::array<float,3>& listener,const std::array<float,3>& right,bool paused,std::vector<std::uint64_t>* finished,std::map<std::uint64_t,AudioMeter>* meters,const std::function<bool(const std::array<float,3>&,const std::array<float,3>&)>& blocked){
 if(meters)meters->clear();if(!m_Impl&&commands.empty())return;if(!m_Impl)m_Impl=std::make_unique<Impl>();auto& audio=*m_Impl;
 const auto now=std::chrono::steady_clock::now();const float dt=std::clamp(std::chrono::duration<float>(now-audio.last).count(),0.f,.25f);audio.last=now;
 for(auto& command:commands){if(command.kind=="play")audio.Play(root,command);else if(command.kind=="stop")audio.voices.erase(command.id);else if(command.kind=="stop_all")audio.voices.clear();else if(command.kind=="reverb")audio.Reverb(command.path,command.volume);else if(command.kind=="occlusion")audio.occlusion=command.volume>.5f;else if(command.kind=="update"){auto found=audio.voices.find(command.id);if(found!=audio.voices.end()){auto& current=found->second->command;current.volume=command.volume;current.pitch=command.pitch;current.position=command.position;}}}commands.clear();
 // Horizontal listener forward from its right vector (Application passes right = (f.z, 0, -f.x)).
 const std::array<float,3> forward{-right[2],0,right[0]};
 for(auto it=audio.voices.begin();it!=audio.voices.end();){auto& v=*it->second;XAUDIO2_VOICE_STATE state{};v.voice->GetState(&state);if(!state.BuffersQueued){if(finished&&finished->size()<256)finished->push_back(it->first);it=audio.voices.erase(it);continue;}auto frame=state.SamplesPlayed;auto total=v.wave.bytes.size()/v.wave.format.nBlockAlign;if(v.command.loop)frame%=total;if(meters){auto window=std::max<DWORD>(1,v.wave.format.nSamplesPerSec/100);float amplitude=v.wave.envelope[std::min<size_t>(frame/window,v.wave.envelope.size()-1)];(*meters)[it->first]={paused?0.f:amplitude,double(frame)/v.wave.format.nSamplesPerSec};}
  float volume=v.command.volume,cutoff=1;
  if(v.command.spatial){std::array<float,3> offset;float square=0,dot=0,front=0;for(int i=0;i<3;++i){offset[i]=v.command.position[i]-listener[i];square+=offset[i]*offset[i];dot+=offset[i]*right[i];front+=offset[i]*forward[i];}float distance=std::sqrt(square);volume/=1+square*.04f;float pan=distance>.001f?std::clamp(dot/distance,-1.f,1.f):0;std::vector<float> matrix(audio.channels,0);if(audio.channels==1)matrix[0]=1;else {matrix[0]=std::sqrt((1-pan)*.5f);matrix[1]=std::sqrt((1+pan)*.5f);}Need(SUCCEEDED(v.voice->SetOutputMatrix(audio.master,1,audio.channels,matrix.data())),"Cannot update spatial audio.");
   // Occlusion: sweep from the listener to 0.6 m short of the source (its own collider), smoothed over ~0.15 s.
   float target=0;if(audio.occlusion&&blocked&&distance>.8f){std::array<float,3> stop;for(int i=0;i<3;++i)stop[i]=v.command.position[i]-offset[i]/distance*.6f;target=blocked(listener,stop)?1.f:0.f;}
   v.occluded+=(target-v.occluded)*std::min(1.f,dt*7);volume*=1-.55f*v.occluded;
   // Simple head shadow: sources behind the listener lose some treble.
   const float behind=distance>.001f?std::clamp(-front/distance,0.f,1.f):0;cutoff=(1-.85f*v.occluded)*(1-.15f*behind);}
  XAUDIO2_FILTER_PARAMETERS filter{LowPassFilter,[&]{/* cutoff 1 = open (fs/6, coefficient 1); lower values fall exponentially towards 300 Hz */const float top=float(v.wave.format.nSamplesPerSec)/6,hz=300*std::pow(top/300,std::clamp(cutoff,0.f,1.f));return std::min(1.f,2*std::sin(3.14159265f*hz/float(v.wave.format.nSamplesPerSec)));}(),1.f};
  Need(SUCCEEDED(v.voice->SetFilterParameters(&filter))&&SUCCEEDED(v.voice->SetVolume(volume))&&SUCCEEDED(v.voice->SetFrequencyRatio(v.command.pitch)),"Cannot update audio voice.");Need(SUCCEEDED(paused?v.voice->Stop():v.voice->Start()),"Cannot pause/resume audio.");++it;}
}
AudioClipInfo ProbeAudioFile(const std::filesystem::path& file){
 struct Apartment{HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(result))CoUninitialize();}} apartment;
 auto wave=ReadAudio(file);AudioClipInfo info{wave.format.nChannels,wave.format.nSamplesPerSec,wave.bytes.size()/wave.format.nBlockAlign,0};for(float v:wave.envelope)info.peak=std::max(info.peak,v);return info;}
std::filesystem::path EnsureGameIdentity(const std::filesystem::path& root){auto file=root/L"Game.id";if(!std::filesystem::exists(file)){GUID id{};Need(SUCCEEDED(CoCreateGuid(&id)),"Cannot create game identity.");wchar_t value[40]{};StringFromGUID2(id,value,40);std::string text;for(wchar_t c:std::wstring(value))text+=char(c);text+='\n';HANDLE handle=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(handle!=INVALID_HANDLE_VALUE){DWORD written=0;bool ok=WriteFile(handle,text.data(),DWORD(text.size()),&written,nullptr)&&written==text.size();FlushFileBuffers(handle);CloseHandle(handle);Need(ok,"Cannot save game identity.");}else Need(GetLastError()==ERROR_FILE_EXISTS,"Cannot write Game.id; give the project a writable folder.");}std::ifstream in(file);std::string id;std::getline(in,id);Need(id.size()==38&&id.front()=='{'&&id.back()=='}'&&id.find_first_not_of("{}-0123456789ABCDEFabcdef")==std::string::npos,"Invalid Game.id.");return file;}
}
