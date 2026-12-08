#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <dxgi1_6.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <string>
#include "AutoQuality.h"
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d12.lib")
namespace e999 {
// Hardware tier before a D3D12 device exists (graphics.preset = :auto is resolved by the Ruby process, which
// starts before the renderer). Reads the first high-performance hardware adapter from DXGI only: it creates
// no device and never changes which GPU the engine uses. Ada or newer is recognised by NVIDIA device id
// (0x2600 and up: RTX 40 / 50); the renderer's own tier (opacity micromap caps, UMA) drives auto quality.
// An adapter without D3D12 feature level 12_0 is the legacy tier (D3D12CreateDevice with no output only checks support).
// E999_FORCE_HARDWARE_TIER=0..4 overrides both (testing another class of PC on this one).
inline int ForcedHardwareTier(){
 wchar_t value[8]{};if(GetEnvironmentVariableW(L"E999_FORCE_HARDWARE_TIER",value,8)!=1||value[0]<L'0'||value[0]>L'4')return -1;return value[0]-L'0';}
inline int ProbeHardwareTier(){
 if(const int forced=ForcedHardwareTier();forced>=0)return forced;
 static const int tier=[]{
  Microsoft::WRL::ComPtr<IDXGIFactory6> factory;if(FAILED(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory))))return 1;
  for(UINT index=0;;++index){Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
   if(FAILED(factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))))break;
   DXGI_ADAPTER_DESC1 desc{};if(FAILED(adapter->GetDesc1(&desc))||(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))continue;
   const bool ada=desc.VendorId==0x10DE&&desc.DeviceId>=0x2600;
   const bool d3d12=SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,__uuidof(ID3D12Device),nullptr));
   return HardwareTier({desc.DedicatedVideoMemory,false,ada,d3d12});}
  return 3;}();
 return tier;}
// The Ruby child reads E999_HARDWARE_TIER (Worker.rb StudioGraphics#preset = :auto).
inline void PublishHardwareTier(){
 const std::wstring value(1,wchar_t(L'0'+ProbeHardwareTier()));SetEnvironmentVariableW(L"E999_HARDWARE_TIER",value.c_str());}
}
