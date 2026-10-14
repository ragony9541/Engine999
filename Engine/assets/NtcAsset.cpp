#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "NtcAsset.h"
#include <windows.h>
#include <libntc/ntc.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>
namespace e999 {
namespace {
constexpr std::size_t MaxFileBytes=256ull*1024*1024,MaxLatentBytes=256ull*1024*1024;
void Need(bool valid,const char* message){if(!valid)throw std::runtime_error(message);}
struct Library {
    HMODULE handle=nullptr;
    explicit Library(const std::filesystem::path& file){
        handle=LoadLibraryExW(std::filesystem::absolute(file).c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        Need(handle!=nullptr,"Cannot load the pinned NTC runtime library.");
    }
    ~Library(){if(handle)FreeLibrary(handle);}
    Library(const Library&)=delete;Library& operator=(const Library&)=delete;
    template<class T>T Get(const char* name){auto address=GetProcAddress(handle,name);Need(address!=nullptr,"NTC runtime export is missing.");return reinterpret_cast<T>(address);}
};
struct MetadataLifetime {
    decltype(&ntc::DestroyContext) destroy=nullptr;
    ntc::IContext* context=nullptr;
    ntc::IStream* stream=nullptr;
    ntc::ITextureSetMetadata* metadata=nullptr;
    ~MetadataLifetime(){if(context){if(metadata)context->DestroyTextureSetMetadata(metadata);if(stream)context->CloseMemory(stream);destroy(context);}}
};
}
NtcAsset NtcAsset::Load(const std::filesystem::path& file,const std::filesystem::path& library){
    // Windows filesystem paths stay wide. SDK file-name conversion is avoided.
    std::ifstream input(file,std::ios::binary|std::ios::ate);
    Need(bool(input),"Cannot open NTC asset.");auto end=input.tellg();
    Need(end>0&&std::uint64_t(end)<=MaxFileBytes,"NTC asset file exceeds the supported size or is empty.");
    std::vector<std::uint8_t> fileBytes(static_cast<std::size_t>(end));input.seekg(0);
    input.read(reinterpret_cast<char*>(fileBytes.data()),static_cast<std::streamsize>(fileBytes.size()));Need(bool(input),"Cannot read NTC asset.");
    Library module(library);MetadataLifetime lifetime;
    auto create=module.Get<decltype(&ntc::CreateContext)>("CreateContext");
    lifetime.destroy=module.Get<decltype(&ntc::DestroyContext)>("DestroyContext");
    auto error=module.Get<decltype(&ntc::GetLastErrorMessage)>("GetLastErrorMessage");
    auto check=[&](ntc::Status status){if(status!=ntc::Status::Ok)throw std::runtime_error("NTC asset status "+std::to_string(unsigned(status))+": "+error());};
    ntc::ContextParameters parameters;parameters.cudaDevice=ntc::DisableCudaDevice;parameters.enableCooperativeVector=false;
    auto created=create(&lifetime.context,parameters);
    // This SDK returns a usable metadata context with CudaUnavailable when CUDA
    // was explicitly disabled. No CUDA training or preview D3D12 API is needed.
    if(created!=ntc::Status::Ok&&created!=ntc::Status::CudaUnavailable)check(created);
    Need(lifetime.context!=nullptr,"NTC metadata context is unavailable.");
    check(lifetime.context->OpenReadOnlyMemory(fileBytes.data(),fileBytes.size(),&lifetime.stream));
    check(lifetime.context->CreateTextureSetMetadataFromStream(lifetime.stream,&lifetime.metadata));
    const auto& desc=lifetime.metadata->GetDesc();
    Need(desc.width>0&&desc.width<=16384&&desc.height>0&&desc.height<=16384&&desc.channels>=1&&desc.channels<=16&&desc.mips>0&&desc.mips<=15,"Unsupported NTC texture dimensions or channels.");
    NtcAsset asset;asset.width=desc.width;asset.height=desc.height;asset.channels=desc.channels;asset.mips=desc.mips;
    ntc::InferenceData inference{};static_assert(sizeof(inference.constants)==336,"Update the pinned NTC constants ABI.");
    check(lifetime.context->MakeInferenceData(lifetime.metadata,ntc::InferenceWeightType::GenericInt8,0,&inference));
    std::memcpy(asset.constants.data(),&inference.constants,asset.constants.size());
    const void* weights=nullptr;std::size_t weightBytes=0,convertedBytes=0;
    check(lifetime.metadata->GetInferenceWeights(ntc::InferenceWeightType::GenericInt8,&weights,&weightBytes,&convertedBytes));
    Need(weights&&weightBytes>0&&weightBytes<=1024*1024,"Unsupported NTC neural weights.");
    asset.weights.resize(weightBytes);std::memcpy(asset.weights.data(),weights,weightBytes);
    int textureCount=lifetime.metadata->GetTextureCount();Need(textureCount>0&&textureCount<=16,"Unsupported NTC texture count.");
    for(int index=0;index<textureCount;++index){auto* texture=lifetime.metadata->GetTexture(index);Need(texture!=nullptr,"Missing NTC channel metadata.");
        int first=texture->GetFirstChannel(),count=texture->GetNumChannels();Need(first>=0&&count>0&&first<=desc.channels-count,"Invalid NTC channel mapping.");
        NtcChannelGroup group;group.name=texture->GetName()?texture->GetName():"";group.firstChannel=first;group.channels=count;group.rgbColorSpace=unsigned(texture->GetRgbColorSpace());group.alphaColorSpace=unsigned(texture->GetAlphaColorSpace());asset.textures.push_back(std::move(group));
    }
    auto latent=lifetime.metadata->GetLatentTextureDesc();
    Need(latent.width>0&&latent.width<=16384&&latent.height>0&&latent.height<=16384&&latent.arraySize>0&&latent.arraySize<=32&&latent.mipLevels>0&&latent.mipLevels<=15,"Unsupported NTC latent texture.");
    asset.latentWidth=latent.width;asset.latentHeight=latent.height;asset.latentLayers=latent.arraySize;asset.latentMips=latent.mipLevels;
    std::size_t totalBytes=0;
    for(int layer=0;layer<latent.arraySize;++layer)for(int mip=0;mip<latent.mipLevels;++mip){
        ntc::LatentTextureFootprint footprint;check(lifetime.metadata->GetLatentTextureFootprint(mip,layer,footprint));
        const auto& buffer=footprint.buffer;
        Need(footprint.width==std::max(1,latent.width>>mip)&&footprint.height==std::max(1,latent.height>>mip),"Invalid NTC latent mip dimensions.");
        Need(footprint.rowPitch>=std::size_t(footprint.width)*2&&footprint.rowPitch<=MaxLatentBytes/std::size_t(footprint.height),"Invalid NTC latent row pitch.");
        Need(buffer.uncompressedSize>=footprint.rowPitch*std::size_t(footprint.height)&&buffer.uncompressedSize<=MaxLatentBytes-totalBytes,"NTC latent allocation exceeds the supported budget.");
        auto offset=buffer.rangeInStream.offset,size=buffer.rangeInStream.size;
        Need(offset<=fileBytes.size()&&size>0&&size<=fileBytes.size()-offset,"Invalid NTC latent stream range.");
        NtcLatentMip image;image.width=footprint.width;image.height=footprint.height;image.rowPitch=footprint.rowPitch;image.layer=layer;image.mip=mip;image.bytes.resize(buffer.uncompressedSize);
        check(lifetime.context->DecompressBuffer(buffer.compressionType,fileBytes.data()+offset,size,image.bytes.data(),image.bytes.size()));
        totalBytes+=image.bytes.size();asset.latents.push_back(std::move(image));
    }
    return asset;
}
}
