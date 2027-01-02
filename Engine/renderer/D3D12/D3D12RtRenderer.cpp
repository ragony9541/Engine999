#include "D3D12RtRenderer.h"
#include "Engine/core/CinemaSampling.h"
#include "Engine/renderer/scene/SkyImage.h"
#include "Engine/assets/NeuralBrdfAsset.h"
#include "RtSceneLimits.h"
#include "Engine/core/Parallel.h"
#include "D3D12Dlss.h"
#include "D3D12Nrd.h"
#include "D3D12Nrc.h"
#include "D3D12Ser.h"
#include "D3D12Omm.h"
#include "D3D12Lss.h"
#include "D3D12NtcTexture.h"
#include "D3D12CommandContext.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include <d3dcompiler.h>
#include <DirectXPackedVector.h>
#include <filesystem>
#include <unordered_map>
#include <stdexcept>
#include <cstring>
#include <cstdio>
#include <chrono>
#include <iostream>
#include <algorithm>
#include <cmath>
#include <future>
#include <thread>
#include <exception>

namespace e999 {
namespace { // GPU marker: names the following breadcrumbs in DRED device-removed reports (Engine/core/CrashReport.cpp).
 void GpuMarker(ID3D12GraphicsCommandList* list,const wchar_t* name){list->SetMarker(0,name,UINT((wcslen(name)+1)*sizeof(wchar_t)));}
 // What Prepare bakes besides geometry: texture table slots, the emissive light list and the clear coat / sheen
 // shader variant. Record refreshes transforms, material values and lights every frame, so only a change here
 // (or new geometry, CanUpdate) needs a Prepare, which waits for the GPU and drops RT history.
 // Clear coat / sheen / anisotropy: the PureRtLobes variant.
 bool RtLobes(const e999::Material& m){return !m.terrain&&(m.clearcoat>0||m.sheenColor.x>0||m.sheenColor.y>0||m.sheenColor.z>0||(m.characterType==0&&m.anisotropyStrength>0));}
 std::uint64_t PrepareSignature(const e999::Scene& scene){
  // Runs every frame (NeedsPrepare) and streams every object's material from memory: 65536 objects took 1.1 ms on one
  // thread (2026-12-02). Large scenes hash 8192-object chunks in parallel and mix the chunk hashes in order.
  const auto& objects=scene.GetObjects();
  auto range=[&](size_t begin,size_t end){std::uint64_t h=1469598103934665603ull;auto mix=[&](std::uint64_t v){h=(h^v)*1099511628211ull;};auto ptr=[&](const auto& t){mix(std::uint64_t(reinterpret_cast<std::uintptr_t>(t.get())));};
   for(size_t i=begin;i<end;++i){const auto& object=objects[i];const auto& m=object.material;const auto e=m.emissiveColor;
   mix((!m.glass&&m.windStrength==0&&!object.particles&&(e.x>0||e.y>0||e.z>0))|(m.terrain?2u:0u)|(m.heightScale>0?4u:0u)|(RtLobes(m)?8u:0u));
   ptr(m.albedoTexture);ptr(m.normalTexture);ptr(m.roughnessTexture);ptr(m.metallicTexture);ptr(m.emissiveTexture);ptr(m.occlusionTexture);ptr(m.heightTexture);ptr(m.coatTexture);ptr(m.sheenTexture);ptr(m.anisotropyTexture);ptr(m.detailTexture);ptr(m.wrinkleTexture);ptr(m.terrainSplat);
   for(const auto& t:m.terrainAlbedo)ptr(t);for(const auto& t:m.terrainNormal)ptr(t);}
   return h;};
  constexpr size_t chunk=8192;std::vector<std::uint64_t> parts((objects.size()+chunk-1)/chunk);
  e999::ParallelChunks(objects.size(),chunk,[&](size_t begin,size_t end,size_t c){parts[c]=range(begin,end);});
  std::uint64_t h=(1469598103934665603ull^objects.size())*1099511628211ull;for(auto part:parts)h=(h^part)*1099511628211ull;
  return h;}
}
using Microsoft::WRL::ComPtr;
using namespace DirectX;
namespace {
// Toon (characterType 4) needs no index of refraction / transmission: properties.z carries the outline width (m) and
// properties.w the style bits (1 face, 2 hair) for ToonLighting and the RT outline pass.
// Non-glass, non-toon objects: properties.z detail map strength, .w wrinkle weight (per frame); optical.x detail map repeats,
// and for generic materials (type 0) optical.zw anisotropy strength / rotation. Glass keeps ior / transmission / thickness.
XMFLOAT4 RtProperties(const e999::Material& m){if(m.characterType==4)return XMFLOAT4{m.roughness,m.metallic,std::max(m.outline,0.f),float((m.toonFace?1:0)|(m.toonHair?2:0)|(m.toonFace&&m.toonFaceSdf&&m.heightTexture?4:0))};if(m.glass)return XMFLOAT4{m.roughness,m.metallic,m.indexOfRefraction,m.transmission};return XMFLOAT4{m.roughness,m.metallic,m.detailTexture?std::clamp(m.detailMapStrength,0.f,1.f):0.f,m.wrinkleTexture?std::clamp(m.wrinkleWeight,0.f,1.f):0.f};}
// Procedural micro detail (Raster DetailHeight): kind 1 weave / 2 pores in uvMesh.w bits 17-18, strength /31 in bits 19-23; repeats as half bits in terrainNormals.w >> 16.
UINT RtDetailBits(const e999::Material& m){if(m.terrain||(m.glass&&m.detail!=3)||m.characterType==4||m.detail<1||m.detail>3||(m.detailStrength<=0&&m.detail!=3))return 0;return (m.detail<<17)|(UINT(std::lround(std::clamp(m.detailStrength,0.f,1.f)*31))<<19);}
UINT RtDetailScale(const e999::Material& m){return UINT(DirectX::PackedVector::XMConvertFloatToHalf(std::clamp(m.detailScale,1.f,60000.f)))<<16;}
// Toon face shadow map (RT): layerTiling = face forward xyz + the face up as octahedral 12:12 bits in an exact float.
bool RtFaceFrame(const e999::Material& m){return m.characterType==4&&m.toonFace&&m.toonFaceSdf&&m.heightTexture;}
XMFLOAT4 RtFaceTiling(const e999::Material& m){XMVECTOR up=XMVector3Normalize(XMLoadFloat3(&m.faceUp));XMFLOAT3 u;XMStoreFloat3(&u,up);const float sum=std::abs(u.x)+std::abs(u.y)+std::abs(u.z);float ox=sum>0?u.x/sum:0,oy=sum>0?u.y/sum:1;if(u.z<0){const float tx=(1-std::abs(oy))*(ox>=0?1.f:-1.f),ty=(1-std::abs(ox))*(oy>=0?1.f:-1.f);ox=tx;oy=ty;}
 const UINT qx=UINT(std::lround((std::clamp(ox,-1.f,1.f)*.5f+.5f)*4095)),qy=UINT(std::lround((std::clamp(oy,-1.f,1.f)*.5f+.5f)*4095));return XMFLOAT4{m.faceForward.x,m.faceForward.y,m.faceForward.z,float((qx<<12)|qy)};}XMFLOAT4 RtOptical(const e999::Material& m){XMFLOAT4 o{std::max(m.thickness,.0001f),m.scatter,m.characterType==5?m.sheerSkin.x:m.wetness,m.characterType==5?m.sheerSkin.y:m.anisotropy};if(!m.glass&&m.characterType!=4)o.x=std::clamp(m.detailMapScale,.01f,10000.f);if(!m.glass&&m.characterType==0){o.z=std::clamp(m.anisotropyStrength,0.f,1.f);o.w=std::isfinite(m.anisotropyRotation)?m.anisotropyRotation:0.f;}return o;}

void Check(HRESULT hr,const char* msg) { if(FAILED(hr)){char code[16];std::snprintf(code,sizeof(code)," (0x%08X)",unsigned(hr));throw std::runtime_error(std::string(msg)+code);} }
// The driver compiles each large RT variant on the calling thread. Device
// creation is free-threaded and NVAPI pipeline options are device-global, so
// independent variants are created concurrently inside the caller's scope.
template<size_t N> std::array<ComPtr<ID3D12PipelineState>,N> ComputeStates(ID3D12Device* device,ID3D12RootSignature* root,const std::array<const wchar_t*,N>& files,const char* missing,const char* failed){
    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);const auto folder=std::filesystem::path(executable).parent_path()/L"Shaders";
    std::array<std::future<ComPtr<ID3D12PipelineState>>,N> pending;
    for(size_t i=0;i<N;++i)pending[i]=std::async(std::launch::async,[=]{ComPtr<ID3DBlob> blob;Check(D3DReadFileToBlob((folder/files[i]).c_str(),&blob),missing);D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=root;pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};ComPtr<ID3D12PipelineState> state;Check(device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&state)),failed);return state;});
    std::array<ComPtr<ID3D12PipelineState>,N> states;std::exception_ptr error;
    for(size_t i=0;i<N;++i)try{states[i]=pending[i].get();}catch(...){if(!error)error=std::current_exception();}
    if(error)std::rethrow_exception(error);return states;
}
ComPtr<ID3D12Resource> Upload(ID3D12Device* device,UINT64 bytes,bool readback=false) {
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=readback?D3D12_HEAP_TYPE_READBACK:D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
    desc.Height=1; desc.DepthOrArraySize=1; desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> resource;
    Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,readback?D3D12_RESOURCE_STATE_COPY_DEST:D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&resource)),"RT buffer allocation failed."); return resource;
}
struct ObjectGpu { XMFLOAT4X4 normal,previousWorld,world; XMFLOAT4 color,properties,emissionGlass,uvMesh,materialOptions,optical,ntcChannels; XMUINT4 textures; XMUINT4 textures2; XMUINT4 terrainNormals; XMFLOAT4 layerTiling; };
// RtSceneLimits.h spells HLSL registers as literals; keep them on the table layout.
static_assert(RT_INDEX_SLOT==2+RT_MAX_MESHES && RT_TEXTURE_SLOT==2+2*RT_MAX_MESHES && RT_TEXTURE_SLOT+RT_MAX_TEXTURES==2+RT_SRV_COUNT);
static_assert(RT_EMISSIVE_SLOT==RT_SRV_COUNT+2 && RT_PREVIOUS_SLOT==RT_SRV_COUNT+6 && RT_LIGHT_SLOT==RT_LIGHT_SHADER_REGISTER);
static_assert(Scene::MaxObjects==RT_MAX_OBJECTS && RT_NTC_WEIGHT_SLOT==RT_NTC_TEXTURES && RT_NTC_CONSTANT_SLOT==2*RT_NTC_TEXTURES);
struct LightGpu { XMFLOAT4 positionRange,colorIntensity,directionInner,options; };
// Lights moved to structured buffers (RT_MAX_LIGHTS); keep this layout in sync with PureRt.hlsl's Frame cbuffer.
// Projected decal (C-7): world -> unit-box rows, colour/opacity, roughness, metallic, normal
// strength, fade, texture slots, and the box's world U/V axes for normal mapping. 128 bytes.
struct DecalGpu { XMFLOAT4 rows[3]; XMFLOAT4 color,material; XMUINT4 textures; XMFLOAT4 axisU,axisV; };
static_assert(sizeof(DecalGpu)==128);
struct FrameGpu { XMFLOAT4X4 inverse; XMFLOAT4 eye,parameters; XMFLOAT4 counts;XMFLOAT4X4 current,previous;XMFLOAT4 jitter,previousEye,pathOptions,lightingOptions,diOptions; XMFLOAT4 giOptions,postOptions,fogOptions,cameraForward,nrdOptions,regirOptions,ptOptions,lensOptions,motionOptions,volumeOptions,glassOptions,sharcOptions,skinOptions,exposureOptions,gradeOptions,sunDirection,sunIrradiance,skyOptions,hdrOptions,fluidOptions,toonOptions,cinemaLook,cinemaLens,cinemaFlare,cinemaBokeh,cloudOptions,cloudLayer,nightOptions,weatherOptions,weatherFall,weatherLight,waterOptions,waterArea,waterRipples[16],stainOptions,stains[64],stainColors[64],weatherLightning; };
static_assert(sizeof(ObjectGpu)==368 && sizeof(LightGpu)==64 && sizeof(FrameGpu)==3184);
}
D3D12RtRenderer::D3D12RtRenderer(const D3D12Device& device,bool omm,UINT ommLevel):m_Device(device.GetDevice()),m_Dlss(device.Dlss()),m_Omm(omm),m_OmmLevel(ommLevel) {
    if(ommLevel>8)throw std::invalid_argument("OMM subdivision level must be 0..8");
    OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_5};
    if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1 || FAILED(m_Device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&model,sizeof(model))) || model.HighestShaderModel<D3D_SHADER_MODEL_6_5)
        throw std::runtime_error("Standalone RT requires DXR1.1 and SM6.5.");
    wchar_t executable[32768]{}; if(!GetModuleFileNameW(nullptr,executable,32768)) throw std::runtime_error("RT executable path unavailable.");
    ComPtr<ID3DBlob> shader; Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders"/L"PureRt.cso").c_str(),&shader),"Standalone RT shader unavailable.");
    D3D12_DESCRIPTOR_RANGE ranges[4]{};
    ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,RT_SRV_COUNT,2,0,0}; ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_UAV,RT_UAV_COUNT,0,0,0};
    D3D12_ROOT_PARAMETER parameters[32]{};
    parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV; parameters[0].Descriptor.ShaderRegister=0;
    parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV; parameters[1].Descriptor.ShaderRegister=1;
    for(UINT i=2;i<4;++i) { parameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; parameters[i].DescriptorTable={1,&ranges[i-2]}; }
    parameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameters[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[5].Descriptor.ShaderRegister=(RT_SRV_COUNT+2);
    parameters[6].ParameterType=parameters[7].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[6].Descriptor.ShaderRegister=(RT_SRV_COUNT+3);parameters[7].Descriptor.ShaderRegister=(RT_SRV_COUNT+4);
    D3D12_STATIC_SAMPLER_DESC sampler{}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_WRAP; sampler.MaxLOD=D3D12_FLOAT32_MAX;
    sampler.MaxAnisotropy=1; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    parameters[8].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[8].Constants={1,0,1};
    parameters[9].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[9].Descriptor.ShaderRegister=(RT_SRV_COUNT+5);
    parameters[10].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[10].Descriptor.ShaderRegister=(RT_SRV_COUNT+6);
    for(UINT i=11;i<16;++i){parameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[i].Descriptor.ShaderRegister=i-11;parameters[i].Descriptor.RegisterSpace=1;}
    for(UINT i=16;i<22;++i){parameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[i].Descriptor.ShaderRegister=i-16;parameters[i].Descriptor.RegisterSpace=2;}
    parameters[22].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;parameters[22].Descriptor.RegisterSpace=2;
    ranges[2]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3*RT_NTC_TEXTURES,0,4,0};parameters[23].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[23].DescriptorTable={1,&ranges[2]};
    // 24/25: current and previous local lights (StructuredBuffer<LightData>).
    parameters[24].ParameterType=parameters[25].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[24].Descriptor.ShaderRegister=RT_LIGHT_SHADER_REGISTER;parameters[25].Descriptor.ShaderRegister=RT_PREVIOUS_LIGHT_SHADER_REGISTER;
    // 26: auto-exposure state (RWStructuredBuffer<float4> exposureState : u0, space5).
    parameters[26].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[26].Descriptor.RegisterSpace=5;
    // 27: projected decals (cbuffer Decals : b0, space7).
    parameters[27].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;parameters[27].Descriptor.RegisterSpace=7;
    // 28: NVIDIA Flow fluid volume (Texture3D t0 + bounds/fire light Texture2D t1, space8).
    ranges[3]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,8,0};parameters[28].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[28].DescriptorTable={1,&ranges[3]};
    // 29: experimental RTX Neural Shading weights (ByteAddressBuffer t0, space9), PureRtNeural only.
    parameters[29].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[29].Descriptor.RegisterSpace=9;
    // 30: emissive triangle world-vertex cache (RWStructuredBuffer<float4> emissiveCache : u0, space10).
    parameters[30].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[30].Descriptor.RegisterSpace=10;
    // 31: light grid (RWStructuredBuffer<uint> lightGrid : u0, space11), built by LightGridMain above RT_FULL_LIGHT_LOOP lights.
    parameters[31].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[31].Descriptor.RegisterSpace=11;
    D3D12_ROOT_SIGNATURE_DESC root{32,parameters,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> serialized,errors; Check(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&errors),"RT root serialization failed.");
    Check(m_Device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&m_Root)),"RT root creation failed.");
    m_RootBlob=serialized;
    // The base RT pipelines compile concurrently (the driver compiles each on the calling thread).
    {const auto states=ComputeStates<14>(m_Device.Get(),m_Root.Get(),{L"PureRt.cso",L"PureRtTone.cso",L"PureRtDenoise.cso",L"PureRtBloom.cso",L"PureRtNrdComposite.cso",L"PureRtReGir.cso",L"PureRtMotionBlur.cso",L"PureRtExposure.cso",L"PureRtGiSpatial.cso",L"PureRtEmissiveCache.cso",L"PureRtLightGrid.cso",L"PureRtToonOutline.cso",L"PureRtDiTemporal.cso",L"PureRtDiAtrous.cso"},"RT shader missing","RT compute pipeline failed");
     m_State=states[0];m_ToneState=states[1];m_DenoiseState=states[2];m_BloomState=states[3];m_NrdCompositeState=states[4];m_ReGirState=states[5];m_MotionBlurState=states[6];m_ExposurePso=states[7];m_GiSpatialState=states[8];m_EmissiveCacheState=states[9];m_LightGridState=states[10];m_ToonOutlineState=states[11];m_DiTemporalState=states[12];m_DiAtrousState=states[13];}
    {const char* v=std::getenv("E999_DI_DENOISE");m_DiDenoise=!(v&&*v=='0');}
    {D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=UINT64(RT_LIGHT_GRID_CELLS)*RT_LIGHT_GRID_STRIDE*sizeof(UINT);desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
     Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&m_LightGrid)),"Light grid allocation failed");}
    {D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=16;desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
     Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&m_ExposureBuffer)),"Auto exposure state allocation failed");}
    D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors=RT_HEAP_COUNT; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Check(m_Device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&m_Heap)),"RT descriptor allocation failed.");
    m_Stride=m_Device->GetDescriptorHandleIncrementSize(heap.Type);SetFluidVolume(nullptr,nullptr,.01f);
    auto extension=m_Heap->GetCPUDescriptorHandleForHeapStart();extension.ptr+=(RT_SRV_COUNT+RT_UAV_COUNT)*SIZE_T(m_Stride);
    D3D12_UNORDERED_ACCESS_VIEW_DESC extensionView{};extensionView.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;extensionView.Buffer.NumElements=1;extensionView.Buffer.StructureByteStride=256;m_Device->CreateUnorderedAccessView(nullptr,nullptr,&extensionView,extension);
    D3D12_QUERY_HEAP_DESC queries{}; queries.Count=2*RtTimingMarks; queries.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    Check(m_Device->CreateQueryHeap(&queries,IID_PPV_ARGS(&m_Queries)),"RT timestamps failed.");
    Check(device.GetCommandQueue()->GetTimestampFrequency(&m_Frequency),"RT frequency failed.");
    std::array<XMFLOAT2,256> offsets;for(unsigned i=0;i<offsets.size();++i){float radius=std::sqrt((i+.5f)/offsets.size()),angle=i*2.39996323f;offsets[i]={radius*std::cos(angle),radius*std::sin(angle)};}m_DiNeighbors=Upload(m_Device.Get(),sizeof(offsets));void* neighborData=nullptr;D3D12_RANGE neighborRead{0,0};Check(m_DiNeighbors->Map(0,&neighborRead,&neighborData),"RTXDI neighbor upload failed");std::memcpy(neighborData,offsets.data(),sizeof(offsets));m_DiNeighbors->Unmap(0,nullptr);
    for(UINT i=0;i<2;++i) { m_Frames[i]=Upload(m_Device.Get(),(sizeof(FrameGpu)+255)&~size_t(255)); m_Times[i]=Upload(m_Device.Get(),RtTimingMarks*sizeof(UINT64),true); m_LightBuffers[i]=Upload(m_Device.Get(),RT_MAX_LIGHTS*sizeof(LightGpu)); m_PreviousLightBuffers[i]=Upload(m_Device.Get(),RT_MAX_LIGHTS*sizeof(LightGpu)); m_SkyLut[i]=Upload(m_Device.Get(),AtmosphereState::LutWidth*AtmosphereState::LutHeight*sizeof(XMFLOAT4)); m_DecalBuffers[i]=Upload(m_Device.Get(),RT_MAX_DECALS*sizeof(DecalGpu)); }
    {D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=AtmosphereState::LutWidth;desc.Height=AtmosphereState::LutHeight;desc.DepthOrArraySize=desc.MipLevels=1;desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.SampleDesc.Count=1;
     Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&m_SkyTexture)),"RT sky LUT texture allocation failed");}
    m_Atmosphere=ComputeAtmosphere(m_AtmosphereSettings);
    // Warm the driver's shader cache for optional paths (PT, NRC, SHaRC, NTC) on a low-priority
    // thread. The PSOs are discarded: the first synchronous enable then hits the driver cache
    // instead of a cold compile. Only device/root references are captured, so the renderer may
    // be destroyed first. E999_PSO_WARMUP=0 disables it.
    {
        wchar_t setting[8]{};const bool warm=!(GetEnvironmentVariableW(L"E999_PSO_WARMUP",setting,8)&&setting[0]==L'0');
        std::vector<std::filesystem::path> files;const auto folder=std::filesystem::path(executable).parent_path()/L"Shaders";
        for(const wchar_t* name:{L"PureRtPtInitial.cso",L"PureRtPtTemporal.cso",L"PureRtPtSpatial.cso",L"PureRtPtFinal.cso",L"PureRtNrcUpdate.cso",L"PureRtNrcQuery.cso",L"PureRtNrcComposite.cso",L"PureRtSharcUpdate.cso",L"PureRtSharcQuery.cso",L"PureRtNtc.cso",L"PureRtLobes.cso"})if(std::filesystem::exists(folder/name))files.push_back(folder/name);
        ComPtr<ID3D12Device> warmDevice=m_Device.Get();ComPtr<ID3D12RootSignature> warmRoot=m_Root;const bool omm=m_Omm;
        if(warm&&!files.empty())std::thread([warmDevice,warmRoot,files,omm]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
            for(const auto& file:files){ComPtr<ID3DBlob> blob;if(FAILED(D3DReadFileToBlob(file.c_str(),&blob)))continue;OmmPipelineScope scope(warmDevice.Get(),omm,D3D12Lss::Supported(warmDevice.Get()));D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=warmRoot.Get();pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};ComPtr<ID3D12PipelineState> state;warmDevice->CreateComputePipelineState(&pso,IID_PPV_ARGS(&state));}}).detach();
    }
}
D3D12RtRenderer::~D3D12RtRenderer()=default;
void D3D12RtRenderer::WarmPipelines(const std::vector<std::wstring>& files){
    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);const auto folder=std::filesystem::path(executable).parent_path()/L"Shaders";
    OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));
    std::vector<std::future<void>> pending;
    for(const auto& name:files)if(std::filesystem::exists(folder/name))pending.push_back(std::async(std::launch::async,[device=m_Device.Get(),root=m_Root.Get(),file=folder/name]{
        ComPtr<ID3DBlob> blob;if(FAILED(D3DReadFileToBlob(file.c_str(),&blob)))return;D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=root;pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};
        ComPtr<ID3D12PipelineState> state;device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&state));}));
    for(auto& job:pending)job.get();
}
UINT64 D3D12RtRenderer::SerDispatches()const{return m_Ser?m_Ser->Dispatches():0;}
void D3D12RtRenderer::SetSerEnabled(D3D12CommandContext& context,bool enabled){if(bool(m_Ser)==enabled)return;context.WaitForGpu();if(enabled)m_Ser=std::make_unique<D3D12Ser>(m_Device.Get(),m_RootBlob.Get(),m_Omm);else m_Ser.reset();m_HasHistory=false;m_Samples=0;}
UINT64 D3D12RtRenderer::NrcFrames()const{return m_Nrc?m_Nrc->Frames():0;}
ID3D12Resource* D3D12RtRenderer::NrcCounters()const{return m_Nrc?m_Nrc->Counters():nullptr;}
ID3D12Resource* D3D12RtRenderer::NrcQueryPaths()const{return m_Nrc?m_Nrc->QueryPaths():nullptr;}
void D3D12RtRenderer::Submitted(ID3D12CommandQueue* queue){if(m_Nrc)m_Nrc->End(queue);}
void D3D12RtRenderer::SetNrcEnabled(D3D12CommandContext& context,bool enabled,float bounds,float threshold,unsigned iterations,float learningRate){
    if(!std::isfinite(bounds)||bounds<1||bounds>100000||!std::isfinite(threshold)||threshold<.001f||threshold>10||iterations<1||iterations>16||!std::isfinite(learningRate)||learningRate<.0001f||learningRate>.01f)throw std::invalid_argument("Invalid NRC bounds/threshold/iterations/learning rate.");
    if(enabled&&(m_Sharc||m_ReStirGi||m_ReStirPt))throw std::invalid_argument("NRC requires SHaRC and ReSTIR GI/PT disabled.");
    if(bool(m_Nrc)==enabled&&bounds==m_NrcBounds&&threshold==m_NrcThreshold&&iterations==m_NrcIterations&&learningRate==m_NrcLearningRate)return;
    context.WaitForGpu();
    if(enabled&&!m_Nrc){
        auto neural=std::make_unique<D3D12Nrc>(m_Device.Get());
        OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));
        auto states=ComputeStates<3>(m_Device.Get(),m_Root.Get(),{L"PureRtNrcUpdate.cso",L"PureRtNrcQuery.cso",L"PureRtNrcComposite.cso"},"NRC shader missing","NRC PSO failed");
        for(auto& frame:m_NrcFrames)frame=Upload(m_Device.Get(),(sizeof(FrameGpu)+255)&~size_t(255));
        if(m_InputWidth&&m_InputHeight)neural->Configure(m_InputWidth,m_InputHeight,8,bounds,iterations);
        m_NrcStates=std::move(states);m_Nrc=std::move(neural);
    }
    if(!enabled)m_Nrc.reset();
    if(m_Nrc&&m_InputWidth&&m_InputHeight)m_Nrc->Configure(m_InputWidth,m_InputHeight,8,bounds,iterations);
    m_NrcBounds=bounds;m_NrcThreshold=threshold;m_NrcIterations=iterations;m_NrcLearningRate=learningRate;
    m_HasHistory=false;m_Samples=0;
}
UINT64 D3D12RtRenderer::NrdDispatchCount()const{return m_Nrd?m_Nrd->DispatchCount():0;}
void D3D12RtRenderer::SetNrdEnabled(D3D12CommandContext& context,bool enabled){if(m_UseNrd==enabled)return;context.WaitForGpu();m_UseNrd=enabled;if(enabled)m_Nrd=std::make_unique<D3D12Nrd>(m_Device.Get());else m_Nrd.reset();UINT w=m_Width,h=m_Height;m_Width=m_Height=0;m_HasHistory=false;m_Serial=0;if(w&&h)Resize(w,h);}
void D3D12RtRenderer::SetSharcEnabled(D3D12CommandContext& context,bool enabled,float scale){
    if(!std::isfinite(scale)||scale<1||scale>4096)throw std::invalid_argument("SHaRC scene scale must be 1..4096.");
    if(enabled&&(m_Nrc||m_ReStirPt||m_ReStirGi))throw std::invalid_argument("SHaRC requires NRC and ReSTIR GI/PT disabled.");
    if(m_Sharc==enabled&&m_SharcScale==scale)return;
#if E999_SHARC
    context.WaitForGpu();
    if(enabled&&!m_SharcStates[0]){
        OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));
        D3D12_FEATURE_DATA_D3D12_OPTIONS4 support{};
        if(FAILED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS4,&support,sizeof(support)))||!support.Native16BitShaderOpsSupported)
            throw std::runtime_error("SHaRC requires native 16-bit shader operations.");
        m_SharcStates=ComputeStates<4>(m_Device.Get(),m_Root.Get(),{L"PureRtSharcClear.cso",L"PureRtSharcUpdate.cso",L"PureRtSharcResolve.cso",L"PureRtSharcQuery.cso"},"SHaRC shader missing","SHaRC compute pipeline failed");
    }
    if(enabled&&!m_SharcBuffers[0]){
        std::array<ComPtr<ID3D12Resource>,5> buffers;
        std::array<ComPtr<ID3D12Resource>,2> frames;
        const UINT strides[]={8,4,16,16,4};
        for(UINT i=0;i<5;++i){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=UINT64(i==4?16:SharcCapacity)*strides[i];
            desc.Height=1;desc.DepthOrArraySize=1;desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&buffers[i])),"SHaRC cache allocation failed");}
        for(auto& f:frames)f=Upload(m_Device.Get(),(sizeof(FrameGpu)+255)&~size_t(255));
        // Commit only after every allocation succeeds; a failed enable can be
        // retried without leaving an incomplete set of frame uploads behind.
        m_SharcBuffers=std::move(buffers);m_SharcFrames=std::move(frames);
    }
    if(!enabled){for(auto& b:m_SharcBuffers)b.Reset();for(auto& f:m_SharcFrames)f.Reset();}
    m_Sharc=enabled;m_SharcScale=scale;m_HasHistory=false;m_Samples=0;
#else
    (void)context;if(enabled)throw std::runtime_error("SHaRC was disabled in this build. Configure E999_SHARC=ON.");
    m_SharcScale=scale;
#endif
}
std::array<XMFLOAT4,4> D3D12RtRenderer::ProbeHistorySurface(D3D12CommandContext& context){
    OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));
    if(!m_HasHistory)throw std::runtime_error("Record a frame before probing history shading.");context.WaitForGpu();
    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);ComPtr<ID3DBlob> blob;
    Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/PureRtHistorySurface.cso").c_str(),&blob),"History shading probe missing");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=m_Root.Get();pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};ComPtr<ID3D12PipelineState> state;Check(m_Device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&state)),"History probe PSO failed");
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=64;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> output;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&output)),"History probe allocation failed");auto readback=Upload(m_Device.Get(),64,true);
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){ID3D12DescriptorHeap* heaps[]={m_Heap.Get()};list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m_Root.Get());list->SetPipelineState(state.Get());
        list->SetComputeRootShaderResourceView(0,m_Acceleration.GetAddress());list->SetComputeRootShaderResourceView(10,m_Acceleration.PreviousAddress());list->SetComputeRootShaderResourceView(1,m_Objects[m_LastRecordedSlot]->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(9,m_MeshStrides->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(24,m_LightBuffers[m_LastRecordedSlot]->GetGPUVirtualAddress());if(m_EmissiveCache)list->SetComputeRootUnorderedAccessView(30,m_EmissiveCache->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(31,m_LightGrid->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(25,m_PreviousLightBuffers[m_LastRecordedSlot]->GetGPUVirtualAddress());list->SetComputeRootDescriptorTable(2,m_Heap->GetGPUDescriptorHandleForHeapStart());list->SetComputeRootConstantBufferView(4,m_Frames[m_LastRecordedSlot]->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(15,output->GetGPUVirtualAddress());const UINT slot=m_LastRecordedSlot;auto ntc=m_Heap->GetGPUDescriptorHandleForHeapStart();ntc.ptr+=RT_NTC_HEAP_START*UINT64(m_Stride);list->SetComputeRootDescriptorTable(23,ntc);auto fluid=m_Heap->GetGPUDescriptorHandleForHeapStart();fluid.ptr+=RT_FLUID_HEAP_START*UINT64(m_Stride);list->SetComputeRootDescriptorTable(28,fluid);if(m_NeuralWeights)list->SetComputeRootShaderResourceView(29,m_NeuralWeights->GetGPUVirtualAddress());auto uavs=m_Heap->GetGPUDescriptorHandleForHeapStart();uavs.ptr+=RT_SRV_COUNT*UINT64(m_Stride);list->SetComputeRootDescriptorTable(3,uavs);list->SetComputeRootUnorderedAccessView(26,m_ExposureBuffer->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(27,m_DecalBuffers[slot]->GetGPUVirtualAddress());list->Dispatch(1,1,1);
        D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);list->CopyBufferRegion(readback.Get(),0,output.Get(),0,64);
    });
    std::array<XMFLOAT4,4> result;void* data=nullptr;D3D12_RANGE read{0,64};Check(readback->Map(0,&read,&data),"History probe readback failed");std::memcpy(result.data(),data,64);D3D12_RANGE none{0,0};readback->Unmap(0,&none);return result;
}
void D3D12RtRenderer::Prepare(const D3D12Device& device,D3D12CommandContext& context,const Scene& scene) {
    context.WaitForGpu();
    if(m_Nrc)m_Nrc->Reset();
    if(scene.GetObjects().empty() || scene.GetObjects().size()>RT_MAX_OBJECTS) throw std::runtime_error("RT scene needs 1.."+std::to_string(RT_MAX_OBJECTS)+" render objects.");
    m_Acceleration.SetClusterLod(m_MegaGeometryError);
    // E999_FRAME_PROFILE: seconds per Prepare stage (huge levels: acceleration build vs material tables).
    const bool timed=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"E999_FRAME_PROFILE",v,4)>0&&v[0]!=L'0';}();const auto prepareStart=std::chrono::steady_clock::now();
    auto stage=[&](const char* name){if(timed)std::cout<<"[rt prepare] "<<name<<' '<<std::chrono::duration<double>(std::chrono::steady_clock::now()-prepareStart).count()<<" s ("<<scene.GetObjects().size()<<" objects)\n"<<std::flush;};
    if(!m_Acceleration.CanUpdate(scene,true,m_MegaGeometry,m_Omm,m_OmmLevel,m_NativeHair))m_Acceleration.Build(device,context,scene,true,m_MegaGeometry,m_Omm,m_OmmLevel,m_NativeHair);
    stage("acceleration");
    if(!m_Acceleration.GetAddress()) throw std::runtime_error("RT scene has no traceable geometry.");
    std::unordered_map<UINT,UINT> meshes;m_MeshStrides=Upload(m_Device.Get(),RT_MAX_MESHES*sizeof(UINT));std::array<UINT,RT_MAX_MESHES> strides;strides.fill(80);
    auto descriptor=[&](UINT index) { auto h=m_Heap->GetCPUDescriptorHandleForHeapStart(); h.ptr+=SIZE_T(index)*m_Stride; return h; };
    D3D12_SHADER_RESOURCE_VIEW_DESC view{}; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
    for(UINT i=0;i<RT_MAX_MESHES;++i) { view.Format=DXGI_FORMAT_R32_TYPELESS; view.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW; view.Buffer.NumElements=1; m_Device->CreateShaderResourceView(nullptr,&view,descriptor(i)); view.Format=DXGI_FORMAT_R32_UINT; view.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_NONE; m_Device->CreateShaderResourceView(nullptr,&view,descriptor(RT_MAX_MESHES+i)); }
    D3D12_SHADER_RESOURCE_VIEW_DESC texture{}; texture.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; texture.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; texture.Format=DXGI_FORMAT_R8G8B8A8_UNORM; texture.Texture2D.MipLevels=1;
    for(UINT i=0;i<RT_MAX_TEXTURES;++i) m_Device->CreateShaderResourceView(nullptr,&texture,descriptor(2*RT_MAX_MESHES+i));
    {D3D12_SHADER_RESOURCE_VIEW_DESC sky=texture;sky.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;sky.Texture2D.MipLevels=1;m_Device->CreateShaderResourceView(m_SkyTexture.Get(),&sky,descriptor(2*RT_MAX_MESHES+RT_SKY_TEXTURE));}
    std::unordered_map<const Texture*,UINT> textureSlots;
    m_NtcTextures=0;
    D3D12_SHADER_RESOURCE_VIEW_DESC ntcLatent{};ntcLatent.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;ntcLatent.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2DARRAY;ntcLatent.Format=DXGI_FORMAT_B4G4R4A4_UNORM;ntcLatent.Texture2DArray.MipLevels=1;ntcLatent.Texture2DArray.ArraySize=1;
    D3D12_SHADER_RESOURCE_VIEW_DESC ntcWeights{};ntcWeights.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;ntcWeights.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;ntcWeights.Format=DXGI_FORMAT_R32_TYPELESS;ntcWeights.Buffer.NumElements=1;ntcWeights.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
    D3D12_SHADER_RESOURCE_VIEW_DESC ntcConstants{};ntcConstants.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;ntcConstants.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;ntcConstants.Buffer.NumElements=1;ntcConstants.Buffer.StructureByteStride=336;
    for(UINT slot=0;slot<RT_NTC_TEXTURES;++slot){m_Device->CreateShaderResourceView(nullptr,&ntcLatent,descriptor(RT_NTC_HEAP_START+slot));m_Device->CreateShaderResourceView(nullptr,&ntcWeights,descriptor(RT_NTC_HEAP_START+RT_NTC_TEXTURES+slot));m_Device->CreateShaderResourceView(nullptr,&ntcConstants,descriptor(RT_NTC_HEAP_START+2*RT_NTC_TEXTURES+slot));}
    std::vector<ObjectGpu> data;
    for(UINT i=0;i<scene.GetObjects().size();++i) {
        const auto& object=scene.GetObjects()[i]; UINT meshIndex=m_Acceleration.ObjectMeshIndex(i);if(meshIndex==UINT_MAX)throw std::runtime_error("RT wind deformation is not supported.");auto found=meshes.find(meshIndex);
        if(found==meshes.end()) {
            UINT id=meshIndex; if(id>=RT_MAX_MESHES) throw std::runtime_error("RT mesh table capacity exceeded.");
            found=meshes.emplace(meshIndex,id).first;
            const auto vb=m_Acceleration.VertexView(id);strides[id]=vb.StrideInBytes;const auto ib=m_Acceleration.Indices(id);
            view.Format=DXGI_FORMAT_R32_TYPELESS; view.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW; view.Buffer.NumElements=vb.SizeInBytes/4;
            m_Device->CreateShaderResourceView(m_Acceleration.VertexResource(id),&view,descriptor(id));
            view.Format=ib.format; view.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_NONE; view.Buffer.NumElements=ib.count;
            m_Device->CreateShaderResourceView(ib.resource,&view,descriptor(RT_MAX_MESHES+id));
        }
        const auto& material=object.material; ObjectGpu gpu{};
        const auto matrix=object.transform.GetMatrix();
        XMStoreFloat4x4(&gpu.normal,XMMatrixTranspose(XMMatrixInverse(nullptr,XMLoadFloat4x4(&matrix))));
        gpu.previousWorld=gpu.world=matrix;gpu.color=material.baseColor; gpu.properties=RtProperties(material);
        gpu.emissionGlass={material.emissiveColor.x,material.emissiveColor.y,material.emissiveColor.z,material.glass?1.f:0.f};
        gpu.uvMesh={material.uvScale.x,material.uvScale.y,float(found->second),float((material.albedoTexture?1:0)|(material.normalTexture?2:0)|(material.roughnessTexture?4:0)|(material.metallicTexture?8:0)|((material.characterType<=5?material.characterType:0u)<<4)|(m_Acceleration.NativeCurveMesh(UINT(found->second))?512:0)|(material.emissiveTexture?4096:0)|(material.occlusionTexture?8192:0)|(object.particles?16384:0))};
        gpu.optical=RtOptical(material); // sheer fabric: skin red / green under it; see RtOptical
        {// Non-terrain objects keep their lobes in layerTiling (terrain sets it below): clear coat,
         // coat roughness, sheen roughness, sheen colour (R8G8B8 unorm in float bits). A separate
         // float4 (384-byte objects) measured 4% slower on the 4K benchmark.
         UINT sheen=0;for(int c=0;c<3;++c)sheen|=UINT(std::lround(std::clamp((&material.sheenColor.x)[c],0.f,1.f)*255))<<(8*c);float bits;std::memcpy(&bits,&sheen,4);gpu.layerTiling={std::clamp(material.clearcoat,0.f,1.f),std::clamp(material.clearcoatRoughness,0.f,1.f),std::clamp(material.sheenRoughness,0.f,1.f),bits};}if(RtFaceFrame(material))gpu.layerTiling=RtFaceTiling(material);
        gpu.materialOptions={material.AlphaTested()?1.f:0.f,material.alphaCutoff,material.normalStrength,float(m_Acceleration.Indices(meshIndex).count/3)};
        // Terrain objects bind their layers below; the baked macro map is for raster only.
        // C-9: the height map (parallax occlusion mapping) is the seventh table slot.
        const bool parallax=!material.terrain&&material.heightTexture&&material.heightScale>0;
        // Slots 7..11: coat, sheen, anisotropy, detail and wrinkle maps (16-bit table slots in terrainNormals.yzw, 0xffff = none).
        std::array<std::shared_ptr<const Texture>,12> maps{};if(!material.terrain)maps={material.albedoTexture,material.normalTexture,material.roughnessTexture,material.metallicTexture,material.emissiveTexture,material.occlusionTexture,parallax||RtFaceFrame(material)?material.heightTexture:nullptr,material.coatTexture,material.sheenTexture,material.characterType==0?material.anisotropyTexture:nullptr,material.detailTexture,material.wrinkleTexture};
        // Shared textures get one table slot (and one NTC companion) no matter how many objects use them.
        UINT slots[12];for(auto& slot:slots)slot=RT_NO_TEXTURE;
        for(UINT map=0;map<12;++map)if(maps[map]){
            auto [entry,added]=textureSlots.emplace(maps[map].get(),UINT(textureSlots.size()));slots[map]=entry->second;
            if(!added)continue;
            if(entry->second>=RT_SKY_TEXTURE)throw std::runtime_error("RT scene exceeds "+std::to_string(RT_MAX_TEXTURES)+" unique material textures.");
            maps[map]->EnableComputeRead(context);texture.Format=maps[map]->GetViewFormat();texture.Texture2D.MipLevels=maps[map]->GetMipCount();m_Device->CreateShaderResourceView(maps[map]->GetResource(),&texture,descriptor(2*RT_MAX_MESHES+entry->second));
            // NTC decodes the four PBR maps only; emissive/occlusion use their source texture.
            if(auto* compressed=map<4?maps[map]->Ntc():nullptr){
                const UINT slot=entry->second;
                auto latentDesc=compressed->Latents()->GetDesc();ntcLatent.Texture2DArray.MipLevels=latentDesc.MipLevels;ntcLatent.Texture2DArray.ArraySize=latentDesc.DepthOrArraySize;m_Device->CreateShaderResourceView(compressed->Latents(),&ntcLatent,descriptor(RT_NTC_HEAP_START+slot));
                ntcWeights.Buffer.NumElements=UINT(compressed->Weights()->GetDesc().Width/4);m_Device->CreateShaderResourceView(compressed->Weights(),&ntcWeights,descriptor(RT_NTC_HEAP_START+RT_NTC_TEXTURES+slot));m_Device->CreateShaderResourceView(compressed->Constants(),&ntcConstants,descriptor(RT_NTC_HEAP_START+2*RT_NTC_TEXTURES+slot));++m_NtcTextures;
            }
        }
        gpu.textures={slots[0],slots[1],slots[2],slots[3]};UINT occlusionBits;const float occlusionStrength=std::clamp(material.occlusionStrength,0.f,1.f);std::memcpy(&occlusionBits,&occlusionStrength,4);gpu.textures2={slots[4],slots[5],occlusionBits,slots[6]};{UINT heightBits;const float heightScale=std::clamp(material.heightScale,0.f,.2f);std::memcpy(&heightBits,&heightScale,4);auto pack=[&](UINT a,UINT b){return (a==RT_NO_TEXTURE?65535u:a)|((b==RT_NO_TEXTURE?65535u:b)<<16);};gpu.terrainNormals={heightBits,pack(slots[7]==RT_NO_TEXTURE||!material.coatNormal?slots[7]:slots[7]|32768u,slots[8]),pack(slots[9],slots[10]),pack(slots[11],RT_NO_TEXTURE)};}if(parallax)gpu.uvMesh.w=float(UINT(gpu.uvMesh.w)|65536u);if(const UINT detail=RtDetailBits(material)){gpu.uvMesh.w=float(UINT(gpu.uvMesh.w)|detail);gpu.terrainNormals.w=(gpu.terrainNormals.w&65535u)|RtDetailScale(material);}
        if(material.terrain){
            const auto tableSlot=[&](const std::shared_ptr<const Texture>& map)->UINT{if(!map)return RT_NO_TEXTURE;auto [entry,added]=textureSlots.emplace(map.get(),UINT(textureSlots.size()));if(added){if(entry->second>=RT_SKY_TEXTURE)throw std::runtime_error("RT scene exceeds "+std::to_string(RT_MAX_TEXTURES)+" unique material textures.");map->EnableComputeRead(context);texture.Format=map->GetViewFormat();texture.Texture2D.MipLevels=map->GetMipCount();m_Device->CreateShaderResourceView(map->GetResource(),&texture,descriptor(2*RT_MAX_MESHES+entry->second));}return entry->second;};
            // textures: splat, albedo 0..2; textures2: albedo 3, aspect bits, roughness unorm8 x4, layer count | normal mask<<4 | splat<<8.
            UINT albedo[4],normals[4],roughness=0,info=std::min(material.terrainLayers,4u)|(material.terrainSplat?256u:0u),aspect;std::memcpy(&aspect,&material.terrainAspect,4);
            for(UINT layer=0;layer<4;++layer){albedo[layer]=layer<material.terrainLayers?tableSlot(material.terrainAlbedo[layer]):RT_NO_TEXTURE;normals[layer]=layer<material.terrainLayers?tableSlot(material.terrainNormal[layer]):RT_NO_TEXTURE;if(normals[layer]!=RT_NO_TEXTURE)info|=16u<<layer;roughness|=UINT(std::lround(std::clamp(material.terrainRoughness[layer],0.f,1.f)*255))<<(8*layer);}
            gpu.textures={tableSlot(material.terrainSplat),albedo[0],albedo[1],albedo[2]};gpu.textures2={albedo[3],aspect,roughness,info};gpu.terrainNormals={normals[0],normals[1],normals[2],normals[3]};
            gpu.layerTiling={material.terrainRepeats[0],material.terrainRepeats[1],material.terrainRepeats[2],material.terrainRepeats[3]};gpu.uvMesh.w=float(32768|((material.characterType<=5?material.characterType:0u)<<4));
        }
        for(UINT map=0;map<4;++map)if(maps[map]&&maps[map]->Ntc()){
            const auto& groups=maps[map]->Ntc()->ChannelGroups();if(groups.size()!=1||groups[0].channels<(map<2?3u:1u))throw std::runtime_error("NTC material companion channel group does not match its texture role.");
            float& channel=map==0?gpu.ntcChannels.x:map==1?gpu.ntcChannels.y:map==2?gpu.ntcChannels.z:gpu.ntcChannels.w;channel=float(groups[0].firstChannel+1);
        }
        data.push_back(gpu);
    }
    stage("objects");
    std::vector<UINT> emitters;for(UINT i=0;i<scene.GetObjects().size();++i){auto& object=scene.GetObjects()[i];auto emission=object.material.emissiveColor;if(!object.material.glass&&object.material.windStrength==0&&!object.particles&&(emission.x>0||emission.y>0||emission.z>0))emitters.push_back(i);/* glowing particles are seen, not sampled as lights (free particles have NaN vertices) */}m_EmissiveCount=UINT(emitters.size());if(emitters.empty())emitters.push_back(0);m_EmissiveObjects=Upload(m_Device.Get(),emitters.size()*sizeof(UINT));void* emitterData=nullptr;D3D12_RANGE emitterRead{0,0};Check(m_EmissiveObjects->Map(0,&emitterRead,&emitterData),"RT emissive map failed");std::memcpy(emitterData,emitters.data(),emitters.size()*sizeof(UINT));m_EmissiveObjects->Unmap(0,nullptr);
    std::vector<std::array<UINT,2>> triangles;for(UINT id:emitters)if(m_EmissiveCount)for(UINT primitive=0;primitive<scene.GetObjects()[id].mesh->GetIndexCount()/3;++primitive)triangles.push_back({id,primitive});m_EmissiveTriangleCount=UINT(triangles.size());if(triangles.empty())triangles.push_back({0,0});m_EmissiveTriangles=Upload(m_Device.Get(),triangles.size()*sizeof(triangles[0]));void* triangleData=nullptr;Check(m_EmissiveTriangles->Map(0,&emitterRead,&triangleData),"RTXDI triangle upload failed");std::memcpy(triangleData,triangles.data(),triangles.size()*sizeof(triangles[0]));m_EmissiveTriangles->Unmap(0,nullptr);
    {D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=UINT64(triangles.size())*6*sizeof(XMFLOAT4);desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
     Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(m_EmissiveCache.ReleaseAndGetAddressOf())),"Emissive cache allocation failed");}
    {void* mapping=nullptr;D3D12_RANGE read{0,0};Check(m_MeshStrides->Map(0,&read,&mapping),"RT mesh metadata map failed");std::memcpy(mapping,strides.data(),sizeof(strides));m_MeshStrides->Unmap(0,nullptr);}
    m_ObjectData.resize(data.size()*sizeof(ObjectGpu));std::memcpy(m_ObjectData.data(),data.data(),m_ObjectData.size());m_PreviousTransforms.clear();for(auto& object:scene.GetObjects())m_PreviousTransforms.push_back(object.transform.GetMatrix());
    for(UINT s=0;s<UINT(m_Objects.size());++s){m_Objects[s]=Upload(m_Device.Get(),m_ObjectData.size());D3D12_RANGE none{0,0};Check(m_Objects[s]->Map(0,&none,&m_ObjectMapped[s]),"RT object buffer map failed");std::memcpy(m_ObjectMapped[s],m_ObjectData.data(),m_ObjectData.size());m_ObjectDirty[s].clear();m_ObjectDirtyFlag[s].assign(data.size(),0);}
    // Decal maps join the texture table; Record refreshes the decal transforms every frame.
    m_DecalSlots.clear();for(auto& decal:scene.GetProjectedDecals())for(auto* map:{&decal.albedoTexture,&decal.normalTexture})if(*map&&!m_DecalSlots.count(map->get())){
        auto [entry,added]=textureSlots.emplace(map->get(),UINT(textureSlots.size()));if(added){if(entry->second>=RT_SKY_TEXTURE)throw std::runtime_error("RT scene exceeds "+std::to_string(RT_MAX_TEXTURES)+" unique material textures.");(*map)->EnableComputeRead(context);texture.Format=(*map)->GetViewFormat();texture.Texture2D.MipLevels=(*map)->GetMipCount();m_Device->CreateShaderResourceView((*map)->GetResource(),&texture,descriptor(2*RT_MAX_MESHES+entry->second));}
        m_DecalSlots[map->get()]=entry->second;}
    // Clear coat / sheen materials select the PureRtLobes variant (created on first use).
    m_SceneLobes=false;for(auto& object:scene.GetObjects())m_SceneLobes|=RtLobes(object.material);
    if(m_SceneLobes&&!m_LobesState){OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);ComPtr<ID3DBlob> blob;Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/PureRtLobes.cso").c_str(),&blob),"Clear coat / sheen RT shader missing");D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=m_Root.Get();pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};Check(m_Device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&m_LobesState)),"Clear coat / sheen RT PSO failed");}
    m_Source=&scene; m_HasHistory=false; m_Samples=0; m_PrepareSignature=PrepareSignature(scene);
    stage("done");
}
// After a DLSS evaluation failed (D3D12Dlss turned RR or SR off): release the feature and size the targets for what is left.
void D3D12RtRenderer::RecoverDlss(D3D12CommandContext& context){if(!m_Dlss||!m_Dlss->EvaluateFailed()||!m_Width||!m_Height)return;context.WaitForGpu();try{m_Dlss->DisableGeneration();m_Dlss->FreeSuperResolution();}catch(const std::exception&){}UINT width=m_Width,height=m_Height;m_Width=m_Height=0;Resize(width,height);}
void D3D12RtRenderer::SetDlssOptions(const D3D12Device& device,D3D12CommandContext& context,unsigned quality,unsigned model,unsigned multiplier,bool reconstruction){
 if(m_NativeHair&&m_HairReconstruction&&(quality||multiplier>1))throw std::invalid_argument("Hair reconstruction requires DLSS and frame generation disabled.");if(quality>5||model>2||multiplier<1||multiplier>4)throw std::invalid_argument("Invalid DLSS settings.");if(quality==m_Quality&&model==m_Model&&multiplier==m_Multiplier&&reconstruction==m_Reconstruction)return;
 context.WaitForGpu();if(m_Dlss){m_Dlss->DisableGeneration();m_Dlss->FreeSuperResolution();}m_Quality=quality;m_Model=model;m_Multiplier=multiplier;m_Reconstruction=reconstruction;UINT width=m_Width,height=m_Height;m_Width=m_Height=0;Resize(width,height);
}
void D3D12RtRenderer::SetReStirEnabled(const D3D12Device&,D3D12CommandContext& context,bool enabled){if(m_ReStir==enabled)return;context.WaitForGpu();m_ReStir=enabled;UINT width=m_Width,height=m_Height;m_Width=m_Height=0;m_HasHistory=false;m_Serial=0;if(width&&height)Resize(width,height);}
void D3D12RtRenderer::SetAdvancedGlass(bool enabled,float dispersion){if(!std::isfinite(dispersion)||dispersion<0||dispersion>.05f)throw std::invalid_argument("Glass dispersion must be 0..0.05.");if(m_AdvancedGlass!=enabled||m_GlassDispersion!=dispersion){m_AdvancedGlass=enabled;m_GlassDispersion=dispersion;m_HasHistory=false;m_Samples=0;m_Serial=0;}}
void D3D12RtRenderer::SetAdvancedVolume(bool enabled,float falloff,float noise,float anisotropy,unsigned bounces){if(!std::isfinite(falloff)||!std::isfinite(noise)||!std::isfinite(anisotropy)||falloff<0||falloff>2||noise<0||noise>1||anisotropy<-.9f||anisotropy>.9f||bounces<1||bounces>4)throw std::invalid_argument("Invalid RT participating medium parameters.");if(m_AdvancedVolume!=enabled||m_VolumeHeightFalloff!=falloff||m_VolumeNoise!=noise||m_VolumeAnisotropy!=anisotropy||m_VolumeBounces!=bounces){m_AdvancedVolume=enabled;m_VolumeHeightFalloff=falloff;m_VolumeNoise=noise;m_VolumeAnisotropy=anisotropy;m_VolumeBounces=bounces;m_HasHistory=false;m_Samples=0;m_Serial=0;}}
void D3D12RtRenderer::SetDepthOfField(bool enabled,float focus,float radius){if(!std::isfinite(focus)||!std::isfinite(radius)||focus<.01f||focus>10000||radius<0||radius>1)throw std::invalid_argument("Invalid thin-lens parameters.");/* A focus pull (cutscene camera.focus) moves the focus a little each frame: keep the history unless it jumps. */const bool jump=m_Dof!=enabled||m_LensRadius!=radius||std::abs(m_FocusDistance-focus)>m_FocusDistance*.25f;m_Dof=enabled;m_FocusDistance=focus;m_LensRadius=radius;if(jump){m_HasHistory=false;m_Samples=0;m_Serial=0;}}
void D3D12RtRenderer::SetMotionBlur(D3D12CommandContext& context,bool enabled,float fraction){if(!std::isfinite(fraction)||fraction<0||fraction>1)throw std::invalid_argument("RT shutter fraction must be 0..1.");m_ShutterFraction=fraction;if(m_MotionBlur==enabled)return;context.WaitForGpu();m_MotionBlur=enabled;UINT w=m_Width,h=m_Height;m_Width=m_Height=0;m_HasHistory=false;m_Serial=0;if(w&&h)Resize(w,h);}
void D3D12RtRenderer::SetMegaGeometryEnabled(D3D12CommandContext& context,bool enabled){if(m_MegaGeometry==enabled)return;if(enabled&&!D3D12MegaGeometry::Supported(m_Device.Get()))throw std::runtime_error("MegaGeometry is unsupported by this GPU/driver.");context.WaitForGpu();m_MegaGeometry=enabled;m_Acceleration=D3D12RaytracingScene{};m_Source=nullptr;m_HasHistory=false;m_Serial=0;}
void D3D12RtRenderer::SetNativeHairEnabled(D3D12CommandContext& context,bool enabled){
 if(enabled&&!D3D12Lss::Supported(m_Device.Get()))throw std::runtime_error("Native LSS requires a supported NVIDIA GPU/driver.");
 if(enabled&&m_HairReconstruction&&(m_Quality||m_Multiplier>1))throw std::invalid_argument("Hair reconstruction requires DLSS and frame generation disabled.");
 if(enabled!=m_NativeHair){context.WaitForGpu();m_NativeHair=enabled;m_HasHistory=false;m_Samples=0;UINT w=m_Width,h=m_Height;m_Width=m_Height=0;if(w&&h)Resize(w,h);}
}
void D3D12RtRenderer::SetNtcEnabled(D3D12CommandContext& context,bool enabled){
 if(enabled==m_NtcEnabled)return;context.WaitForGpu();
 // Only the base path carries NTC inference. Create its large PSO on first use
 // so scenes without NTC never pay the driver compile.
 if(enabled&&!m_NtcState){OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);ComPtr<ID3DBlob> blob;Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/PureRtNtc.cso").c_str(),&blob),"NTC RT shader missing");D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=m_Root.Get();pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};Check(m_Device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&m_NtcState)),"NTC RT PSO failed");}
 m_NtcEnabled=enabled;m_NtcFrames=0;m_HasHistory=false;m_Samples=0;m_Serial=0;if(m_Nrc)m_Nrc->Reset();
}
std::array<UINT,4> D3D12RtRenderer::ReadNtcStats(D3D12CommandContext& context){
 if(!m_NtcStats)return {};context.WaitForGpu();auto readback=Upload(m_Device.Get(),16,true);context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={m_NtcStats.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);list->CopyBufferRegion(readback.Get(),0,m_NtcStats.Get(),0,16);std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);});std::array<UINT,4> result{};void* data=nullptr;D3D12_RANGE range{0,16};Check(readback->Map(0,&range,&data),"NTC statistics readback failed");std::memcpy(result.data(),data,16);D3D12_RANGE none{};readback->Unmap(0,&none);return result;
}
void D3D12RtRenderer::SetHairReconstruction(D3D12CommandContext& context,bool enabled){
 if(enabled&&m_NativeHair&&(m_Quality||m_Multiplier>1))throw std::invalid_argument("Hair reconstruction requires DLSS and frame generation disabled.");
 if(enabled==m_HairReconstruction)return;context.WaitForGpu();
 if(enabled&&!m_HairResolveState){wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);ComPtr<ID3DBlob> blob;Check(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/RtHairResolve.cso").c_str(),&blob),"Hair resolve shader missing");D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=m_Root.Get();pso.CS={blob->GetBufferPointer(),blob->GetBufferSize()};Check(m_Device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&m_HairResolveState)),"Hair resolve pipeline failed");}
 m_HairReconstruction=enabled;m_HasHistory=false;m_Samples=0;m_Serial=0;UINT w=m_Width,h=m_Height;m_Width=m_Height=0;if(w&&h)Resize(w,h);
}
void D3D12RtRenderer::SetReStirPtEnabled(D3D12CommandContext& context,bool enabled){if(enabled&&(m_Sharc||m_Nrc||m_SkinRandomWalk))throw std::invalid_argument("Disable NRC, SHaRC and skin random walk before enabling ReSTIR PT.");if(m_ReStirPt==enabled)return;if(enabled&&!m_PtStates[0]){OmmPipelineScope pipelineScope(m_Device.Get(),m_Omm,D3D12Lss::Supported(m_Device.Get()));D3D12_FEATURE_DATA_D3D12_OPTIONS4 native16{};if(FAILED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS4,&native16,sizeof(native16)))||!native16.Native16BitShaderOpsSupported)throw std::runtime_error("ReSTIR PT requires native 16-bit shader operations.");m_PtStates=ComputeStates<4>(m_Device.Get(),m_Root.Get(),{L"PureRtPtInitial.cso",L"PureRtPtTemporal.cso",L"PureRtPtSpatial.cso",L"PureRtPtFinal.cso"},"ReSTIR PT shader missing","ReSTIR PT PSO failed");}context.WaitForGpu();m_ReStirPt=enabled;UINT w=m_Width,h=m_Height;m_Width=m_Height=0;m_HasHistory=false;m_Serial=0;if(w&&h)Resize(w,h);}
void D3D12RtRenderer::SetReGirEnabled(D3D12CommandContext& context,bool enabled){if(m_ReGir==enabled)return;context.WaitForGpu();m_ReGir=enabled;UINT w=m_Width,h=m_Height;m_Width=m_Height=0;m_HasHistory=false;m_Serial=0;if(w&&h)Resize(w,h);}
void D3D12RtRenderer::SetReStirGiEnabled(D3D12CommandContext& context,bool enabled){if(enabled&&(m_Sharc||m_Nrc))throw std::invalid_argument("Disable SHaRC before enabling ReSTIR GI.");if(m_ReStirGi==enabled)return;context.WaitForGpu();m_ReStirGi=enabled;UINT w=m_Width,h=m_Height;m_Width=m_Height=0;m_HasHistory=false;m_Serial=0;if(w&&h)Resize(w,h);}
void D3D12RtRenderer::Resize(UINT width,UINT height) {
 if(!width||!height)throw std::invalid_argument("Invalid RT size.");if(width==m_Width&&height==m_Height)return;if(m_Dlss){m_Dlss->DisableGeneration();m_Dlss->FreeSuperResolution();}
 const bool hairResolve=m_NativeHair&&m_HairReconstruction;if(hairResolve&&(m_Quality||m_Multiplier>1||width>8192||height>8192))throw std::invalid_argument("Hair reconstruction requires DLSS/FG OFF and output dimensions <=8192.");m_InputWidth=width;m_InputHeight=height;m_ActiveQuality=0;if(m_Dlss){m_Dlss->SetRayReconstruction(m_Reconstruction&&m_Quality>0);m_Dlss->Configure(m_Quality,m_Model,width,height,m_InputWidth,m_InputHeight);if(m_Quality&&m_Dlss->SuperResolutionSupported()&&m_Dlss->Reconstructing())m_ActiveQuality=m_Quality;}
 if(hairResolve){m_InputWidth=width*2;m_InputHeight=height*2;}m_GuideRead=m_FilterRead=m_RrRead=false;auto texture=[&](UINT w,UINT h,DXGI_FORMAT format){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=w;desc.Height=h;desc.DepthOrArraySize=1;desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;desc.Format=format;ComPtr<ID3D12Resource> value;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&value)),"RT texture allocation failed.");return value;};
 // Progressive accumulation is FP32: FP16 rounding of 1/N updates biased sparse
 // high-variance input (many-light RIS) about 3% dark after ~768 frames.
 m_Output=texture(width,height,m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM);m_History=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R32G32B32A32_FLOAT);
 m_Radiance=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R16G16B16A16_FLOAT);m_Depth=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R32_FLOAT);m_Motion=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R16G16_FLOAT);m_NormalId=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R16G16B16A16_FLOAT);m_Filtered=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R16G16B16A16_FLOAT);m_Upscaled.Reset();if(m_ActiveQuality||hairResolve)m_Upscaled=texture(width,height,DXGI_FORMAT_R16G16B16A16_FLOAT);
 auto descriptor=[&](unsigned i,ID3D12Resource* resource,DXGI_FORMAT format){auto handle=m_Heap->GetCPUDescriptorHandleForHeapStart();handle.ptr+=(RT_SRV_COUNT+i)*SIZE_T(m_Stride);D3D12_UNORDERED_ACCESS_VIEW_DESC view{};view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;view.Format=format;m_Device->CreateUnorderedAccessView(resource,nullptr,&view,handle);};
 descriptor(0,m_Output.Get(),m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM);descriptor(1,m_History.Get(),DXGI_FORMAT_R32G32B32A32_FLOAT);descriptor(2,m_Radiance.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(3,m_Depth.Get(),DXGI_FORMAT_R32_FLOAT);descriptor(4,m_Motion.Get(),DXGI_FORMAT_R16G16_FLOAT);descriptor(5,m_Upscaled.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(6,m_NormalId.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(7,m_Filtered.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);
 for(unsigned i=0;i<4;++i){auto format=i==3?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R16G16B16A16_FLOAT;m_RrGuides[i]=texture(m_InputWidth,m_InputHeight,format);descriptor(8+i,m_RrGuides[i].Get(),format);}
 auto structured=[&](UINT index,UINT count,UINT stride){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=UINT64(count)*stride;desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;ComPtr<ID3D12Resource> resource;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&resource)),("RTXDI buffer allocation failed: slot "+std::to_string(index)+", "+std::to_string(desc.Width>>20)+" MB").c_str());D3D12_UNORDERED_ACCESS_VIEW_DESC view{};view.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;view.Buffer.NumElements=count;view.Buffer.StructureByteStride=stride;auto handle=m_Heap->GetCPUDescriptorHandleForHeapStart();handle.ptr+=(RT_SRV_COUNT+index)*SIZE_T(m_Stride);m_Device->CreateUnorderedAccessView(resource.Get(),nullptr,&view,handle);return resource;};
 m_DiReservoirs=structured(12,m_ReStir?2*((m_InputWidth+15)/16)*((m_InputHeight+15)/16)*256:1,24);m_DiSurfaces=structured(13,(m_ReStir||m_ReStirGi||m_ReStirPt)?2*m_InputWidth*m_InputHeight:1,96);
 m_GiReservoirs=structured(14,m_ReStirGi?3*((m_InputWidth+15)/16)*((m_InputHeight+15)/16)*256:1,32);
 for(unsigned i=0;i<6;++i){UINT w=std::max(1u,(width+((1u<<(i+1))-1))>>(i+1)),h=std::max(1u,(height+((1u<<(i+1))-1))>>(i+1));m_BloomLevels[i]=texture(w,h,DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(15+i,m_BloomLevels[i].Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);}
 for(unsigned i=0;i<6;++i){auto format=i==2?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R16G16B16A16_FLOAT;m_NrdTextures[i]=texture((m_UseNrd||m_ReStirPt)?m_InputWidth:1,(m_UseNrd||m_ReStirPt)?m_InputHeight:1,format);descriptor(21+i,m_NrdTextures[i].Get(),format);}if(m_Nrd)m_Nrd->Resize(m_InputWidth,m_InputHeight);
 for(unsigned i=0;i<11;++i){m_DiTextures[i]=texture(m_UseNrd?m_InputWidth:1,m_UseNrd?m_InputHeight:1,DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(36+i,m_DiTextures[i].Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);}
 m_MotionBlurImage=texture(m_MotionBlur?width:1,m_MotionBlur?height:1,DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(29,m_MotionBlurImage.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);
 m_VolumeHistory=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(30,m_VolumeHistory.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);
 m_GiWeights=texture(m_ReStirGi?m_InputWidth:1,m_ReStirGi?m_InputHeight:1,DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(31,m_GiWeights.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);
 m_NrcFactors=texture(m_InputWidth,m_InputHeight,DXGI_FORMAT_R16G16B16A16_FLOAT);descriptor(32,m_NrcFactors.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT);
 if(m_Nrc)m_Nrc->Configure(m_InputWidth,m_InputHeight,8,m_NrcBounds,m_NrcIterations);
 m_PtReservoirs=structured(28,m_ReStirPt?4*((m_InputWidth+15)/16)*((m_InputHeight+15)/16)*256:1,64);
 // Retain canonical path identities independently of spatial reservoir moves.
 // Use up to eight history frames; reduce the ring at large input resolutions.
 const UINT64 pathBytes=UINT64(m_InputWidth)*m_InputHeight*160;
 m_PtMotionRing=UINT(std::max(UINT64(2),std::min(UINT64(9),(512ull*1024*1024)/std::max(UINT64(1),pathBytes))));
 m_PtMotionPaths=structured(33,m_ReStirPt?m_PtMotionRing*m_InputWidth*m_InputHeight:1,160);
 m_PtRcPrevious=structured(34,m_ReStirPt?4*((m_InputWidth+15)/16)*((m_InputHeight+15)/16)*256:1,16);
 m_ReGirRis=structured(27,m_ReGir?RT_REGIR_SLOTS:1,8);m_NtcStats=structured(35,1,16);
 m_NtcStatsZero=Upload(m_Device.Get(),16);void* ntcZero=nullptr;D3D12_RANGE ntcEmpty{};Check(m_NtcStatsZero->Map(0,&ntcEmpty,&ntcZero),"NTC statistics zero upload failed");std::memset(ntcZero,0,16);m_NtcStatsZero->Unmap(0,nullptr);
 m_Width=width;m_Height=height;m_HasHistory=false;m_Samples=0;
}
void D3D12RtRenderer::TagGeneration(ID3D12GraphicsCommandList* list,ID3D12Resource* back,bool aspect,ID3D12Resource* hudless,ID3D12Resource* ui){if(m_Dlss&&m_Depth&&m_Motion)m_Dlss->TagGeneration(list,back,m_Depth.Get(),m_Motion.Get(),m_InputWidth,m_InputHeight,m_Width,m_Height,m_Multiplier,aspect,hudless,ui);}
void D3D12RtRenderer::Complete(UINT slot) {
    if(!m_Pending[slot]) return; void* pointer=nullptr; D3D12_RANGE range{0,RtTimingMarks*sizeof(UINT64)};
    Check(m_Times[slot]->Map(0,&range,&pointer),"RT timestamp map failed.");
    const auto* ticks=static_cast<UINT64*>(pointer); m_GpuMilliseconds=double(ticks[RtTimingMarks-1]-ticks[0])*1000/double(m_Frequency);
    for(UINT i=0;i+1<RtTimingMarks;++i)m_PassMilliseconds[i]=ticks[i+1]>=ticks[i]?double(ticks[i+1]-ticks[i])*1000/double(m_Frequency):0;
    D3D12_RANGE none{0,0}; m_Times[slot]->Unmap(0,&none); m_Pending[slot]=false;
}
void D3D12RtRenderer::SetPathOptions(bool gi,unsigned bounces,bool denoise){if(bounces<1||bounces>8)throw std::invalid_argument("RT path depth must be 1..8.");if(m_DiffuseGi!=gi||m_Bounces!=bounces||m_Denoise!=denoise){m_DiffuseGi=gi;m_Bounces=bounces;m_Denoise=denoise;m_HasHistory=false;m_Samples=0;m_Serial=0;}}
void D3D12RtRenderer::SetFog(bool enabled,float density,float start){
 if(!std::isfinite(density)||!std::isfinite(start)||density<0||density>1||start<0||start>10000)throw std::invalid_argument("Invalid RT fog parameters.");
 if(m_Fog!=enabled||m_FogDensity!=density||m_FogStart!=start){m_Fog=enabled;m_FogDensity=density;m_FogStart=start;m_HasHistory=false;m_Samples=0;m_Serial=0;}
}
void D3D12RtRenderer::SetBloom(bool enabled,float strength){if(!std::isfinite(strength)||strength<0||strength>2)throw std::invalid_argument("RT bloom strength must be 0..2.");m_Bloom=enabled;m_BloomStrength=strength;}
void D3D12RtRenderer::SetAutoExposure(bool enabled,float speed){if(!std::isfinite(speed)||speed<.1f||speed>10)throw std::invalid_argument("RT auto exposure speed must be 0.1..10.");if(enabled&&!m_AutoExposure)m_ExposureReset=true;m_AutoExposure=enabled;m_AutoExposureSpeed=speed;}
void D3D12RtRenderer::SetLocalExposure(bool enabled,float strength){if(!std::isfinite(strength)||strength<0||strength>1)throw std::invalid_argument("RT local exposure strength must be 0..1.");m_LocalExposure=enabled;m_LocalExposureStrength=strength;}
void D3D12RtRenderer::SetColorGrading(bool enabled,float saturation,float contrast,float temperature){
    if(!std::isfinite(saturation)||saturation<0||saturation>2||!std::isfinite(contrast)||contrast<.5f||contrast>2||!std::isfinite(temperature)||temperature<-1||temperature>1)throw std::invalid_argument("RT grading: saturation 0..2, contrast 0.5..2, temperature -1..1.");
    m_ColorGrading=enabled;m_Saturation=saturation;m_Contrast=contrast;m_Temperature=temperature;}
bool D3D12RtRenderer::NeedsPrepare(const Scene& scene)const{
    if(!m_Acceleration.CanUpdate(scene,true,m_MegaGeometry,m_Omm,m_OmmLevel,m_NativeHair))return true;
    if(PrepareSignature(scene)!=m_PrepareSignature)return true;
    for(auto& decal:scene.GetProjectedDecals())for(auto* map:{&decal.albedoTexture,&decal.normalTexture})if(*map&&!m_DecalSlots.count(map->get()))return true;
    return false;}
void D3D12RtRenderer::SetHdr(bool enabled,float paperWhite,float peak){
    if(!std::isfinite(paperWhite)||!std::isfinite(peak)||paperWhite<80||paperWhite>500||peak<400||peak>10000||peak<paperWhite)throw std::invalid_argument("RT HDR: paper white 80..500 nits, peak 400..10000 nits (>= paper white).");
    m_HdrPaperWhite=paperWhite;m_HdrPeak=peak;if(enabled==m_Hdr)return;m_Hdr=enabled;UINT w=m_Width,h=m_Height;m_Width=m_Height=0;m_HasHistory=false;m_Serial=0;if(w&&h)Resize(w,h);}
void D3D12RtRenderer::SetAtmosphere(const AtmosphereSettings& settings){
    ValidateAtmosphere(settings);if(settings==m_AtmosphereSettings)return;
    const bool toggled=settings.enabled!=m_AtmosphereSettings.enabled;m_AtmosphereSettings=settings;m_Atmosphere=ComputeAtmosphere(settings);++m_AtmosphereUpdates;
    EnsureSkySize(nullptr);m_CloudLut=CloudyAtmosphere()?CloudySkyLut(m_Atmosphere,m_Cinema.volumetricClouds?0.f:settings.clouds,m_SkyWidth,m_SkyHeight):std::vector<XMFLOAT4>{};
    m_Samples=0;if(toggled){m_HasHistory=false;m_Serial=0;}}
void D3D12RtRenderer::SetAtmosphere(D3D12CommandContext& context,const AtmosphereSettings& settings){
    ValidateAtmosphere(settings);if(settings==m_AtmosphereSettings)return;
    const auto previous=m_AtmosphereSettings;m_AtmosphereSettings=settings;EnsureSkySize(&context);m_AtmosphereSettings=previous;SetAtmosphere(settings);}
// HDRI or clouds use a 1024x512 sky texture; the plain atmosphere LUT is 128x64.
void D3D12RtRenderer::EnsureSkySize(D3D12CommandContext* context){
    const bool large=HdriActive()||CloudyAtmosphere();const UINT width=large?1024u:AtmosphereState::LutWidth,height=large?512u:AtmosphereState::LutHeight;
    if(width==m_SkyWidth&&height==m_SkyHeight)return;
    // Keep the current texture when only the night asks for the large one (the Milky Way is smooth; stars are drawn per pixel).
    const bool required=HdriActive()||(m_AtmosphereSettings.enabled&&m_AtmosphereSettings.clouds>0&&!m_Cinema.volumetricClouds);
    if(!context&&(!large||!required))return; // keep the large texture; the LUT is resized on upload
    if(!context)throw std::logic_error("RT sky clouds/HDRI change the sky texture size: use SetAtmosphere(context, settings) / SetHdri.");
    context->WaitForGpu();CreateSkyResources(width,height);}
void D3D12RtRenderer::CreateSkyResources(UINT width,UINT height){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=height;desc.DepthOrArraySize=desc.MipLevels=1;desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.SampleDesc.Count=1;
    ComPtr<ID3D12Resource> texture;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&texture)),"RT sky texture allocation failed");
    std::array<ComPtr<ID3D12Resource>,2> uploads;for(auto& upload:uploads)upload=Upload(m_Device.Get(),size_t(width)*height*sizeof(XMFLOAT4));
    m_SkyTexture=texture;m_SkyLut=uploads;m_SkyTextureState=D3D12_RESOURCE_STATE_COMMON;m_SkyWidth=width;m_SkyHeight=height;m_SkyTextureVersion=0;
    D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;view.Texture2D.MipLevels=1;
    auto handle=m_Heap->GetCPUDescriptorHandleForHeapStart();handle.ptr+=SIZE_T(2*RT_MAX_MESHES+RT_SKY_TEXTURE)*m_Stride;m_Device->CreateShaderResourceView(m_SkyTexture.Get(),&view,handle);
}
void D3D12RtRenderer::SetHdri(D3D12CommandContext& context,std::shared_ptr<const HdrImage> image,float intensity,float rotation){
    if(!std::isfinite(intensity)||intensity<0||intensity>10||!std::isfinite(rotation)||rotation<0||rotation>360)throw std::invalid_argument("RT HDRI intensity must be 0..10 and rotation 0..360.");
    if(image==m_Hdri&&intensity==m_HdriIntensity&&rotation==m_HdriRotation)return;
    std::vector<XMFLOAT4> lut;if(image)lut=HdriSkyLut(*image,1024,512,intensity,rotation);
    context.WaitForGpu();m_Hdri=std::move(image);m_HdriIntensity=intensity;m_HdriRotation=rotation;m_HdriLut=std::move(lut);EnsureSkySize(&context);
    if(CloudyAtmosphere())m_CloudLut=CloudySkyLut(m_Atmosphere,m_Cinema.volumetricClouds?0.f:m_AtmosphereSettings.clouds,m_SkyWidth,m_SkyHeight);
    ++m_AtmosphereUpdates;m_Samples=0;m_HasHistory=false;m_Serial=0;
}
void D3D12RtRenderer::SetExposureEV(float ev) { if(!std::isfinite(ev)) throw std::invalid_argument("RT exposure must be finite."); m_ExposureEV=std::clamp(ev,-5.f,5.f); }
void D3D12RtRenderer::Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,const Scene& scene,const XMFLOAT4X4& vp,const XMFLOAT3& eye,UINT slot) {
    if(&scene!=m_Source || !m_Output) throw std::runtime_error("RT scene/size has not been prepared.");
    // Fluid simulation and its volume resample run first, on this list (Flow binds its own heaps).
    if(m_FluidPrepass)m_FluidPrepass(list);
    m_LastRecordedSlot=slot;auto mark=[&](UINT index){list->EndQuery(m_Queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,slot*RtTimingMarks+index);};mark(0);
    // Cluster LOD cuts use the render height and the projection's vertical scale.
    {const float p11=std::sqrt(vp._12*vp._12+vp._22*vp._22+vp._32*vp._32);m_PixelsPerMetre=.5f*float(m_InputHeight?m_InputHeight:m_Height)*p11;m_Acceleration.SetView(eye,m_PixelsPerMetre);}
    m_ToonOutline=false;for(const auto& candidate:scene.GetObjects())if(candidate.material.characterType==4&&candidate.material.outline>0){m_ToonOutline=true;break;}
    bool objectsChanged=m_Acceleration.Update(list,scene,slot,m_WindTime,m_WindEnabled);if(objectsChanged)m_Samples=0;
    // Incremental object constants: unchanged objects (same matrix, settled previous matrix,
    // same material) are skipped; changed ones are queued for every frame slot's buffer.
    // Chunks run on the thread pool; each collects its own changed indices.
    auto* objects=reinterpret_cast<ObjectGpu*>(m_ObjectData.data());const UINT ntcFlags=(m_NtcEnabled?1024:0)|(m_NtcDiagnostics?2048:0);
    constexpr size_t objectChunk=4096;std::vector<std::vector<UINT>> changedChunks((scene.GetObjects().size()+objectChunk-1)/objectChunk);std::vector<unsigned char> materialChunks(changedChunks.size(),0);
    ParallelChunks(scene.GetObjects().size(),objectChunk,[&](size_t begin,size_t end,size_t chunk){
    for(size_t i=begin;i<end;++i){
        const auto& source=scene.GetObjects()[i];const auto matrix=source.transform.GetMatrix();auto& object=objects[i];
        const auto& material=source.material;const XMFLOAT4 optical=RtOptical(material);
        const float flags=float((UINT(object.uvMesh.w)&(15|4096|8192|16384|32768|65536))|ntcFlags|((material.characterType<=5?material.characterType:0u)<<4)|(m_Acceleration.NativeCurveMesh(UINT(object.uvMesh.z))?512:0)|RtDetailBits(material));
        const XMFLOAT4 properties=RtProperties(material);
        const bool materialChanged=std::memcmp(&object.optical,&optical,sizeof(XMFLOAT4))||object.uvMesh.w!=flags||std::memcmp(&object.color,&material.baseColor,sizeof(XMFLOAT4))||std::memcmp(&object.properties,&properties,sizeof(XMFLOAT4));
        const bool faceMoved=RtFaceFrame(material)&&[&]{const auto tiling=RtFaceTiling(material);return std::memcmp(&object.layerTiling,&tiling,sizeof(tiling))!=0;}();
        const bool moved=std::memcmp(&matrix,&m_PreviousTransforms[i],sizeof(matrix))!=0;
        const XMFLOAT4X4& previous=m_HasHistory?m_PreviousTransforms[i]:matrix;
        if(!materialChanged&&!faceMoved&&!moved&&!std::memcmp(&object.previousWorld,&previous,sizeof(previous)))continue;
        if(materialChanged){materialChunks[chunk]=1;object.optical=optical;object.uvMesh.w=flags;if(RtDetailBits(material))object.terrainNormals.w=(object.terrainNormals.w&65535u)|RtDetailScale(material);object.color=material.baseColor;object.properties=properties;}if(faceMoved){materialChunks[chunk]=1;object.layerTiling=RtFaceTiling(material);}
        if(moved||std::memcmp(&object.world,&matrix,sizeof(matrix))){XMStoreFloat4x4(&object.normal,XMMatrixTranspose(XMMatrixInverse(nullptr,XMLoadFloat4x4(&matrix))));object.world=matrix;}
        object.previousWorld=previous;m_PreviousTransforms[i]=matrix;changedChunks[chunk].push_back(UINT(i));
    }});
    bool materialsChanged=false;for(size_t c=0;c<changedChunks.size();++c){materialsChanged|=materialChunks[c]!=0;
        for(UINT i:changedChunks[c])for(UINT s=0;s<UINT(m_Objects.size());++s)if(!m_ObjectDirtyFlag[s][i]){m_ObjectDirtyFlag[s][i]=1;m_ObjectDirty[s].push_back(i);}}
    if(materialsChanged){objectsChanged=true;m_HasHistory=false;m_Samples=0;}
    for(UINT i:m_ObjectDirty[slot]){std::memcpy(static_cast<unsigned char*>(m_ObjectMapped[slot])+SIZE_T(i)*sizeof(ObjectGpu),objects+i,sizeof(ObjectGpu));m_ObjectDirtyFlag[slot][i]=0;}
    m_ObjectDirty[slot].clear();
    FrameGpu frame{}; XMStoreFloat4x4(&frame.inverse,XMMatrixInverse(nullptr,XMLoadFloat4x4(&vp)));
    const bool rr=m_Dlss&&m_Dlss->RayReconstructionActive();
    // Only native rendering builds the progressive average below. SR disables it,
    // so a stationary SR camera must keep NRD instead of switching to raw samples.
    const bool settled=!m_ActiveQuality&&m_Accumulate&&m_Samples>=16&&std::memcmp(&vp,&m_LastVp,sizeof(vp))==0;const bool nrd=m_UseNrd&&!rr&&!settled;const bool filter=m_Denoise&&!rr&&!nrd;
    frame.skinOptions={m_SkinRandomWalk?1.f:0.f,m_SkinMeanFreePath,m_SkinAnisotropy,float(m_SkinSteps)};frame.lightingOptions={float(m_EmissiveCount),float(m_TextureFilter),m_Character?1.f:0.f,m_Ctf?1.f:0.f};frame.pathOptions={m_DiffuseGi?1.f:0.f,float(m_Bounces),(filter||nrd)?1.f:0.f,rr?1.f:0.f};frame.eye={eye.x,eye.y,eye.z,1}; frame.counts.x=float(scene.GetLights().size());
    frame.counts.y=std::exp2(m_Cinema.camera&&!m_AutoExposure?std::clamp(m_ExposureEV+m_Cinema.CameraEv(),-14.f,14.f):m_ExposureEV);frame.counts.z=float(m_Width);frame.counts.w=float(m_Height);frame.current=vp;frame.previous=m_HasHistory?m_LastVp:vp;frame.previousEye={m_HasHistory?m_PreviousEye.x:eye.x,m_HasHistory?m_PreviousEye.y:eye.y,m_HasHistory?m_PreviousEye.z:eye.z,1};
    auto halton=[](UINT n,UINT base){float result=0,f=1;while(n){f/=base;result+=f*(n%base);n/=base;}return result;};bool guides=bool(m_Depth);const UINT jitterIndex=UINT(m_Serial%64)+1;
    // Streamline accepts one set of constants per presented frame. Resolve only the final, pixel-integrated image.
    const bool resolveDlss=m_ActiveQuality&&!cinemaGuides&&(!m_OfflineFrame||cinemaResolve);
    frame.jitter={halton(jitterIndex,2)-.5f,halton(jitterIndex,3)-.5f,(resolveDlss||(m_NativeHair&&m_HairReconstruction))?1.f:0.f,cinemaGuides?2.f:guides?1.f:0.f};bool reset=!m_HasHistory||XMVectorGetX(XMVector3Length(XMLoadFloat3(&eye)-XMLoadFloat3(&m_PreviousEye)))>3;
    if(scene.GetLights().size()>RT_MAX_LIGHTS)throw std::runtime_error("RT scene exceeds 16384 local lights.");
    // Light grid above RT_FULL_LIGHT_LOOP lights (RtSceneLimits.h): every point then only considers the lights that can reach it.
    const bool lightGrid=m_LightGridEnabled&&scene.GetLights().size()>RT_FULL_LIGHT_LOOP;m_LightGridActive=lightGrid;
    std::vector<LightGpu> lights(scene.GetLights().size());
    for(UINT i=0;i<scene.GetLights().size();++i) {
        const auto& l=scene.GetLights()[i]; auto& gpu=lights[i];
        gpu.positionRange={l.position.x,l.position.y,l.position.z,l.range}; gpu.colorIntensity={l.color.x,l.color.y,l.color.z,l.enabled?l.intensity:0};
        XMFLOAT3 direction; XMStoreFloat3(&direction,XMVector3Normalize(XMLoadFloat3(&l.direction)));
        gpu.directionInner={direction.x,direction.y,direction.z,std::cos(XMConvertToRadians(l.innerAngle))};
        gpu.options={l.type==LightType::Spot?1.f:0.f,std::cos(XMConvertToRadians(l.outerAngle)),l.castsShadow?1.f:0.f,0};
    }
    const auto* packed=reinterpret_cast<const XMFLOAT4*>(lights.data());std::vector<XMFLOAT4> currentLights(packed,packed+lights.size()*4);
    const bool lightsChanged=currentLights.size()!=m_LastLights.size()||(!currentLights.empty()&&std::memcmp(currentLights.data(),m_LastLights.data(),currentLights.size()*sizeof(XMFLOAT4))!=0);
    if(lightsChanged)reset=true;
    if(m_OfflineFrame&&resolveDlss){frame.jitter.x=frame.jitter.y=0;}
    if(!m_Accumulate || !m_HasHistory || std::memcmp(&vp,&m_LastVp,sizeof(vp)) || lightsChanged) m_Samples=0;
    {
        // Previous-frame lights padded with current ones: temporal lookups index by the
        // current count and must never read past the buffer when lights were added.
        std::vector<XMFLOAT4> previousLights=m_HasHistory?m_LastLights:currentLights;
        if(previousLights.size()<currentLights.size())previousLights.insert(previousLights.end(),currentLights.begin()+previousLights.size(),currentLights.end());
        auto upload=[&](ID3D12Resource* buffer,const std::vector<XMFLOAT4>& values){if(values.empty())return;void* mapped=nullptr;D3D12_RANGE none{0,0};Check(buffer->Map(0,&none,&mapped),"RT light upload failed");std::memcpy(mapped,values.data(),std::min<size_t>(values.size(),size_t(RT_MAX_LIGHTS)*4)*sizeof(XMFLOAT4));buffer->Unmap(0,nullptr);};
        upload(m_LightBuffers[slot].Get(),currentLights);upload(m_PreviousLightBuffers[slot].Get(),previousLights);
    }
    frame.diOptions={m_ReStir?1.f:0.f,reset?0.f:1.f,float(m_Serial%2),float(m_EmissiveTriangleCount)};
    frame.cameraForward={vp._14,vp._24,vp._34,0};frame.nrdOptions={nrd?1.f:0.f,nrd&&m_DiDenoise?1.f:0.f,0,reset?1.f:0.f};frame.regirOptions={m_ReGir?1.f:0.f,lightGrid?1.f:0.f,0,0};frame.ptOptions={m_ReStirPt&&m_DiffuseGi&&m_Bounces>1?1.f:0.f,objectsChanged?1.f:0.f,m_GiPtTemporal?1.f:0.f,float(m_Serial%m_PtMotionRing+16*m_PtMotionRing)};
    frame.lensOptions={m_FocusDistance,m_Dof?(m_Cinema.camera?m_Cinema.ApertureRadius():m_LensRadius):0.f,0,0};frame.motionOptions={m_MotionBlur?(m_Cinema.camera?std::min(1.f,m_Cinema.shutterSpeed*60):m_ShutterFraction):0.f,64,0,0};
    frame.fogOptions={m_Fog?m_FogDensity:0.f,m_FogStart,.9f,m_AdvancedVolume?m_VolumeAnisotropy:0.f};frame.glassOptions={m_AdvancedGlass?1.f:0.f,m_AdvancedGlass?m_GlassDispersion:0.f,0,0};frame.volumeOptions={m_AdvancedVolume?float(m_VolumeBounces):0.f,m_VolumeHeightFalloff,m_VolumeNoise,.15f};if(nrd&&m_Samples)frame.nrdOptions.z=float(m_Samples)/float(m_Samples+1);
    frame.postOptions={m_Bloom?m_BloomStrength:0.f,1.f,.5f,m_AutoExposure?1.f:0.f};
    frame.fluidOptions={m_FluidVolume?1.f:0.f,m_FluidCellSize,m_FluidEmission,.6f};frame.toonOptions={m_ToonOutline&&m_Character?1.f:0.f,m_PixelsPerMetre,0,0};
    {const auto now=std::chrono::steady_clock::now();const float dt=m_LastExposureTime.time_since_epoch().count()?std::clamp(std::chrono::duration<float>(now-m_LastExposureTime).count(),0.f,.25f):0.f;m_LastExposureTime=now;
     frame.exposureOptions={m_AutoExposureSpeed,dt,m_ExposureEV,m_ExposureReset?1.f:0.f};if(m_AutoExposure)m_ExposureReset=false;}
    frame.gradeOptions={m_Saturation,m_Contrast,m_Temperature,m_ColorGrading?1.f:0.f};
    frame.hdrOptions={m_Hdr?1.f:0.f,m_HdrPaperWhite/80,m_HdrPeak/m_HdrPaperWhite,m_LocalExposure?m_LocalExposureStrength:0.f};
    {// Cinema (Cinema.h, RtCinema.hlsli / RtLook.hlsli). Grain grows with ISO in camera mode (ISO 100 = the set grain).
     const auto& c=m_Cinema;const auto lens=LensOf(c.lens);const float grain=std::clamp(c.filmGrain*(c.camera?std::max(1.f,1+std::log2(c.iso/100)*.35f):1.f),0.f,1.f);
     frame.cinemaLook={float(c.look),float(c.film),c.filmStrength,grain};frame.cinemaLens={lens.vignette,lens.distortion,lens.aberration,m_WindTime};
     frame.cinemaFlare={lens.ghosts*c.lensFlare,lens.streak*c.lensFlare,lens.warmth,c.camera?c.aperture:2.8f};frame.cinemaBokeh={float(c.apertureBlades),.3f,lens.catEye,lens.squeeze};
     const float coverage=c.volumetricClouds&&m_AtmosphereSettings.enabled?m_AtmosphereSettings.clouds:0.f;
     frame.cloudOptions={coverage,c.cloudDensity,c.cloudShadow,m_WindTime*c.cloudWind};frame.cloudLayer={m_WindTime*c.cloudWind*.35f,m_WindTime,1500,1800};}
    {const bool hdri=HdriActive(),sky=m_AtmosphereSettings.enabled||hdri;const auto& a=m_Atmosphere;const bool sun=m_AtmosphereSettings.enabled&&(a.sunIrradiance.x+a.sunIrradiance.y+a.sunIrradiance.z)>0;
     frame.sunDirection={a.sunDirection.x,a.sunDirection.y,a.sunDirection.z,a.sunCosine};frame.sunIrradiance={a.sunIrradiance.x,a.sunIrradiance.y,a.sunIrradiance.z,sun?1.f:0.f};frame.skyOptions={sky?1.f:0.f,float(m_SkyWidth),float(m_SkyHeight),0};{const float night=m_AtmosphereSettings.enabled?a.night:0.f;frame.nightOptions={night,night*a.stars,a.starAngle,0};}{const auto& w=m_Weather;frame.weatherOptions={w.wetness,w.snowCover,w.rain,w.time};frame.weatherFall={w.rain,w.snow,w.puddles,0};frame.weatherLight={w.light.x,w.light.y,w.light.z,0};frame.weatherLightning=w.lightning;}
     // Stains and the visible water (physics SurfaceEffects, shared through the scene).
     if(const auto* fx=scene.GetSurfaceEffects()){frame.waterOptions={fx->waterHeight,fx->water?1.f:0.f,fx->time,fx->waves};frame.waterArea=fx->waterArea;for(unsigned r=0;r<16;++r)frame.waterRipples[r]=fx->ripples[r];
      frame.stainOptions={float(fx->stainCount),fx->time,0,0};for(unsigned s=0;s<fx->stainCount;++s){frame.stains[s]=fx->stains[s].centerRadius;frame.stainColors[s]=fx->stains[s].colorTime;}}
     else{frame.waterOptions={0,0,0,0};frame.stainOptions={0,0,0,0};}
     // Projected decals (skyOptions.w = count). Decals whose maps were not prepared draw untextured.
     {std::array<DecalGpu,RT_MAX_DECALS> decals{};UINT count=0;const auto slotOf=[&](const std::shared_ptr<const Texture>& map){auto found=map?m_DecalSlots.find(map.get()):m_DecalSlots.end();return found==m_DecalSlots.end()?RT_NO_TEXTURE:found->second;};
      for(auto& source:scene.GetProjectedDecals()){if(count>=RT_MAX_DECALS)break;const auto world=XMLoadFloat4x4(&source.world);XMVECTOR determinant;const auto inverse=XMMatrixInverse(&determinant,world);if(std::abs(XMVectorGetX(determinant))<1e-12f)continue;
       XMFLOAT4X4 m;XMStoreFloat4x4(&m,XMMatrixTranspose(inverse));auto& d=decals[count++];d.rows[0]={m._11,m._12,m._13,m._14};d.rows[1]={m._21,m._22,m._23,m._24};d.rows[2]={m._31,m._32,m._33,m._34};
       d.color=source.color;d.material={source.roughness,source.metallic,source.normalStrength,std::clamp(source.fade,.001f,.5f)};d.textures={slotOf(source.albedoTexture),slotOf(source.normalTexture),0,0};
       XMStoreFloat4(&d.axisU,XMVector3Normalize(world.r[0]));XMStoreFloat4(&d.axisV,XMVector3Normalize(world.r[2]));}
      frame.skyOptions.w=float(count);void* mapped=nullptr;D3D12_RANGE nothing{0,0};Check(m_DecalBuffers[slot]->Map(0,&nothing,&mapped),"RT decal map failed.");std::memcpy(mapped,decals.data(),sizeof(DecalGpu)*std::max(count,1u));m_DecalBuffers[slot]->Unmap(0,nullptr);}
     // The LUT texture (material table slot RT_SKY_TEXTURE) is refreshed from this slot's upload copy when the sky changes.
     if(m_SkyTextureVersion!=m_AtmosphereUpdates+1){void* lut=nullptr;D3D12_RANGE nothing{0,0};Check(m_SkyLut[slot]->Map(0,&nothing,&lut),"RT sky LUT map failed.");const std::vector<XMFLOAT4>* data=&a.lut;if(hdri)data=&m_HdriLut;else if(CloudyAtmosphere())data=&m_CloudLut;else if(m_SkyWidth!=AtmosphereState::LutWidth||m_SkyHeight!=AtmosphereState::LutHeight){m_SkyUpload=ResizeSkyLut(a.lut,AtmosphereState::LutWidth,AtmosphereState::LutHeight,m_SkyWidth,m_SkyHeight);data=&m_SkyUpload;}std::memcpy(lut,data->data(),size_t(m_SkyWidth)*m_SkyHeight*sizeof(XMFLOAT4));m_SkyLut[slot]->Unmap(0,nullptr);
      D3D12_RESOURCE_BARRIER toCopy{};toCopy.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;toCopy.Transition={m_SkyTexture.Get(),0,m_SkyTextureState,D3D12_RESOURCE_STATE_COPY_DEST};if(m_SkyTextureState!=D3D12_RESOURCE_STATE_COPY_DEST)list->ResourceBarrier(1,&toCopy);
      D3D12_TEXTURE_COPY_LOCATION destination{};destination.pResource=m_SkyTexture.Get();destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;D3D12_TEXTURE_COPY_LOCATION source{};source.pResource=m_SkyLut[slot].Get();source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;source.PlacedFootprint.Footprint={DXGI_FORMAT_R32G32B32A32_FLOAT,m_SkyWidth,m_SkyHeight,1,m_SkyWidth*16};
      list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);D3D12_RESOURCE_BARRIER toRead=toCopy;toRead.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_DEST;toRead.Transition.StateAfter=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;list->ResourceBarrier(1,&toRead);m_SkyTextureState=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;m_SkyTextureVersion=m_AtmosphereUpdates+1;}}
    frame.giOptions={m_ReStirGi&&!m_ReStirPt&&m_DiffuseGi&&m_Bounces>1?1.f:0.f,objectsChanged?1.f:0.f,m_GiMotionSpatial&&(objectsChanged||!m_GiPtTemporal)?1.f:0.f,m_GiPtTemporal?1.f:0.f};
    if(frame.giOptions.x<.5)frame.giOptions.z=0;
    const bool neural=bool(m_Nrc)&&m_DiffuseGi&&m_Bounces>1;
    const bool sharc=m_Sharc&&m_DiffuseGi&&m_Bounces>1;frame.sharcOptions={sharc?1.f:0.f,float(SharcCapacity),m_SharcScale,(reset||objectsChanged)?1.f:0.f};
    frame.parameters={float(m_InputWidth),float(m_InputHeight),float(m_Serial++ % 16777216),(!m_ActiveQuality||(m_OfflineFrame&&m_ActiveQuality==1))&&m_Samples?float(m_Samples)/float(m_Samples+1):0.f /* NRD too: its composite fades out as samples converge */};
    if(neural)frame.parameters.w=0;
    m_Samples=std::min(m_Samples+1,m_OfflineFrame?cinema_sampling::Maximum:1024u); m_LastVp=vp; m_LastLights=std::move(currentLights); m_HasHistory=true;m_PreviousEye=eye;
    void* mapped=nullptr; D3D12_RANGE none{0,0}; Check(m_Frames[slot]->Map(0,&none,&mapped),"RT frame map failed."); std::memcpy(mapped,&frame,sizeof(frame)); m_Frames[slot]->Unmap(0,nullptr);
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV; barrier.UAV.pResource=nullptr; list->ResourceBarrier(1,&barrier);
    auto transition=[&](ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};list->ResourceBarrier(1,&b);};
    if(m_RrRead){for(auto& guide:m_RrGuides)transition(guide.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);m_RrRead=false;}
    if(m_FilterRead){transition(m_Filtered.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);m_FilterRead=false;}
    if(m_GuideRead){for(auto* texture:{m_Radiance.Get(),m_Depth.Get(),m_Motion.Get()})transition(texture,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);m_GuideRead=false;}
    if(neural)m_Nrc->Begin(list,slot,m_NrcThreshold,m_NrcLearningRate);
    ID3D12DescriptorHeap* heaps[]={m_Heap.Get()};
    auto bindTracing=[&](ID3D12RootSignature* root){
        list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(root);
        list->SetComputeRootShaderResourceView(10,m_Acceleration.PreviousAddress());list->SetComputeRootShaderResourceView(0,m_Acceleration.GetAddress());list->SetComputeRootShaderResourceView(1,m_Objects[slot]->GetGPUVirtualAddress());
        auto start=m_Heap->GetGPUDescriptorHandleForHeapStart();list->SetComputeRootDescriptorTable(2,start);start.ptr+=RT_SRV_COUNT*UINT64(m_Stride);list->SetComputeRootDescriptorTable(3,start);list->SetComputeRootUnorderedAccessView(26,m_ExposureBuffer->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(27,m_DecalBuffers[slot]->GetGPUVirtualAddress());
        list->SetComputeRootShaderResourceView(9,m_MeshStrides->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(24,m_LightBuffers[slot]->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(25,m_PreviousLightBuffers[slot]->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(5,m_EmissiveObjects->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(6,m_DiNeighbors->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(7,m_EmissiveTriangles->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(30,m_EmissiveCache->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(31,m_LightGrid->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());
        auto ntc=m_Heap->GetGPUDescriptorHandleForHeapStart();ntc.ptr+=RT_NTC_HEAP_START*UINT64(m_Stride);list->SetComputeRootDescriptorTable(23,ntc);auto fluid=m_Heap->GetGPUDescriptorHandleForHeapStart();fluid.ptr+=RT_FLUID_HEAP_START*UINT64(m_Stride);list->SetComputeRootDescriptorTable(28,fluid);if(m_NeuralWeights)list->SetComputeRootShaderResourceView(29,m_NeuralWeights->GetGPUVirtualAddress());
        if(neural)m_Nrc->Bind(list,slot);if(sharc)for(UINT i=0;i<5;++i)list->SetComputeRootUnorderedAccessView(11+i,m_SharcBuffers[i]->GetGPUVirtualAddress());
    };
    // ClearUAV does not support structured buffers. Copy a persistent zero
    // upload instead, with explicit ordering before shader atomics.
    D3D12_RESOURCE_BARRIER ntcReset{};ntcReset.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;ntcReset.Transition={m_NtcStats.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_DEST};list->ResourceBarrier(1,&ntcReset);list->CopyBufferRegion(m_NtcStats.Get(),0,m_NtcStatsZero.Get(),0,16);std::swap(ntcReset.Transition.StateBefore,ntcReset.Transition.StateAfter);list->ResourceBarrier(1,&ntcReset);
    mark(1);bindTracing(m_Root.Get());
    // World-space emissive triangles for this frame (light candidates read them, see RtxdiBridge.hlsli).
    if(m_EmissiveTriangleCount){GpuMarker(list,L"RT emissive cache");list->SetPipelineState(m_EmissiveCacheState.Get());list->Dispatch((m_EmissiveTriangleCount+63)/64,1,1);D3D12_RESOURCE_BARRIER cacheReady{};cacheReady.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;cacheReady.UAV.pResource=m_EmissiveCache.Get();list->ResourceBarrier(1,&cacheReady);}
    list->SetPipelineState(m_State.Get());
    if(neural){
        m_Nrc->Bind(list,slot);FrameGpu update=frame;update.diOptions.x=update.giOptions.x=update.ptOptions.x=0;update.nrdOptions.x=0;update.pathOptions.z=update.pathOptions.w=0;update.pathOptions.y=8;
        void* upload=nullptr;Check(m_NrcFrames[slot]->Map(0,&none,&upload),"NRC update frame map failed");std::memcpy(upload,&update,sizeof(update));m_NrcFrames[slot]->Unmap(0,nullptr);
        list->SetComputeRootConstantBufferView(4,m_NrcFrames[slot]->GetGPUVirtualAddress());GpuMarker(list,L"RT NRC update paths");list->SetPipelineState(m_NrcStates[0].Get());list->Dispatch((m_Nrc->TrainingWidth()+7)/8,(m_Nrc->TrainingHeight()+7)/8,1);list->ResourceBarrier(1,&barrier);
        list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());
    }
    if(sharc){
        for(UINT i=0;i<5;++i)list->SetComputeRootUnorderedAccessView(11+i,m_SharcBuffers[i]->GetGPUVirtualAddress());
        list->SetPipelineState(m_SharcStates[0].Get());
        list->Dispatch(frame.sharcOptions.w>.5?(SharcCapacity+63)/64:1,1,1);
        ++m_SharcDispatches;if(frame.sharcOptions.w>.5)++m_SharcResets;
        list->ResourceBarrier(1,&barrier);
        FrameGpu update=frame;update.diOptions.x=update.giOptions.x=update.ptOptions.x=0;
        update.nrdOptions.x=0;update.pathOptions.z=update.pathOptions.w=0;
        void* cacheMapped=nullptr;Check(m_SharcFrames[slot]->Map(0,&none,&cacheMapped),"SHaRC update frame map failed");
        std::memcpy(cacheMapped,&update,sizeof(update));m_SharcFrames[slot]->Unmap(0,nullptr);
        list->SetComputeRootConstantBufferView(4,m_SharcFrames[slot]->GetGPUVirtualAddress());
        list->SetPipelineState(m_SharcStates[1].Get());list->Dispatch((m_InputWidth+39)/40,(m_InputHeight+39)/40,1);++m_SharcDispatches;
        list->ResourceBarrier(1,&barrier);
        list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());
        list->SetPipelineState(m_SharcStates[2].Get());list->Dispatch((SharcCapacity+63)/64,1,1);++m_SharcDispatches;
        list->ResourceBarrier(1,&barrier);
    }
    mark(2);const bool ntcPath=m_NtcEnabled&&m_NtcState&&!neural&&!sharc&&!m_Ser;const bool lobesPath=!ntcPath&&m_SceneLobes&&m_LobesState&&!neural&&!sharc&&!m_Ser;const bool neuralBrdf=m_NeuralState&&!neural&&!sharc&&!m_Ser;ID3D12PipelineState* basePath=neuralBrdf?m_NeuralState.Get():ntcPath?m_NtcState.Get():lobesPath?m_LobesState.Get():m_State.Get();if(neuralBrdf)++m_NeuralDispatches;
    list->SetPipelineState(neural?m_NrcStates[1].Get():sharc?m_SharcStates[3].Get():basePath);
    if(m_LightGridActive){GpuMarker(list,L"RT light grid");list->SetPipelineState(m_LightGridState.Get());list->Dispatch(RT_LIGHT_GRID_CELLS/64,1,1);D3D12_RESOURCE_BARRIER gridReady{};gridReady.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;gridReady.UAV.pResource=m_LightGrid.Get();list->ResourceBarrier(1,&gridReady);++m_LightGridBuilds;}
    if(m_ReGir){GpuMarker(list,L"RT ReGIR");list->SetPipelineState(m_ReGirState.Get());list->Dispatch((RT_REGIR_SLOTS+63)/64,1,1);D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&sync);++m_ReGirDispatches;}
    GpuMarker(list,neural?L"RT path trace (NRC query)":sharc?L"RT path trace (SHaRC)":L"RT path trace");if(m_Ser){bindTracing(m_Ser->Root());auto extension=m_Heap->GetGPUDescriptorHandleForHeapStart();extension.ptr+=(RT_SRV_COUNT+RT_UAV_COUNT)*UINT64(m_Stride);m_Ser->Record(list,neural?1:sharc?2:0,extension,m_InputWidth,m_InputHeight);bindTracing(m_Root.Get());}
    else{list->SetPipelineState(neural?m_NrcStates[1].Get():sharc?m_SharcStates[3].Get():basePath);list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);}++m_DispatchCount;if(ntcPath&&m_NtcTextures)++m_NtcFrames;
    if(neural){
        list->ResourceBarrier(1,&barrier);GpuMarker(list,L"NRC SDK query and train");m_Nrc->QueryAndTrain(list);list->ResourceBarrier(1,&barrier);
        bindTracing(m_Root.Get());
        GpuMarker(list,L"RT NRC composite");list->SetPipelineState(m_NrcStates[2].Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);list->ResourceBarrier(1,&barrier);
    }
    mark(3);if(frame.giOptions.x>.5&&frame.giOptions.z>.5){list->ResourceBarrier(1,&barrier);list->SetPipelineState(m_GiSpatialState.Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);++m_GiSpatialDispatches;}
    mark(4);if(m_ReStirPt){for(const auto& state:m_PtStates){D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&sync);list->SetPipelineState(state.Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);++m_PtDispatches;}}
    mark(5);if(filter){barrier.UAV.pResource=nullptr;list->ResourceBarrier(1,&barrier);list->SetPipelineState(m_DenoiseState.Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);}
    if(nrd){m_Nrd->Record(list,slot,{m_Motion.Get(),m_RrGuides[0].Get(),m_NrdTextures[2].Get(),m_NrdTextures[0].Get(),m_NrdTextures[1].Get(),m_NrdTextures[3].Get(),m_NrdTextures[4].Get()},vp,frame.previous,frame.jitter.z>.5f?frame.jitter.x:0.f,frame.jitter.z>.5f?frame.jitter.y:0.f,UINT(frame.parameters.z),reset);list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m_Root.Get());auto start=m_Heap->GetGPUDescriptorHandleForHeapStart();list->SetComputeRootDescriptorTable(2,start);start.ptr+=RT_SRV_COUNT*UINT64(m_Stride);list->SetComputeRootDescriptorTable(3,start);list->SetComputeRootUnorderedAccessView(26,m_ExposureBuffer->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(27,m_DecalBuffers[slot]->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());
        if(m_DiDenoise){GpuMarker(list,L"RT DI denoise");D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&sync);list->SetPipelineState(m_DiTemporalState.Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);
            for(UINT step:{1u,2u,4u}){list->ResourceBarrier(1,&sync);list->SetComputeRoot32BitConstant(8,step,0);list->SetPipelineState(m_DiAtrousState.Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);}list->ResourceBarrier(1,&sync);m_DiDispatches+=4;}
        list->SetPipelineState(m_NrdCompositeState.Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);}
    const bool hairResolve=m_NativeHair&&m_HairReconstruction;if(hairResolve){barrier.UAV.pResource=nullptr;list->ResourceBarrier(1,&barrier);list->SetPipelineState(m_HairResolveState.Get());list->SetComputeRoot32BitConstant(8,(filter||nrd)?1:0,0);list->Dispatch((m_Width+7)/8,(m_Height+7)/8,1);++m_HairResolveDispatches;}
    // Toon outline at render resolution, before DLSS, so the upscaler anti-aliases it with the rest of the image.
    if(m_ToonOutline&&m_Character){barrier.UAV.pResource=nullptr;list->ResourceBarrier(1,&barrier);list->SetPipelineState(m_ToonOutlineState.Get());list->Dispatch((m_InputWidth+7)/8,(m_InputHeight+7)/8,1);}
    mark(6);if(m_Dlss&&(resolveDlss||(m_Multiplier>1&&m_Dlss->GenerationSupported()))){for(auto* texture:{m_Radiance.Get(),m_Depth.Get(),m_Motion.Get()})transition(texture,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);m_GuideRead=true;if(m_ActiveQuality&&(filter||nrd)){transition(m_Filtered.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);m_FilterRead=true;}if(rr){for(auto& guide:m_RrGuides)transition(guide.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);m_RrRead=true;}m_Dlss->Evaluate(list,(filter||nrd)?m_Filtered.Get():m_Radiance.Get(),m_Depth.Get(),m_Motion.Get(),m_Upscaled.Get(),vp,frame.previous,eye,frame.jitter.x,frame.jitter.y,reset||m_OfflineFrame,m_RrGuides[0].Get(),m_RrGuides[1].Get(),m_RrGuides[2].Get(),m_RrGuides[3].Get());}
    mark(7);const bool bloom=(m_Bloom&&m_BloomStrength>0)||(m_LocalExposure&&m_LocalExposureStrength>0)||(m_Cinema.lensFlare>0&&(LensOf(m_Cinema.lens).ghosts>0||LensOf(m_Cinema.lens).streak>0)); /* the pyramid also carries local exposure luminance */const bool blur=m_MotionBlur&&m_ShutterFraction>0;
    // Native + FG exposes radiance as an SDK SRV; post-processing reads it as UAV, then restores it.
    const bool post=m_AutoExposure||m_ColorGrading||m_Hdr;
    const bool fluid=bool(m_FluidPass);const bool restoreRadiance=m_GuideRead&&!m_ActiveQuality&&!filter&&!nrd&&(bloom||blur||post||fluid);
    if(restoreRadiance)transition(m_Radiance.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    // Volumetric fluids (NVIDIA Flow) composite into the HDR image the post passes read (BasePostHdr),
    // so motion blur, exposure, bloom and tone mapping include them. The hook keeps resource states.
    if(fluid){const bool upscaled=(resolveDlss||hairResolve)&&m_Upscaled;FluidPassTarget target;target.color=upscaled?m_Upscaled.Get():(filter||nrd)?m_Filtered.Get():m_Radiance.Get();
     target.colorState=upscaled?D3D12_RESOURCE_STATE_UNORDERED_ACCESS:(filter||nrd)?(m_FilterRead?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_UNORDERED_ACCESS):((m_GuideRead&&!restoreRadiance)?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
     target.depth=m_Depth.Get();target.depthState=m_GuideRead?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
     target.width=upscaled?m_Width:m_InputWidth;target.height=upscaled?m_Height:m_InputHeight;target.depthWidth=m_InputWidth;target.depthHeight=m_InputHeight;
     D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&sync);m_FluidPass(list,target);}
    if(blur){if(m_GuideRead){transition(m_Depth.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);transition(m_Motion.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);}D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&sync);list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m_Root.Get());auto start=m_Heap->GetGPUDescriptorHandleForHeapStart();list->SetComputeRootDescriptorTable(2,start);start.ptr+=RT_SRV_COUNT*UINT64(m_Stride);list->SetComputeRootDescriptorTable(3,start);list->SetComputeRootUnorderedAccessView(26,m_ExposureBuffer->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(27,m_DecalBuffers[slot]->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());list->SetPipelineState(m_MotionBlurState.Get());list->Dispatch((m_Width+7)/8,(m_Height+7)/8,1);if(m_GuideRead){transition(m_Depth.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);transition(m_Motion.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);}}
    // Auto exposure: one group measures centre-weighted log luminance of the post input and
    // adapts the EV on the GPU; bloom, tone mapping and the next frame's firefly clamp read it.
    if(m_AutoExposure){barrier.UAV.pResource=nullptr;list->ResourceBarrier(1,&barrier);list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m_Root.Get());auto start=m_Heap->GetGPUDescriptorHandleForHeapStart();list->SetComputeRootDescriptorTable(2,start);start.ptr+=RT_SRV_COUNT*UINT64(m_Stride);list->SetComputeRootDescriptorTable(3,start);list->SetComputeRootUnorderedAccessView(26,m_ExposureBuffer->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(27,m_DecalBuffers[slot]->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());list->SetPipelineState(m_ExposurePso.Get());list->Dispatch(1,1,1);barrier.UAV.pResource=m_ExposureBuffer.Get();list->ResourceBarrier(1,&barrier);barrier.UAV.pResource=nullptr;++m_ExposureDispatches;}
    if(bloom){
        list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m_Root.Get());auto start=m_Heap->GetGPUDescriptorHandleForHeapStart();list->SetComputeRootDescriptorTable(2,start);start.ptr+=RT_SRV_COUNT*UINT64(m_Stride);list->SetComputeRootDescriptorTable(3,start);list->SetComputeRootUnorderedAccessView(26,m_ExposureBuffer->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(27,m_DecalBuffers[slot]->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());list->SetPipelineState(m_BloomState.Get());
        for(UINT level=0;level<6;++level){barrier.UAV.pResource=nullptr;list->ResourceBarrier(1,&barrier);list->SetComputeRoot32BitConstant(8,level,0);auto size=m_BloomLevels[level]->GetDesc();list->Dispatch((UINT(size.Width)+7)/8,(size.Height+7)/8,1);}
    }
    if(resolveDlss||hairResolve||filter||nrd||bloom||blur||neural||post||fluid){D3D12_RESOURCE_BARRIER uav{};uav.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;uav.UAV.pResource=nullptr;list->ResourceBarrier(1,&uav);list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m_Root.Get());list->SetPipelineState(m_ToneState.Get());auto start=m_Heap->GetGPUDescriptorHandleForHeapStart();list->SetComputeRootDescriptorTable(2,start);start.ptr+=RT_SRV_COUNT*UINT64(m_Stride);list->SetComputeRootDescriptorTable(3,start);list->SetComputeRootUnorderedAccessView(26,m_ExposureBuffer->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(27,m_DecalBuffers[slot]->GetGPUVirtualAddress());list->SetComputeRootConstantBufferView(4,m_Frames[slot]->GetGPUVirtualAddress());list->Dispatch((m_Width+7)/8,(m_Height+7)/8,1);}
    
    mark(8);if(restoreRadiance)transition(m_Radiance.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    D3D12_RESOURCE_BARRIER copies[2]{};
    for(auto& b:copies) { b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; }
    copies[0].Transition={m_Output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};
    copies[1].Transition={back,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST};
    list->ResourceBarrier(2,copies); list->CopyResource(back,m_Output.Get());
    for(auto& b:copies) std::swap(b.Transition.StateBefore,b.Transition.StateAfter); list->ResourceBarrier(2,copies);
    mark(RtTimingMarks-1);
    list->ResolveQueryData(m_Queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,slot*RtTimingMarks,RtTimingMarks,m_Times[slot].Get(),0); m_Pending[slot]=true;
}
}





namespace e999 { void D3D12RtRenderer::AdvanceWind(float seconds){if(!std::isfinite(seconds)||seconds<0)throw std::invalid_argument("Invalid RT wind delta time" );m_WindTime+=seconds;} }





// NVIDIA Flow volume for the path tracer (see FluidSimulation::RecordVolume). Null resources write
// null descriptors and disable the volume. Call with the GPU idle when the resources change.
namespace e999 {
void D3D12RtRenderer::SetFluidVolume(ID3D12Resource* volume,ID3D12Resource* bounds,float cellMetres,float emission){
 m_FluidCellSize=cellMetres;m_FluidEmission=emission;
 if(volume==m_FluidVolume.Get()&&bounds==m_FluidBounds.Get()&&m_FluidDescriptors)return;
 m_FluidVolume=volume&&bounds?volume:nullptr;m_FluidBounds=volume&&bounds?bounds:nullptr;m_FluidDescriptors=true;
 auto handle=m_Heap->GetCPUDescriptorHandleForHeapStart();handle.ptr+=RT_FLUID_HEAP_START*SIZE_T(m_Stride);
 D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
 view.Format=DXGI_FORMAT_R16G16_FLOAT;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE3D;view.Texture3D.MipLevels=1;
 m_Device->CreateShaderResourceView(m_FluidVolume.Get(),&view,handle);handle.ptr+=m_Stride;
 view.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Texture2D={0,1,0,0.f};
 m_Device->CreateShaderResourceView(m_FluidBounds.Get(),&view,handle);
 m_Samples=0;
}

// Experimental RTX Neural Shading: the learned Disney BRDF (RTXNS 1.5.0) replaces the analytic
// BRDF of local-light direct lighting. Needs a device on the Agility 1.721.3-preview runtime
// (D3D12Device neural preview); otherwise the SM 6.10 PSO cannot be created and this throws.
void D3D12RtRenderer::SetNeuralShading(D3D12CommandContext& context,bool enabled){
 if(enabled==bool(m_NeuralState))return;
 context.WaitForGpu();m_HasHistory=false;m_Samples=0;
 if(!enabled){m_NeuralState.Reset();m_NeuralWeights.Reset();return;}
 wchar_t executable[32768]{};if(!GetModuleFileNameW(nullptr,executable,32768))throw std::runtime_error("RT executable path unavailable.");
 const auto folder=std::filesystem::path(executable).parent_path();
 const auto model=NeuralBrdfAsset::Load(folder/L"Assets"/L"Neural"/L"disney.ns.bin");
 const std::uint32_t weights[4]={0,1984,4096,6208},biases[4]={1920,4032,6144,6464};
 for(int i=0;i<4;++i)if(model.layers[i].weightOffset!=weights[i]||model.layers[i].biasOffset!=biases[i])throw std::runtime_error("Neural BRDF parameter layout differs from RtNeural.hlsli.");
 ComPtr<ID3DBlob> shader;Check(D3DReadFileToBlob((folder/L"Shaders"/L"PureRtNeural.cso").c_str(),&shader),"PureRtNeural.cso unavailable (preview DXC toolchain not built).");
 D3D12_COMPUTE_PIPELINE_STATE_DESC state{};state.pRootSignature=m_Root.Get();state.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
 ComPtr<ID3D12PipelineState> pso;
 if(FAILED(m_Device->CreateComputePipelineState(&state,IID_PPV_ARGS(&pso))))throw std::runtime_error("RTX Neural Shading needs the Agility 1.721.3-preview runtime with experimental shader models (Developer Mode).");
 const UINT64 bytes=(model.parameters.size()+255)&~UINT64(255);
 auto buffer=[&](D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES initial){D3D12_HEAP_PROPERTIES heap{};heap.Type=type;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;ComPtr<ID3D12Resource> r;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,initial,nullptr,IID_PPV_ARGS(&r)),"Neural weight buffer allocation failed.");return r;};
 auto upload=buffer(D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);void* mapped=nullptr;D3D12_RANGE none{0,0};Check(upload->Map(0,&none,&mapped),"Neural weight upload map failed.");std::memcpy(mapped,model.parameters.data(),model.parameters.size());upload->Unmap(0,nullptr);
 m_NeuralWeights=buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
 context.UploadBuffer(m_NeuralWeights.Get(),upload.Get(),model.parameters.size(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
 m_NeuralState=pso;
}
}
