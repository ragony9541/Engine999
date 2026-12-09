#pragma once
// Raster shader loader for every backend: Shaders/raster/*.hlsl, or the precompiled <name>_<entry>_<target>.cso
// beside it (distributions ship only the .cso). A *_5_0 target is the D3D11 backend's build of the same source:
// it defines E999_D3D11 (SM 5.0 register layout without register spaces) and has no unbounded tables.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <mutex>
#include <string>
#include <stdexcept>
namespace e999 {
inline Microsoft::WRL::ComPtr<ID3DBlob> LoadRasterShader(const std::filesystem::path& source,const char* entry,const char* target) {
 const std::size_t targetLength=std::strlen(target);
 const bool d3d11=targetLength>=4&&std::strcmp(target+targetLength-4,"_5_0")==0;
 // Unbounded tables: bindless material maps in Cube.hlsl (indirect camera passes, D3D12).
 UINT flags=D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3|(d3d11?0u:UINT(D3DCOMPILE_ENABLE_UNBOUNDED_DESCRIPTOR_TABLES));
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
 // *_6_5: the hybrid tier's DXIL build (E999_HYBRID, DXC at build time); D3DCompile cannot make SM 6, so only the .cso loads.
 if(targetLength>=4&&std::strcmp(target+targetLength-4,"_6_5")==0) {
  if(FAILED(D3DReadFileToBlob(compiled.c_str(),&shader))) throw std::runtime_error("Precompiled shader is missing: "+compiled.u8string());
  cache.emplace(key,shader); return shader; }
 if(!hasSource) { if(FAILED(D3DReadFileToBlob(compiled.c_str(),&shader))) throw std::runtime_error("Precompiled shader is missing: "+compiled.u8string()); cache.emplace(key,shader); return shader; }
 if(std::filesystem::exists(compiled,error) && std::filesystem::last_write_time(compiled,error)>=std::filesystem::last_write_time(source,error) && SUCCEEDED(D3DReadFileToBlob(compiled.c_str(),&shader))) { cache.emplace(key,shader); return shader; }
 const D3D_SHADER_MACRO d3d11Macros[]={{"E999_D3D11","1"},{nullptr,nullptr}};
 const HRESULT result=D3DCompileFromFile(source.c_str(),d3d11?d3d11Macros:nullptr,D3D_COMPILE_STANDARD_FILE_INCLUDE,entry,target,flags,0,&shader,&errors);
 if(FAILED(result)) { std::string message="Shader compilation failed: "+source.u8string(); if(errors) message+='\n'+std::string(static_cast<const char*>(errors->GetBufferPointer()),errors->GetBufferSize()); throw std::runtime_error(message); }
 cache.emplace(key,shader); return shader;
}
}
