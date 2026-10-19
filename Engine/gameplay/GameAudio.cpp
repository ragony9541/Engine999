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
#include <x3daudio.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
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
bool ValidFormat(const WAVEFORMATEX& f){return (f.wFormatTag==WAVE_FORMAT_PCM||f.wFormatTag==WAVE_FORMAT_IEEE_FLOAT)&&f.nChannels>=1&&f.nChannels<=2&&f.nSamplesPerSec>=8000&&f.nSamplesPerSec<=192000&&((f.wFormatTag==WAVE_FORMAT_PCM&&(f.wBitsPerSample==8||f.wBitsPerSample==16||f.wBitsPerSample==24||f.wBitsPerSample==32))||(f.wFormatTag==WAVE_FORMAT_IEEE_FLOAT&&f.wBitsPerSample==32))&&f.nBlockAlign==f.nChannels*f.wBitsPerSample/8;}
// One sample of interleaved PCM as -1..1 (meters of streamed audio).
double SampleValue(const WAVEFORMATEX& f,const unsigned char* sample){if(f.wFormatTag==WAVE_FORMAT_IEEE_FLOAT){float v;std::memcpy(&v,sample,4);return std::isfinite(v)?std::clamp(v,-1.f,1.f):0;}if(f.wBitsPerSample==8)return (int(sample[0])-128)/128.0;if(f.wBitsPerSample==16){std::int16_t v;std::memcpy(&v,sample,2);return v/32768.0;}if(f.wBitsPerSample==24){std::int32_t v=int(sample[0])|(int(sample[1])<<8)|(int(sample[2])<<16);if(v&0x800000)v|=int(0xff000000);return v/8388608.0;}std::int32_t v;std::memcpy(&v,sample,4);return v/2147483648.0;}
// Streamed sources decode a few hundred milliseconds at a time (music, long ambience): memory stays
// constant whatever the file length and nothing is decoded on the game thread after the first buffers.
struct Stream {WAVEFORMATEX format{};std::uint64_t frames=0;virtual ~Stream()=default;virtual std::size_t Read(unsigned char* out,std::size_t frames)=0;virtual void Rewind()=0;};
struct WavStream final:Stream {
 std::ifstream in;std::uint64_t begin=0,bytes=0,position=0;
 explicit WavStream(const std::filesystem::path& file):in(file,std::ios::binary){
  Need(bool(in),"Audio WAV file is missing.");char head[12];in.read(head,12);Need(bool(in)&&!std::memcmp(head,"RIFF",4)&&!std::memcmp(head+8,"WAVE",4),"Audio supports RIFF WAV.");
  const auto size=std::uint64_t(std::filesystem::file_size(file));bool fmt=false,data=false;
  while(!data){char chunk[8];if(!in.read(chunk,8))break;unsigned length;std::memcpy(&length,chunk+4,4);const auto at=std::uint64_t(in.tellg());
   if(!std::memcmp(chunk,"fmt ",4)){Need(length>=16,"Invalid WAV format.");in.read(reinterpret_cast<char*>(&format),16);format.cbSize=0;fmt=true;}
   else if(!std::memcmp(chunk,"data",4)){begin=at;bytes=std::min<std::uint64_t>(length,size-at);data=true;break;}
   in.seekg(std::streamoff(at+length+(length&1)));}
  Need(fmt&&data&&ValidFormat(format)&&format.nAvgBytesPerSec==format.nSamplesPerSec*format.nBlockAlign,"WAV requires mono/stereo PCM or float32.");
  bytes-=bytes%format.nBlockAlign;Need(bytes>0,"WAV has no samples.");frames=bytes/format.nBlockAlign;in.seekg(std::streamoff(begin));}
 std::size_t Read(unsigned char* out,std::size_t count)override{const auto want=std::min<std::uint64_t>(std::uint64_t(count)*format.nBlockAlign,bytes-position);if(!want)return 0;in.read(reinterpret_cast<char*>(out),std::streamsize(want));auto got=std::uint64_t(in.gcount());got-=got%format.nBlockAlign;position+=got;return std::size_t(got/format.nBlockAlign);}
 void Rewind()override{in.clear();in.seekg(std::streamoff(begin));position=0;}
};
struct OggStream final:Stream {
 OggVorbisStream ogg;
 explicit OggStream(const std::filesystem::path& file){Need(std::filesystem::is_regular_file(file),"Audio file is missing.");Need(std::filesystem::file_size(file)<=256ull*1024*1024,"Compressed audio must be <=256 MiB.");std::ifstream in(file,std::ios::binary);std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),{});
  Need(bytes.size()>=4&&!std::memcmp(bytes.data(),"OggS",4),"Audio .ogg file is not Ogg.");Need(ogg.Open(std::move(bytes)),"Cannot decode OGG Vorbis audio.");Need(ogg.channels>=1&&ogg.channels<=2&&ogg.sampleRate>=8000&&ogg.sampleRate<=192000,"OGG audio must be mono or stereo, 8..192 kHz.");
  format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=WORD(ogg.channels);format.nSamplesPerSec=DWORD(ogg.sampleRate);format.wBitsPerSample=16;format.nBlockAlign=WORD(ogg.channels*2);format.nAvgBytesPerSec=format.nSamplesPerSec*format.nBlockAlign;frames=ogg.frames;}
 std::size_t Read(unsigned char* out,std::size_t count)override{return std::size_t(std::max(0,ogg.Read(reinterpret_cast<std::int16_t*>(out),int(count))));}
 void Rewind()override{ogg.Rewind();}
};
// MP3 / AAC / WMA through a Media Foundation source reader, one compressed packet at a time.
struct MediaStream final:Stream {
 Microsoft::WRL::ComPtr<IMFSourceReader> reader;std::vector<unsigned char> pending;std::size_t offset=0;bool end=false;
 explicit MediaStream(const std::filesystem::path& file){
  Need(std::filesystem::is_regular_file(file),"Audio file is missing.");Need(SUCCEEDED(MFCreateSourceReaderFromURL(file.c_str(),nullptr,&reader)),"Cannot open compressed audio.");
  reader->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS),FALSE);reader->SetStreamSelection(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),TRUE);
  Microsoft::WRL::ComPtr<IMFMediaType> pcm;MFCreateMediaType(&pcm);pcm->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);pcm->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM);pcm->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);
  Need(SUCCEEDED(reader->SetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),nullptr,pcm.Get())),"Compressed audio cannot be decoded to PCM.");
  Microsoft::WRL::ComPtr<IMFMediaType> actual;Need(SUCCEEDED(reader->GetCurrentMediaType(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),&actual)),"Decoded audio format unavailable.");
  WAVEFORMATEX* decoded=nullptr;UINT32 size=0;Need(SUCCEEDED(MFCreateWaveFormatExFromMFMediaType(actual.Get(),&decoded,&size)),"Decoded audio format unavailable.");std::memcpy(&format,decoded,sizeof(WAVEFORMATEX));CoTaskMemFree(decoded);format.wFormatTag=WAVE_FORMAT_PCM;format.cbSize=0;
  Need(format.nChannels>=1&&format.nChannels<=2&&format.wBitsPerSample==16&&ValidFormat(format),"Compressed audio must be mono or stereo.");
  PROPVARIANT duration;PropVariantInit(&duration);if(SUCCEEDED(reader->GetPresentationAttribute(DWORD(MF_SOURCE_READER_MEDIASOURCE),MF_PD_DURATION,&duration))&&duration.vt==VT_UI8)frames=duration.uhVal.QuadPart*format.nSamplesPerSec/10000000ull;PropVariantClear(&duration);}
 std::size_t Read(unsigned char* out,std::size_t count)override{
  std::size_t produced=0;const std::size_t align=format.nBlockAlign;
  while(produced<count){
   if(offset<pending.size()){const auto take=std::min((pending.size()-offset)/align,count-produced);std::memcpy(out+produced*align,pending.data()+offset,take*align);offset+=take*align;produced+=take;if(take==0)offset=pending.size();continue;}
   if(end)break;pending.clear();offset=0;DWORD flags=0;Microsoft::WRL::ComPtr<IMFSample> sample;Need(SUCCEEDED(reader->ReadSample(DWORD(MF_SOURCE_READER_FIRST_AUDIO_STREAM),0,nullptr,&flags,nullptr,&sample)),"Audio decoding failed.");
   if(flags&MF_SOURCE_READERF_ENDOFSTREAM){end=true;continue;}if(!sample)continue;
   Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;Need(SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)),"Audio decoding failed.");BYTE* data=nullptr;DWORD length=0;Need(SUCCEEDED(buffer->Lock(&data,nullptr,&length)),"Audio decoding failed.");pending.assign(data,data+length-length%align);buffer->Unlock();}
  return produced;}
 void Rewind()override{PROPVARIANT start;PropVariantInit(&start);start.vt=VT_I8;start.hVal.QuadPart=0;Need(SUCCEEDED(reader->SetCurrentPosition(GUID_NULL,start)),"Cannot loop compressed audio.");pending.clear();offset=0;end=false;}
};
std::unique_ptr<Stream> OpenStream(const std::filesystem::path& file){if(Ogg(file))return std::make_unique<OggStream>(file);if(Compressed(file))return std::make_unique<MediaStream>(file);return std::make_unique<WavStream>(file);}
// A streamed voice: four 0.25 s buffers recycled in order; XAudio2 reports each finished buffer and the
// audio worker decodes the next one. Meters keep a 10 ms RMS envelope of what was decoded.
struct StreamState final:IXAudio2VoiceCallback {
 std::unique_ptr<Stream> source;bool loop=false;IXAudio2SourceVoice* voice=nullptr;std::condition_variable* wake=nullptr;
 static constexpr unsigned Buffers=4;std::array<std::vector<unsigned char>,Buffers> buffers;unsigned next=0;std::size_t chunk=0;
 std::atomic<unsigned> queued{0};std::atomic<bool> ended{false};std::uint64_t decoded=0;
 std::mutex meterLock;std::deque<std::pair<std::uint64_t,float>> envelope;std::string error;
 StreamState(std::unique_ptr<Stream> stream,bool looping):source(std::move(stream)),loop(looping){chunk=std::max<std::size_t>(256,source->format.nSamplesPerSec/4);}
 // Decode and queue one buffer; false when the stream has ended.
 bool Fill(){
  if(ended)return false;const std::size_t align=source->format.nBlockAlign;auto& bytes=buffers[next];bytes.resize(chunk*align);std::size_t got=0;bool rewound=false;
  while(got<chunk){const auto n=source->Read(bytes.data()+got*align,chunk-got);if(n){got+=n;rewound=false;continue;}if(!loop||rewound)break;source->Rewind();rewound=true;}
  const bool last=got<chunk;if(!got){ended=true;if(voice)voice->Discontinuity();return false;}bytes.resize(got*align);
  {std::lock_guard guard(meterLock);const std::size_t window=std::max<DWORD>(1,source->format.nSamplesPerSec/100);for(std::size_t start=0;start<got;start+=window){double energy=0;const std::size_t end=std::min(got,start+window);for(std::size_t frame=start;frame<end;++frame)for(unsigned c=0;c<source->format.nChannels;++c){const double v=SampleValue(source->format,bytes.data()+frame*align+c*source->format.wBitsPerSample/8);energy+=v*v;}envelope.emplace_back(decoded+start,float(std::sqrt(energy/((end-start)*source->format.nChannels))));}
   while(envelope.size()>800)envelope.pop_front();}
  decoded+=got;XAUDIO2_BUFFER buffer{};buffer.AudioBytes=UINT32(bytes.size());buffer.pAudioData=bytes.data();buffer.Flags=last?XAUDIO2_END_OF_STREAM:0;++queued;
  if(FAILED(voice->SubmitSourceBuffer(&buffer))){--queued;ended=true;throw std::runtime_error("Audio stream submission failed.");}next=(next+1)%Buffers;if(last)ended=true;return !last;}
 float Level(std::uint64_t frame){std::lock_guard guard(meterLock);if(envelope.empty())return 0;auto it=std::upper_bound(envelope.begin(),envelope.end(),frame,[](std::uint64_t f,const auto& e){return f<e.first;});return it==envelope.begin()?envelope.front().second:std::prev(it)->second;}
 void STDMETHODCALLTYPE OnBufferEnd(void*)override{if(queued)--queued;if(wake)wake->notify_one();}
 void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32)override{}void STDMETHODCALLTYPE OnVoiceProcessingPassEnd()override{}void STDMETHODCALLTYPE OnStreamEnd()override{}
 void STDMETHODCALLTYPE OnBufferStart(void*)override{}void STDMETHODCALLTYPE OnLoopEnd(void*)override{}void STDMETHODCALLTYPE OnVoiceError(void*,HRESULT)override{ended=true;}
};
using ClipFuture=std::shared_future<std::shared_ptr<const Wave>>;
template<class T> bool Ready(const T& future){return future.valid()&&future.wait_for(std::chrono::seconds(0))==std::future_status::ready;}
}
struct GameAudio::Impl {
 struct Apartment {HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(result))CoUninitialize();}} apartment;
 struct Platform {HRESULT result=MFStartup(MF_VERSION,MFSTARTUP_LITE);~Platform(){if(SUCCEEDED(result))MFShutdown();}} platform;
 IXAudio2* engine=nullptr;IXAudio2MasteringVoice* master=nullptr;unsigned channels=0,sampleRate=48000;
 // Room reverb (XAudio2 I3DL2 reverb) on a stereo submix that sfx / voice sounds also send to; volume = wet mix.
 IXAudio2SubmixVoice* reverb=nullptr;bool occlusion=true;std::chrono::steady_clock::time_point last=std::chrono::steady_clock::now();
 // Mix buses (audio.volume(:music, 0.5)); every sound feeds one of them.
 std::map<std::string,IXAudio2SubmixVoice*> buses;
 X3DAUDIO_HANDLE positional{};bool positionalReady=false;std::array<float,3> listenerPrevious{};bool listenerKnown=false;
 // Decoded clips shared by every voice that plays them; least recently used unreferenced clips leave above the budget.
 struct Clip {ClipFuture wave;std::uint64_t use=0;};std::map<std::filesystem::path,Clip> clips;std::uint64_t useTick=0;static constexpr std::size_t ClipBudget=256ull*1024*1024;
 struct Voice {
  IXAudio2SourceVoice* voice=nullptr;ClipFuture pendingClip;std::shared_ptr<const Wave> wave;std::shared_future<std::shared_ptr<Stream>> pendingStream;std::shared_ptr<StreamState> stream;
  AudioCommand command;IXAudio2SubmixVoice* bus=nullptr;float occluded=0,gain=1,fadeTarget=1,fadeRate=0,audible=1;bool stopAfterFade=false,started=false;
  std::array<float,3> previous{};bool hasPrevious=false;
  ~Voice(){if(voice)voice->DestroyVoice();}
 };
 std::map<std::uint64_t,std::unique_ptr<Voice>> voices;std::vector<std::string> errors;
 static constexpr std::size_t HandleLimit=256,HardwareLimit=64;
 // Audio worker: decodes clips, opens streams and refills streamed voices off the game thread.
 std::mutex workerLock;std::condition_variable wake;std::deque<std::function<void()>> jobs;std::vector<std::shared_ptr<StreamState>> streams;bool quit=false;std::thread worker;
 Impl(){Need(SUCCEEDED(XAudio2Create(&engine,0)),"XAudio2 initialization failed.");auto result=engine->CreateMasteringVoice(&master);if(FAILED(result)){engine->Release();engine=nullptr;throw std::runtime_error("Cannot open audio output device. HRESULT: "+std::to_string(unsigned(result)));}XAUDIO2_VOICE_DETAILS details;master->GetVoiceDetails(&details);channels=details.InputChannels;sampleRate=details.InputSampleRate;
  IUnknown* effect=nullptr;if(SUCCEEDED(XAudio2CreateReverb(&effect,0))){XAUDIO2_EFFECT_DESCRIPTOR descriptor{effect,TRUE,2};XAUDIO2_EFFECT_CHAIN chain{1,&descriptor};if(FAILED(engine->CreateSubmixVoice(&reverb,2,sampleRate,0,0,nullptr,&chain)))reverb=nullptr;effect->Release();if(reverb)reverb->SetVolume(0);}
  for(const char* name:{"sfx","music","voice","ui"}){IXAudio2SubmixVoice* bus=nullptr;Need(SUCCEEDED(engine->CreateSubmixVoice(&bus,channels,sampleRate,0,1,nullptr,nullptr)),"Audio bus creation failed.");buses[name]=bus;}
  DWORD mask=0;if(SUCCEEDED(master->GetChannelMask(&mask))&&SUCCEEDED(X3DAudioInitialize(mask?mask:(channels==1?SPEAKER_MONO:SPEAKER_STEREO),X3DAUDIO_SPEED_OF_SOUND,positional)))positionalReady=true;
  worker=std::thread([this]{const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);while(true){std::function<void()> job;{std::unique_lock lock(workerLock);
    wake.wait_for(lock,std::chrono::milliseconds(20),[this]{if(quit||!jobs.empty())return true;for(auto& s:streams)if(s->queued<2&&!s->ended)return true;return false;});if(quit)break;
    for(auto& s:streams)try{while(s->queued<StreamState::Buffers&&!s->ended)if(!s->Fill())break;}catch(const std::exception& error){s->ended=true;std::lock_guard guard(s->meterLock);s->error=error.what();}
    if(!jobs.empty()){job=std::move(jobs.front());jobs.pop_front();}}
   if(job)job();}if(SUCCEEDED(com))CoUninitialize();});}
 ~Impl(){{std::lock_guard lock(workerLock);quit=true;}wake.notify_all();if(worker.joinable())worker.join();streams.clear();voices.clear();for(auto& [name,bus]:buses)bus->DestroyVoice();if(reverb)reverb->DestroyVoice();if(master)master->DestroyVoice();if(engine)engine->Release();}
 void Post(std::function<void()> job){{std::lock_guard lock(workerLock);jobs.push_back(std::move(job));}wake.notify_one();}
 // Small WAVs decode at once (a memory copy); everything else decodes on the worker so play() never stalls a frame.
 ClipFuture Load(const std::filesystem::path& file,bool now){auto& clip=clips[file];clip.use=++useTick;if(clip.wave.valid())return clip.wave;auto promise=std::make_shared<std::promise<std::shared_ptr<const Wave>>>();clip.wave=promise->get_future().share();
  auto decode=[promise,file]{try{promise->set_value(std::make_shared<const Wave>(ReadAudio(file)));}catch(...){promise->set_exception(std::current_exception());}};if(now)decode();else Post(decode);return clip.wave;}
 void TrimClips(){std::size_t total=0;for(auto& [file,clip]:clips)if(Ready(clip.wave))try{total+=clip.wave.get()->bytes.size();}catch(...){}
  while(total>ClipBudget){auto victim=clips.end();for(auto it=clips.begin();it!=clips.end();++it)if(Ready(it->second.wave)){bool unused=true;try{unused=it->second.wave.get().use_count()<=1;}catch(...){}if(unused&&(victim==clips.end()||it->second.use<victim->second.use))victim=it;}
   if(victim==clips.end())break;try{total-=victim->second.wave.get()->bytes.size();}catch(...){}clips.erase(victim);}
  for(auto it=clips.begin();it!=clips.end();)if(Ready(it->second.wave)){bool failed=false;try{it->second.wave.get();}catch(...){failed=true;}it=failed?clips.erase(it):std::next(it);}else ++it;}
 IXAudio2SubmixVoice* Bus(const std::string& name){auto found=buses.find(name);Need(found!=buses.end(),"Audio bus must be sfx, music, voice or ui.");return found->second;}
 bool Streamed(const AudioCommand& command,const std::filesystem::path& file){if(command.stream!=2)return command.stream==1;if(command.bus=="music")return true;std::error_code ignored;const auto size=std::filesystem::file_size(file,ignored);return Ogg(file)||Compressed(file)?size>2ull*1024*1024:size>16ull*1024*1024;}
 void Play(const std::filesystem::path& root,const AudioCommand& command){
  Need(voices.size()<HandleLimit||voices.count(command.id),"Audio handle limit is 256.");const auto file=Asset(root,command.path);auto next=std::make_unique<Voice>();next->command=command;next->bus=Bus(command.bus);
  if(command.fade>0){next->gain=0;next->fadeTarget=1;next->fadeRate=1/command.fade;}
  if(Streamed(command,file)){auto promise=std::make_shared<std::promise<std::shared_ptr<Stream>>>();next->pendingStream=promise->get_future().share();Post([promise,file]{try{promise->set_value(std::shared_ptr<Stream>(OpenStream(file)));}catch(...){promise->set_exception(std::current_exception());}});}
  else{std::error_code ignored;next->pendingClip=Load(file,!Ogg(file)&&!Compressed(file)&&std::filesystem::file_size(file,ignored)<=4ull*1024*1024);}
  Release(command.id,nullptr);voices[command.id]=std::move(next);}
 // Stop and forget a voice; streamed voices leave the worker first so nothing refills a destroyed voice.
 void Release(std::uint64_t id,std::vector<std::uint64_t>* finished){auto found=voices.find(id);if(found==voices.end())return;if(found->second->stream){std::lock_guard lock(workerLock);streams.erase(std::remove(streams.begin(),streams.end(),found->second->stream),streams.end());}
  if(finished&&finished->size()<256)finished->push_back(id);voices.erase(found);}
 void ReleaseAll(){{std::lock_guard lock(workerLock);streams.clear();}voices.clear();}
 // Create the hardware voice once its clip / stream is decoded. Above 64 hardware voices the quietest
 // non-music sound is stolen (reported finished) or, when the new one is quieter still, it is dropped.
 bool Activate(std::uint64_t id,Voice& v,std::vector<std::uint64_t>* finished){
  const WAVEFORMATEX* format=nullptr;std::shared_ptr<Stream> source;
  if(v.pendingClip.valid()){if(!Ready(v.pendingClip))return false;v.wave=v.pendingClip.get();v.pendingClip={};format=&v.wave->format;}
  else{if(!Ready(v.pendingStream))return false;source=v.pendingStream.get();v.pendingStream={};format=&source->format;}
  Need(!v.command.spatial||format->nChannels==1,"Spatial audio must be mono.");
  unsigned active=0;Voice* quietest=nullptr;std::uint64_t quietestId=0;for(auto& [other,candidate]:voices)if(candidate->started){++active;if(candidate->command.bus!="music"&&(!quietest||candidate->audible<quietest->audible)){quietest=candidate.get();quietestId=other;}}
  if(active>=HardwareLimit){if(quietest&&quietest->audible<v.command.volume&&v.command.bus!="music")Release(quietestId,finished);else if(v.command.bus!="music"||!quietest){Release(id,finished);return true;}else Release(quietestId,finished);}
  const bool wet=reverb&&(v.command.bus=="sfx"||v.command.bus=="voice");XAUDIO2_SEND_DESCRIPTOR sends[2]={{0,v.bus},{0,reverb}};XAUDIO2_VOICE_SENDS list{wet?2u:1u,sends};
  if(source){
   // The decoder arrives as a shared_ptr (shared_future); the stream state owns it through this adapter.
   struct Holder final:Stream{std::shared_ptr<Stream> inner;explicit Holder(std::shared_ptr<Stream> s):inner(std::move(s)){format=inner->format;frames=inner->frames;}std::size_t Read(unsigned char* out,std::size_t n)override{return inner->Read(out,n);}void Rewind()override{inner->Rewind();}};
   v.stream=std::make_shared<StreamState>(std::make_unique<Holder>(source),v.command.loop);v.stream->wake=&wake;}
  Need(SUCCEEDED(engine->CreateSourceVoice(&v.voice,format,XAUDIO2_VOICE_USEFILTER,4.0f,v.stream.get(),&list)),"Audio voice creation failed.");
  if(v.stream){v.stream->voice=v.voice;v.stream->Fill();v.stream->Fill();std::lock_guard lock(workerLock);streams.push_back(v.stream);}
  else{XAUDIO2_BUFFER buffer{};buffer.AudioBytes=unsigned(v.wave->bytes.size());buffer.pAudioData=v.wave->bytes.data();buffer.Flags=XAUDIO2_END_OF_STREAM;buffer.LoopCount=v.command.loop?XAUDIO2_LOOP_INFINITE:0;Need(SUCCEEDED(v.voice->SubmitSourceBuffer(&buffer)),"Audio buffer submission failed.");}
  v.started=true;return false;}
 void Reverb(const std::string& preset,float mix){
  if(!reverb)return;if(preset=="off"||mix<=0){Need(SUCCEEDED(reverb->SetVolume(0)),"Cannot set reverb.");return;}
  XAUDIO2FX_REVERB_I3DL2_PARAMETERS room=XAUDIO2FX_I3DL2_PRESET_ROOM;
  if(preset=="hall")room=XAUDIO2FX_I3DL2_PRESET_CONCERTHALL;else if(preset=="cave")room=XAUDIO2FX_I3DL2_PRESET_CAVE;else if(preset=="forest")room=XAUDIO2FX_I3DL2_PRESET_FOREST;else if(preset=="underwater")room=XAUDIO2FX_I3DL2_PRESET_UNDERWATER;
  room.WetDryMix=100;XAUDIO2FX_REVERB_PARAMETERS native{};ReverbConvertI3DL2ToNative(&room,&native);
  Need(SUCCEEDED(reverb->SetEffectParameters(0,&native,sizeof(native)))&&SUCCEEDED(reverb->SetVolume(mix)),"Cannot set reverb.");}
};
GameAudio::GameAudio()=default;GameAudio::~GameAudio()=default;
unsigned GameAudio::Voices()const{return m_Impl?unsigned(m_Impl->voices.size()):0;}
unsigned GameAudio::ActiveVoices()const{unsigned n=0;if(m_Impl)for(auto& [id,v]:m_Impl->voices)n+=v->started;return n;}
unsigned GameAudio::StreamingVoices()const{unsigned n=0;if(m_Impl)for(auto& [id,v]:m_Impl->voices)n+=bool(v->stream)||v->pendingStream.valid();return n;}
unsigned GameAudio::CachedClips()const{return m_Impl?unsigned(m_Impl->clips.size()):0;}
std::size_t GameAudio::CachedBytes()const{std::size_t total=0;if(m_Impl)for(auto& [file,clip]:m_Impl->clips)if(Ready(clip.wave))try{total+=clip.wave.get()->bytes.size();}catch(...){}return total;}
float GameAudio::Occlusion(std::uint64_t id)const{if(!m_Impl)return -1;auto found=m_Impl->voices.find(id);return found==m_Impl->voices.end()?-1.f:found->second->occluded;}
void GameAudio::Update(const std::filesystem::path& root,std::vector<AudioCommand>& commands,const std::array<float,3>& listener,const std::array<float,3>& right,bool paused,std::vector<std::uint64_t>* finished,std::map<std::uint64_t,AudioMeter>* meters,const std::function<bool(const std::array<float,3>&,const std::array<float,3>&)>& blocked){
 if(meters)meters->clear();if(!m_Impl&&commands.empty())return;if(!m_Impl)m_Impl=std::make_unique<Impl>();auto& audio=*m_Impl;
 const auto now=std::chrono::steady_clock::now();const float dt=std::clamp(std::chrono::duration<float>(now-audio.last).count(),0.f,.25f);audio.last=now;
 for(auto& command:commands){if(command.kind=="play")audio.Play(root,command);else if(command.kind=="stop")audio.Release(command.id,nullptr);else if(command.kind=="stop_all")audio.ReleaseAll();else if(command.kind=="reverb")audio.Reverb(command.path,command.volume);else if(command.kind=="occlusion")audio.occlusion=command.volume>.5f;
  else if(command.kind=="update"){auto found=audio.voices.find(command.id);if(found!=audio.voices.end()){auto& current=found->second->command;current.volume=command.volume;current.pitch=command.pitch;current.position=command.position;}}
  else if(command.kind=="fade"){auto found=audio.voices.find(command.id);if(found!=audio.voices.end()){auto& v=*found->second;v.fadeTarget=std::clamp(command.volume,0.f,4.f);v.stopAfterFade=command.loop;if(command.pitch<=0){v.gain=v.fadeTarget;v.fadeRate=0;if(v.stopAfterFade&&v.gain<=0)audio.Release(command.id,finished);}else v.fadeRate=std::max(std::abs(v.fadeTarget-v.gain),1e-3f)/command.pitch;}}
  else if(command.kind=="bus")Need(SUCCEEDED(audio.Bus(command.path)->SetVolume(std::clamp(command.volume,0.f,4.f))),"Cannot set bus volume.");
  else if(command.kind=="preload"){const auto file=Asset(root,command.path);std::error_code ignored;audio.Load(file,false);}}
 commands.clear();
 // Horizontal listener forward from its right vector (Application passes right = (f.z, 0, -f.x)).
 const std::array<float,3> forward{-right[2],0,right[0]};
 std::array<float,3> listenerVelocity{};if(audio.listenerKnown&&dt>0)for(int i=0;i<3;++i)listenerVelocity[i]=(listener[i]-audio.listenerPrevious[i])/dt;if(std::sqrt(listenerVelocity[0]*listenerVelocity[0]+listenerVelocity[1]*listenerVelocity[1]+listenerVelocity[2]*listenerVelocity[2])>60)listenerVelocity={};audio.listenerPrevious=listener;audio.listenerKnown=true;
 std::vector<std::uint64_t> pendingIds;for(auto& [id,v]:audio.voices)if(!v->started)pendingIds.push_back(id);
 for(auto id:pendingIds){auto found=audio.voices.find(id);if(found==audio.voices.end())continue;try{audio.Activate(id,*found->second,finished);}catch(const std::exception& error){audio.errors.push_back(error.what());audio.Release(id,finished);}}
 std::vector<float> matrix(audio.channels,0);
 for(auto it=audio.voices.begin();it!=audio.voices.end();){auto& v=*it->second;if(!v.started){if(meters)(*meters)[it->first]={0,0};++it;continue;}
  XAUDIO2_VOICE_STATE state{};v.voice->GetState(&state,XAUDIO2_VOICE_NOSAMPLESPLAYED);const bool streamDone=v.stream&&v.stream->ended&&!state.BuffersQueued;
  if((!v.stream&&!state.BuffersQueued)||streamDone){if(v.stream){std::lock_guard guard(v.stream->meterLock);if(!v.stream->error.empty())audio.errors.push_back(v.stream->error);}const auto id=it->first;++it;audio.Release(id,finished);continue;}
  if(v.fadeRate>0){const float step=v.fadeRate*dt;v.gain=v.gain<v.fadeTarget?std::min(v.fadeTarget,v.gain+step):std::max(v.fadeTarget,v.gain-step);if(v.gain==v.fadeTarget){v.fadeRate=0;if(v.stopAfterFade){const auto id=it->first;++it;audio.Release(id,finished);continue;}}}
  if(meters){v.voice->GetState(&state);std::uint64_t frame=state.SamplesPlayed;const auto rate=v.stream?v.stream->source->format.nSamplesPerSec:v.wave->format.nSamplesPerSec;float amplitude=0;
   if(v.stream){amplitude=v.stream->Level(frame);const auto total=v.stream->source->frames;if(v.command.loop&&total)frame%=total;}
   else{const auto total=v.wave->bytes.size()/v.wave->format.nBlockAlign;if(v.command.loop)frame%=total;auto window=std::max<DWORD>(1,rate/100);amplitude=v.wave->envelope[std::min<std::size_t>(frame/window,v.wave->envelope.size()-1)];}
   (*meters)[it->first]={paused?0.f:amplitude,double(frame)/rate};}
  float volume=v.command.volume*v.gain,cutoff=1,doppler=1;
  if(v.command.spatial){std::array<float,3> offset;float square=0,dot=0,front=0;for(int i=0;i<3;++i){offset[i]=v.command.position[i]-listener[i];square+=offset[i]*offset[i];dot+=offset[i]*right[i];front+=offset[i]*forward[i];}const float distance=std::sqrt(square);volume/=1+square*.04f;
   std::array<float,3> velocity{};if(v.hasPrevious&&dt>0)for(int i=0;i<3;++i)velocity[i]=(v.command.position[i]-v.previous[i])/dt;if(std::sqrt(velocity[0]*velocity[0]+velocity[1]*velocity[1]+velocity[2]*velocity[2])>60)velocity={};v.previous=v.command.position;v.hasPrevious=true;
   if(audio.positionalReady){
    // X3DAudio: speaker-layout panning (stereo..7.1) with a 1 m inner radius and Doppler; distance
    // attenuation stays the engine curve above (flat X3DAudio volume curve).
    static X3DAUDIO_DISTANCE_CURVE_POINT flatPoints[2]={{0.f,1.f},{1.f,1.f}};static X3DAUDIO_DISTANCE_CURVE flat{flatPoints,2};
    X3DAUDIO_LISTENER ear{};ear.OrientFront={forward[0],0,forward[2]};ear.OrientTop={0,1,0};ear.Position={listener[0],listener[1],listener[2]};ear.Velocity={listenerVelocity[0],listenerVelocity[1],listenerVelocity[2]};
    X3DAUDIO_EMITTER emitter{};emitter.ChannelCount=1;emitter.CurveDistanceScaler=1;emitter.DopplerScaler=1;emitter.InnerRadius=1;emitter.InnerRadiusAngle=X3DAUDIO_PI/4;emitter.pVolumeCurve=&flat;
    emitter.Position={v.command.position[0],v.command.position[1],v.command.position[2]};emitter.Velocity={velocity[0],velocity[1],velocity[2]};
    X3DAUDIO_DSP_SETTINGS dsp{};dsp.SrcChannelCount=1;dsp.DstChannelCount=audio.channels;dsp.pMatrixCoefficients=matrix.data();
    X3DAudioCalculate(audio.positional,&ear,&emitter,X3DAUDIO_CALCULATE_MATRIX|X3DAUDIO_CALCULATE_DOPPLER,&dsp);doppler=std::isfinite(dsp.DopplerFactor)?std::clamp(dsp.DopplerFactor,.5f,2.f):1;}
   else{float pan=distance>.001f?std::clamp(dot/distance,-1.f,1.f):0;std::fill(matrix.begin(),matrix.end(),0.f);if(audio.channels==1)matrix[0]=1;else {matrix[0]=std::sqrt((1-pan)*.5f);matrix[1]=std::sqrt((1+pan)*.5f);}}
   Need(SUCCEEDED(v.voice->SetOutputMatrix(v.bus,1,audio.channels,matrix.data())),"Cannot update spatial audio.");
   // Occlusion: sweep from the listener to 0.6 m short of the source (its own collider), smoothed over ~0.15 s.
   float target=0;if(audio.occlusion&&blocked&&distance>.8f){std::array<float,3> stop;for(int i=0;i<3;++i)stop[i]=v.command.position[i]-offset[i]/distance*.6f;target=blocked(listener,stop)?1.f:0.f;}
   v.occluded+=(target-v.occluded)*std::min(1.f,dt*7);volume*=1-.55f*v.occluded;
   // Simple head shadow: sources behind the listener lose some treble.
   const float behind=distance>.001f?std::clamp(-front/distance,0.f,1.f):0;cutoff=(1-.85f*v.occluded)*(1-.15f*behind);}
  v.audible=volume;const auto rate=v.stream?v.stream->source->format.nSamplesPerSec:v.wave->format.nSamplesPerSec;
  XAUDIO2_FILTER_PARAMETERS filter{LowPassFilter,[&]{/* cutoff 1 = open (fs/6, coefficient 1); lower values fall exponentially towards 300 Hz */const float top=float(rate)/6,hz=300*std::pow(top/300,std::clamp(cutoff,0.f,1.f));return std::min(1.f,2*std::sin(3.14159265f*hz/float(rate)));}(),1.f};
  Need(SUCCEEDED(v.voice->SetFilterParameters(&filter))&&SUCCEEDED(v.voice->SetVolume(volume))&&SUCCEEDED(v.voice->SetFrequencyRatio(std::clamp(v.command.pitch*doppler,1.f/1024,4.f))),"Cannot update audio voice.");Need(SUCCEEDED(paused?v.voice->Stop():v.voice->Start()),"Cannot pause/resume audio.");++it;}
 audio.TrimClips();
 if(!audio.errors.empty()){const auto message=audio.errors.front();audio.errors.clear();throw std::runtime_error(message);}
}
AudioClipInfo ProbeAudioFile(const std::filesystem::path& file){
 struct Apartment{HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Apartment(){if(SUCCEEDED(result))CoUninitialize();}} apartment;
 auto wave=ReadAudio(file);AudioClipInfo info{wave.format.nChannels,wave.format.nSamplesPerSec,wave.bytes.size()/wave.format.nBlockAlign,0};for(float v:wave.envelope)info.peak=std::max(info.peak,v);return info;}
std::filesystem::path EnsureGameIdentity(const std::filesystem::path& root){auto file=root/L"Game.id";if(!std::filesystem::exists(file)){GUID id{};Need(SUCCEEDED(CoCreateGuid(&id)),"Cannot create game identity.");wchar_t value[40]{};StringFromGUID2(id,value,40);std::string text;for(wchar_t c:std::wstring(value))text+=char(c);text+='\n';HANDLE handle=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(handle!=INVALID_HANDLE_VALUE){DWORD written=0;bool ok=WriteFile(handle,text.data(),DWORD(text.size()),&written,nullptr)&&written==text.size();FlushFileBuffers(handle);CloseHandle(handle);Need(ok,"Cannot save game identity.");}else Need(GetLastError()==ERROR_FILE_EXISTS,"Cannot write Game.id; give the project a writable folder.");}std::ifstream in(file);std::string id;std::getline(in,id);Need(id.size()==38&&id.front()=='{'&&id.back()=='}'&&id.find_first_not_of("{}-0123456789ABCDEFabcdef")==std::string::npos,"Invalid Game.id.");return file;}
}
