#pragma once
#include "D3D12Device.h"
#include <d3dcompiler.h>
#include <filesystem>
#include <unordered_map>
#include <mutex>
#include <string>
#include <stdexcept>
namespace e999 {
inline Microsoft::WRL::ComPtr<ID3DBlob> LoadRasterShader(const std::filesystem::path& source,const char* entry,const char* target) {
 // Unbounded tables: bindless material maps in Cube.hlsl (indirect camera passes).
 UINT flags=D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3|D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES;
#ifdef _DEBUG
 flags|=D3DCOMPILE_DEBUG;
#endif
 const auto compiled=source.parent_path()/(source.stem().wstring()+L"_"+std::filesystem::path(entry).wstring()+L"_"+std::filesystem::path(target).wstring()+L".cso");
 std::error_code error;
 // Distributions ship only the precompiled .cso; the .hlsl source exists in development builds.
 const bool hasSource=std::filesystem::is_regular_file(source,error);
 const auto stamp=hasSource?std::filesystem::last_write_time(source,error).time_since_epoch().count():0;
 const std::string key=source.u8string()+entry+target+std::to_string(flags)+std::to_string(stamp);
 static std::mutex mutex; static std::unordered_map<std::string,Microsoft::WRL::ComPtr<ID3DBlob>> cache;
 std::lock_guard<std::mutex> guard(mutex);
 if(auto found=cache.find(key);found!=cache.end()) return found->second;
 Microsoft::WRL::ComPtr<ID3DBlob> shader,errors;
 if(!hasSource) { if(FAILED(D3DReadFileToBlob(compiled.c_str(),&shader))) throw std::runtime_error("Precompiled shader is missing: "+compiled.u8string()); cache.emplace(key,shader); return shader; }
 if(std::filesystem::exists(compiled,error) && std::filesystem::last_write_time(compiled,error)>=std::filesystem::last_write_time(source,error) && SUCCEEDED(D3DReadFileToBlob(compiled.c_str(),&shader))) { cache.emplace(key,shader); return shader; }
 const HRESULT result=D3DCompileFromFile(source.c_str(),nullptr,D3D_COMPILE_STANDARD_FILE_INCLUDE,entry,target,flags,0,&shader,&errors);
 if(FAILED(result)) { std::string message="Shader compilation failed: "+source.u8string(); if(errors) message+='\n'+std::string(static_cast<const char*>(errors->GetBufferPointer()),errors->GetBufferSize()); throw std::runtime_error(message); }
 cache.emplace(key,shader); return shader;
}
}
