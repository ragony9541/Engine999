#include "Engine/assets/NtcAsset.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <windows.h>
static void Need(bool valid,const char* message){if(!valid)throw std::runtime_error(message);}
int wmain(int argc,wchar_t** argv){try{
    Need(argc==3,"Usage: NtcAssetTests fixture.ntc libntc.dll");
    const std::filesystem::path fixture=argv[1],library=argv[2];
    auto original=e999::NtcAsset::Load(fixture,library);
    std::cout<<"NTC owned asset: "<<original.width<<'x'<<original.height<<", weights="<<original.weights.size()<<", latent layers="<<original.latentLayers<<", latent mips="<<original.latentMips<<'\n';
    bool srgb=fixture.filename()==L"NtcAlbedo.ntc";
    Need(original.width==64&&original.height==64&&original.weights.size()==9472&&original.latentLayers==(srgb?4u:3u)&&original.latentMips==(srgb?6u:4u),"NTC trained fixture metadata differs.");
    Need(original.textures.size()==1&&original.textures[0].rgbColorSpace==(srgb?1u:0u)&&original.textures[0].channels==(srgb?3u:4u),"NTC fixture channel or color space metadata differs.");
    auto folder=std::filesystem::temp_directory_path()/(L"Engine999-NTC-"+std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);auto unicode=folder/L"신경 텍스처.ntc";
    std::filesystem::copy_file(fixture,unicode,std::filesystem::copy_options::overwrite_existing);
    auto loaded=e999::NtcAsset::Load(unicode,library);
    Need(loaded.constants==original.constants&&loaded.weights==original.weights&&loaded.latents.size()==original.latents.size(),"Unicode NTC asset differs.");
    for(std::size_t index=0;index<loaded.latents.size();++index)Need(loaded.latents[index].bytes==original.latents[index].bytes,"Unicode NTC latent differs.");
    auto bad=folder/L"손상.ntc";{std::ofstream output(bad,std::ios::binary);output<<"invalid NTC";}
    bool rejected=false;try{e999::NtcAsset::Load(bad,library);}catch(const std::exception&){rejected=true;}Need(rejected,"Corrupt NTC asset accepted.");
    std::filesystem::remove(bad);std::filesystem::remove(unicode);std::filesystem::remove(folder);
    std::cout<<"NTC GenericInt8 owned metadata/weights/latents, Unicode and corrupt input tests passed; GPU material integration remains pending.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
