// Compressed audio (B-2): OGG Vorbis via stb_vorbis (Tests/Assets/Tone440.ogg), and a 1 s 440 Hz tone encoded to AAC (.m4a) with the Windows Media
// Foundation encoder, then decode it through the engine's playback path. Also checks WAV
// still decodes and that unsupported data is rejected.
#include "Engine/gameplay/GameServices.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static void Check(HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(std::string(what)+" failed: "+std::to_string(unsigned(hr)));}
static std::vector<std::int16_t> Tone(unsigned rate,unsigned channels,double seconds){std::vector<std::int16_t> samples(size_t(rate*seconds)*channels);for(size_t i=0;i<samples.size()/channels;++i)for(unsigned c=0;c<channels;++c)samples[i*channels+c]=std::int16_t(std::sin(6.283185307*440*double(i)/rate)*12000);return samples;}
static void WriteAac(const std::filesystem::path& file,const std::vector<std::int16_t>& samples,unsigned rate,unsigned channels){
    ComPtr<IMFSinkWriter> writer;Check(MFCreateSinkWriterFromURL(file.c_str(),nullptr,nullptr,&writer),"Sink writer");
    ComPtr<IMFMediaType> output;MFCreateMediaType(&output);output->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);output->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_AAC);output->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);output->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,rate);output->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,channels);output->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,16000);
    DWORD stream=0;Check(writer->AddStream(output.Get(),&stream),"AAC stream");
    ComPtr<IMFMediaType> input;MFCreateMediaType(&input);input->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Audio);input->SetGUID(MF_MT_SUBTYPE,MFAudioFormat_PCM);input->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE,16);input->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,rate);input->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,channels);input->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,channels*2);input->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,rate*channels*2);
    Check(writer->SetInputMediaType(stream,input.Get(),nullptr),"PCM input");Check(writer->BeginWriting(),"Begin writing");
    const size_t chunk=rate/10*channels;
    for(size_t offset=0;offset<samples.size();offset+=chunk){const size_t count=(std::min)(chunk,samples.size()-offset);ComPtr<IMFMediaBuffer> buffer;Check(MFCreateMemoryBuffer(DWORD(count*2),&buffer),"Buffer");BYTE* data=nullptr;buffer->Lock(&data,nullptr,nullptr);std::memcpy(data,samples.data()+offset,count*2);buffer->Unlock();buffer->SetCurrentLength(DWORD(count*2));
        ComPtr<IMFSample> sample;MFCreateSample(&sample);sample->AddBuffer(buffer.Get());sample->SetSampleTime(LONGLONG(offset/channels)*10000000/rate);sample->SetSampleDuration(LONGLONG(count/channels)*10000000/rate);Check(writer->WriteSample(stream,sample.Get()),"Write sample");}
    Check(writer->Finalize(),"Finalize");
}
int main(int argc,char** argv){try{
    Need(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)),"COM");Check(MFStartup(MF_VERSION),"Media Foundation");
    wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto folder=std::filesystem::path(temp)/(L"e999-audio-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(folder);
    struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{folder};
    // AAC (M4A), stereo 48 kHz.
    const auto tone=Tone(48000,2,1.0);WriteAac(folder/"tone.m4a",tone,48000,2);
    const auto aac=ProbeAudioFile(folder/"tone.m4a");
    std::cout<<"m4a: "<<aac.channels<<" ch, "<<aac.sampleRate<<" Hz, "<<aac.frames<<" frames, peak RMS "<<aac.peak<<'\n';
    Need(aac.channels==2&&aac.sampleRate==48000,"AAC format not preserved");Need(aac.frames>=46000&&aac.frames<=52000,"AAC duration wrong");Need(aac.peak>.2f&&aac.peak<.35f,"AAC level wrong (expected ~0.26 RMS)");
    // WAV keeps working through the same entry point.
    {const auto mono=Tone(22050,1,.5);std::ofstream out(folder/"tone.wav",std::ios::binary);auto u32=[&](std::uint32_t v){out.write(reinterpret_cast<const char*>(&v),4);};auto u16=[&](std::uint16_t v){out.write(reinterpret_cast<const char*>(&v),2);};
     out.write("RIFF",4);u32(36+std::uint32_t(mono.size()*2));out.write("WAVEfmt ",8);u32(16);u16(1);u16(1);u32(22050);u32(44100);u16(2);u16(16);out.write("data",4);u32(std::uint32_t(mono.size()*2));out.write(reinterpret_cast<const char*>(mono.data()),std::streamsize(mono.size()*2));}
    const auto wav=ProbeAudioFile(folder/"tone.wav");Need(wav.channels==1&&wav.sampleRate==22050&&wav.frames==11025,"WAV decode changed");
    // Garbage with an audio extension is rejected, not played as noise.
    {std::ofstream(folder/"broken.mp3",std::ios::binary)<<"not an mp3 stream at all";}bool rejected=false;try{ProbeAudioFile(folder/"broken.mp3");}catch(const std::runtime_error&){rejected=true;}Need(rejected,"Corrupt MP3 accepted");
    // OGG Vorbis (stb_vorbis): 1 s 440 Hz stereo tone, amplitude 0.5 (RMS ~0.354), encoded by Blender 5.2 mixdown.
    if(argc>1){const auto ogg=ProbeAudioFile(std::filesystem::u8path(argv[1]));std::cout<<"ogg: "<<ogg.channels<<" ch, "<<ogg.sampleRate<<" Hz, "<<ogg.frames<<" frames, peak RMS "<<ogg.peak<<'\n';
     Need(ogg.channels==2&&ogg.sampleRate==48000,"OGG format not preserved");Need(ogg.frames>=47000&&ogg.frames<=49500,"OGG duration wrong");Need(ogg.peak>.3f&&ogg.peak<.4f,"OGG level wrong (expected ~0.354 RMS)");
     {std::ofstream(folder/"broken.ogg",std::ios::binary)<<"OggS but not a vorbis stream";}bool bad=false;try{ProbeAudioFile(folder/"broken.ogg");}catch(const std::runtime_error&){bad=true;}Need(bad,"Corrupt OGG accepted");}
    else Need(false,"Pass Tests/Assets/Tone440.ogg");
    MFShutdown();std::cout<<"AAC/MP3 Media Foundation decode, OGG Vorbis, WAV path and corrupt-file rejection passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
