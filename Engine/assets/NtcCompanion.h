#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "NtcAsset.h"
#include "Engine/renderer/resources/ImageData.h"
#include <Windows.h>
#include <stdexcept>
namespace e999 {
inline std::filesystem::path NtcCompanion(const std::filesystem::path& image){auto file=image;file+=L".ntc";return file;}
inline std::filesystem::path NtcRuntimeLibrary(){wchar_t file[32768]{};if(!GetModuleFileNameW(nullptr,file,32768))throw std::runtime_error("NTC runtime path unavailable.");return std::filesystem::path(file).parent_path()/L"libntc.dll";}
inline void ValidateNtcCompanion(const std::filesystem::path& image,int expectedColorSpace=-1){
    auto file=NtcCompanion(image);if(!std::filesystem::exists(file))return;
    if(!std::filesystem::is_regular_file(file))throw std::runtime_error("NTC companion is not a file.");
    auto asset=NtcAsset::Load(file,NtcRuntimeLibrary());auto original=ImageData::Load(image);
    if(asset.width!=original.width||asset.height!=original.height||asset.textures.size()!=1)throw std::runtime_error("NTC companion requires original-image dimensions and one texture group.");
    if(expectedColorSpace>=0&&asset.textures[0].rgbColorSpace!=unsigned(expectedColorSpace))throw std::runtime_error("NTC companion material color space mismatch.");
}
}
