#include "D3D12Nrd.h"
#include "RtSceneLimits.h"
#include <NRD.h>
#include <vector>
#include <unordered_map>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <stdexcept>
#include <d3dcompiler.h>
namespace e999 {using Microsoft::WRL::ComPtr;using namespace DirectX;
namespace {
void Check(HRESULT hr,const char* text){if(FAILED(hr))throw std::runtime_error(text);}
void CheckNrd(nrd::Result result,const char* text){if(result!=nrd::Result::SUCCESS)throw std::runtime_error(text);}
DXGI_FORMAT Format(nrd::Format value){switch(value){
case nrd::Format::R8_UNORM:return DXGI_FORMAT_R8_UNORM;
case nrd::Format::R8_SNORM:return DXGI_FORMAT_R8_SNORM;
case nrd::Format::R8_UINT:return DXGI_FORMAT_R8_UINT;
case nrd::Format::R8_SINT:return DXGI_FORMAT_R8_SINT;
case nrd::Format::RG8_UNORM:return DXGI_FORMAT_R8G8_UNORM;
case nrd::Format::RG8_SNORM:return DXGI_FORMAT_R8G8_SNORM;
case nrd::Format::RG8_UINT:return DXGI_FORMAT_R8G8_UINT;
case nrd::Format::RG8_SINT:return DXGI_FORMAT_R8G8_SINT;
case nrd::Format::RGBA8_UNORM:return DXGI_FORMAT_R8G8B8A8_UNORM;
case nrd::Format::RGBA8_SNORM:return DXGI_FORMAT_R8G8B8A8_SNORM;
case nrd::Format::RGBA8_UINT:return DXGI_FORMAT_R8G8B8A8_UINT;
case nrd::Format::RGBA8_SINT:return DXGI_FORMAT_R8G8B8A8_SINT;
case nrd::Format::RGBA8_SRGB:return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
case nrd::Format::R16_UNORM:return DXGI_FORMAT_R16_UNORM;
case nrd::Format::R16_SNORM:return DXGI_FORMAT_R16_SNORM;
case nrd::Format::R16_UINT:return DXGI_FORMAT_R16_UINT;
case nrd::Format::R16_SINT:return DXGI_FORMAT_R16_SINT;
case nrd::Format::R16_SFLOAT:return DXGI_FORMAT_R16_FLOAT;
case nrd::Format::RG16_UNORM:return DXGI_FORMAT_R16G16_UNORM;
case nrd::Format::RG16_SNORM:return DXGI_FORMAT_R16G16_SNORM;
case nrd::Format::RG16_UINT:return DXGI_FORMAT_R16G16_UINT;
case nrd::Format::RG16_SINT:return DXGI_FORMAT_R16G16_SINT;
case nrd::Format::RG16_SFLOAT:return DXGI_FORMAT_R16G16_FLOAT;
case nrd::Format::RGBA16_UNORM:return DXGI_FORMAT_R16G16B16A16_UNORM;
case nrd::Format::RGBA16_SNORM:return DXGI_FORMAT_R16G16B16A16_SNORM;
case nrd::Format::RGBA16_UINT:return DXGI_FORMAT_R16G16B16A16_UINT;
case nrd::Format::RGBA16_SINT:return DXGI_FORMAT_R16G16B16A16_SINT;
case nrd::Format::RGBA16_SFLOAT:return DXGI_FORMAT_R16G16B16A16_FLOAT;
case nrd::Format::R32_UINT:return DXGI_FORMAT_R32_UINT;
case nrd::Format::R32_SINT:return DXGI_FORMAT_R32_SINT;
case nrd::Format::R32_SFLOAT:return DXGI_FORMAT_R32_FLOAT;
case nrd::Format::RG32_UINT:return DXGI_FORMAT_R32G32_UINT;
case nrd::Format::RG32_SINT:return DXGI_FORMAT_R32G32_SINT;
case nrd::Format::RG32_SFLOAT:return DXGI_FORMAT_R32G32_FLOAT;
case nrd::Format::RGB32_UINT:return DXGI_FORMAT_R32G32B32_UINT;
case nrd::Format::RGB32_SINT:return DXGI_FORMAT_R32G32B32_SINT;
case nrd::Format::RGB32_SFLOAT:return DXGI_FORMAT_R32G32B32_FLOAT;
case nrd::Format::RGBA32_UINT:return DXGI_FORMAT_R32G32B32A32_UINT;
case nrd::Format::RGBA32_SINT:return DXGI_FORMAT_R32G32B32A32_SINT;
case nrd::Format::RGBA32_SFLOAT:return DXGI_FORMAT_R32G32B32A32_FLOAT;
case nrd::Format::R10_G10_B10_A2_UNORM:return DXGI_FORMAT_R10G10B10A2_UNORM;
case nrd::Format::R10_G10_B10_A2_UINT:return DXGI_FORMAT_R10G10B10A2_UINT;
case nrd::Format::R11_G11_B10_UFLOAT:return DXGI_FORMAT_R11G11B10_FLOAT;
case nrd::Format::R9_G9_B9_E5_UFLOAT:return DXGI_FORMAT_R9G9B9E5_SHAREDEXP;
default:throw std::runtime_error("NRD texture format unsupported");}}
void SplitCamera(const XMFLOAT4X4& vp,float* view,float* projection){
 XMFLOAT4X4 v{},p{};float sx=std::sqrt(vp._11*vp._11+vp._21*vp._21+vp._31*vp._31),sy=std::sqrt(vp._12*vp._12+vp._22*vp._22+vp._32*vp._32);
 if(sx<1e-6f||sy<1e-6f)throw std::runtime_error("NRD requires a perspective camera");
 for(unsigned row=0;row<4;++row){v.m[row][0]=vp.m[row][0]/sx;v.m[row][1]=vp.m[row][1]/sy;v.m[row][2]=vp.m[row][3];}
 v._44=1;p._11=sx;p._22=sy;p._33=vp._13*vp._14+vp._23*vp._24+vp._33*vp._34;p._34=1;p._43=vp._43-vp._44*p._33;
 std::memcpy(view,&v,64);std::memcpy(projection,&p,64);
}
}
struct D3D12Nrd::Impl {
 ComPtr<ID3D12Device> device;nrd::Instance* instance=nullptr;const nrd::InstanceDesc* description=nullptr;
 ComPtr<ID3D12RootSignature> root;std::vector<ComPtr<ID3D12PipelineState>> pipelines;
 std::vector<ComPtr<ID3D12Resource>> permanent,transient;
 std::unordered_map<ID3D12Resource*,D3D12_RESOURCE_STATES> states;
 std::array<ComPtr<ID3D12Resource>,2> constants;ComPtr<ID3D12DescriptorHeap> heap;
 UINT width=0,height=0,stride=0,constantStride=0,maxPasses=0,srvCount=0,uavCount=0;UINT64 dispatches=0;float previousJitter[2]{};
 void Transition(ID3D12GraphicsCommandList* list,ID3D12Resource* texture,D3D12_RESOURCE_STATES state){
  auto& previous=states.at(texture);if(previous==state)return;D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition={texture,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,previous,state};list->ResourceBarrier(1,&b);previous=state;
 }
 ~Impl(){if(instance)nrd::DestroyInstance(*instance);}
};
D3D12Nrd::D3D12Nrd(ID3D12Device* device):m(std::make_unique<Impl>()){
 m->device=device;const nrd::DenoiserDesc denoiser{1,nrd::Denoiser::RELAX_DIFFUSE_SPECULAR};nrd::InstanceCreationDesc create{};create.denoisers=&denoiser;create.denoisersNum=1;
 CheckNrd(nrd::CreateInstance(create,m->instance),"NRD instance creation failed");m->description=nrd::GetInstanceDesc(*m->instance);const auto& desc=*m->description;
 m->srvCount=desc.descriptorPoolDesc.perSetTexturesMaxNum;m->uavCount=desc.descriptorPoolDesc.perSetStorageTexturesMaxNum;
 m->maxPasses=std::max(64u,desc.descriptorPoolDesc.setsMaxNum);m->constantStride=(desc.constantBufferMaxDataSize+255)&~255u;
 D3D12_DESCRIPTOR_RANGE ranges[2]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,m->srvCount,desc.resourcesBaseRegisterIndex,desc.resourcesSpaceIndex,0},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,m->uavCount,desc.resourcesBaseRegisterIndex,desc.resourcesSpaceIndex,0}};
 D3D12_ROOT_PARAMETER roots[3]{};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;roots[0].Descriptor={desc.constantBufferRegisterIndex,desc.constantBufferAndSamplersSpaceIndex};
 for(unsigned i=0;i<2;++i){roots[i+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[i+1].DescriptorTable={1,&ranges[i]};}
 std::vector<D3D12_STATIC_SAMPLER_DESC> samplers;
 for(UINT i=0;i<desc.samplersNum;++i){D3D12_STATIC_SAMPLER_DESC s{};s.Filter=desc.samplers[i]==nrd::Sampler::NEAREST_CLAMP?D3D12_FILTER_MIN_MAG_MIP_POINT:D3D12_FILTER_MIN_MAG_MIP_LINEAR;
  s.AddressU=s.AddressV=s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;s.MaxLOD=D3D12_FLOAT32_MAX;s.MaxAnisotropy=1;s.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
  s.ShaderRegister=desc.samplersBaseRegisterIndex+i;s.RegisterSpace=desc.constantBufferAndSamplersSpaceIndex;samplers.push_back(s);
 }
 D3D12_ROOT_SIGNATURE_DESC root{3,roots,UINT(samplers.size()),samplers.data(),D3D12_ROOT_SIGNATURE_FLAG_NONE};ComPtr<ID3DBlob> blob,error;
 Check(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error),"NRD root serialization failed");
 Check(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&m->root)),"NRD root creation failed");
 for(UINT i=0;i<desc.pipelinesNum;++i){D3D12_COMPUTE_PIPELINE_STATE_DESC p{};p.pRootSignature=m->root.Get();p.CS={desc.pipelines[i].computeShaderDXIL.bytecode,SIZE_T(desc.pipelines[i].computeShaderDXIL.size)};
  ComPtr<ID3D12PipelineState> state;Check(device->CreateComputePipelineState(&p,IID_PPV_ARGS(&state)),"NRD compute pipeline failed");m->pipelines.push_back(state);
 }
 D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2*m->maxPasses*(m->srvCount+m->uavCount),D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
 Check(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&m->heap)),"NRD heap allocation failed");m->stride=device->GetDescriptorHandleIncrementSize(heap.Type);
 for(auto& c:m->constants){D3D12_HEAP_PROPERTIES h{};h.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
  d.Width=UINT64(m->constantStride)*m->maxPasses;d.Height=d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  Check(device->CreateCommittedResource(&h,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&c)),"NRD constants allocation failed");
 }
 // Anti-firefly off: RELAX's firefly clamp cut the bright tail of ReSTIR's heavy-tailed samples and made the image darker while
 // the camera moved (Sponza HDR -4.7% at the curtain, -3.1% in the courtyard; +0.1% / -1.8% without it). Motion error also fell
 // (courtyard mean 1.75 -> 1.30, p95 11.9 -> 5.5). The engine already clamps indirect fireflies against exposure before NRD.
 nrd::RelaxSettings settings{};settings.enableAntiFirefly=false;settings.atrousIterationNum=6;settings.diffusePhiLuminance=3;settings.specularPhiLuminance=1.5f;
 // Direct light no longer reaches NRD (the DI denoiser filters it): indirect reflections need less pre-blur (50 px smeared mirror-like floors).
 settings.specularPrepassBlurRadius=15;
 CheckNrd(nrd::SetDenoiserSettings(*m->instance,1,&settings),"NRD settings failed");
}
D3D12Nrd::~D3D12Nrd()=default;
void D3D12Nrd::Resize(UINT width,UINT height){
 if(!width||!height||width>65535||height>65535)throw std::runtime_error("NRD size invalid");if(m->width==width&&m->height==height)return;
 m->width=width;m->height=height;m->permanent.clear();m->transient.clear();m->states.clear();m->previousJitter[0]=m->previousJitter[1]=0;
 auto pool=[&](const nrd::TextureDesc* defs,UINT count,std::vector<ComPtr<ID3D12Resource>>& destination){
  for(UINT i=0;i<count;++i){auto& f=defs[i];D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   d.Width=(width+f.downsampleFactor-1)/f.downsampleFactor;d.Height=(height+f.downsampleFactor-1)/f.downsampleFactor;d.DepthOrArraySize=d.MipLevels=d.SampleDesc.Count=1;
   d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;d.Format=Format(f.format);ComPtr<ID3D12Resource> t;
   Check(m->device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&t)),"NRD pool allocation failed");
   m->states[t.Get()]=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;destination.push_back(t);
  }
 };
 pool(m->description->permanentPool,m->description->permanentPoolSize,m->permanent);pool(m->description->transientPool,m->description->transientPoolSize,m->transient);
}
void D3D12Nrd::Record(ID3D12GraphicsCommandList* list,UINT slot,const std::array<ID3D12Resource*,7>& external,const XMFLOAT4X4& vp,const XMFLOAT4X4& previousVp,float jitterX,float jitterY,UINT frame,bool reset){
 if(slot>1||!m->width)throw std::runtime_error("NRD frame not prepared");for(auto* r:external)m->states[r]=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
 nrd::CommonSettings settings{};SplitCamera(vp,settings.worldToViewMatrix,settings.viewToClipMatrix);SplitCamera(previousVp,settings.worldToViewMatrixPrev,settings.viewToClipMatrixPrev);
 settings.resourceSize[0]=settings.resourceSizePrev[0]=settings.rectSize[0]=settings.rectSizePrev[0]=uint16_t(m->width);settings.resourceSize[1]=settings.resourceSizePrev[1]=settings.rectSize[1]=settings.rectSizePrev[1]=uint16_t(m->height);
 settings.cameraJitter[0]=jitterX;settings.cameraJitter[1]=jitterY;std::copy(m->previousJitter,m->previousJitter+2,settings.cameraJitterPrev);m->previousJitter[0]=jitterX;m->previousJitter[1]=jitterY;
 settings.frameIndex=frame;settings.denoisingRange=RT_FAR_PLANE;settings.accumulationMode=reset?nrd::AccumulationMode::CLEAR_AND_RESTART:nrd::AccumulationMode::CONTINUE;
 CheckNrd(nrd::SetCommonSettings(*m->instance,settings),"NRD common settings failed");const nrd::Identifier identifier=1;const nrd::DispatchDesc* dispatches=nullptr;uint32_t count=0;
 CheckNrd(nrd::GetComputeDispatches(*m->instance,&identifier,1,dispatches,count),"NRD dispatch generation failed");if(count>m->maxPasses)throw std::runtime_error("NRD dispatch pool overflow");
 auto resource=[&](const nrd::ResourceDesc& d)->ID3D12Resource*{switch(d.type){
 case nrd::ResourceType::IN_MV:return external[0];case nrd::ResourceType::IN_NORMAL_ROUGHNESS:return external[1];case nrd::ResourceType::IN_VIEWZ:return external[2];
 case nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST:return external[3];case nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST:return external[4];
 case nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST:return external[5];case nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST:return external[6];
 case nrd::ResourceType::PERMANENT_POOL:return m->permanent.at(d.indexInPool).Get();case nrd::ResourceType::TRANSIENT_POOL:return m->transient.at(d.indexInPool).Get();
 default:throw std::runtime_error("Unbound NRD resource");}};
 void* mapping=nullptr;D3D12_RANGE read{0,0};Check(m->constants[slot]->Map(0,&read,&mapping),"NRD constants map failed");
 ID3D12DescriptorHeap* heaps[]={m->heap.Get()};list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m->root.Get());
 for(UINT pass=0;pass<count;++pass){const auto& d=dispatches[pass];UINT base=(slot*m->maxPasses+pass)*(m->srvCount+m->uavCount),srv=0,uav=0;
  auto handle=[&](UINT i){auto h=m->heap->GetCPUDescriptorHandleForHeapStart();h.ptr+=UINT64(base+i)*m->stride;return h;};
  for(UINT i=0;i<m->srvCount;++i){D3D12_SHADER_RESOURCE_VIEW_DESC v{};v.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;v.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   v.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;v.Texture2D.MipLevels=1;m->device->CreateShaderResourceView(nullptr,&v,handle(i));}
  for(UINT i=0;i<m->uavCount;++i){D3D12_UNORDERED_ACCESS_VIEW_DESC v{};v.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;v.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
   m->device->CreateUnorderedAccessView(nullptr,nullptr,&v,handle(m->srvCount+i));}
  for(UINT i=0;i<d.resourcesNum;++i){auto& r=d.resources[i];auto* t=resource(r);if(r.descriptorType==nrd::DescriptorType::TEXTURE){
   if(srv>=m->srvCount)throw std::runtime_error("NRD SRV overflow");m->Transition(list,t,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   D3D12_SHADER_RESOURCE_VIEW_DESC v{};v.Format=t->GetDesc().Format;v.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;v.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
   v.Texture2D.MipLevels=1;m->device->CreateShaderResourceView(t,&v,handle(srv++));
  }else{if(uav>=m->uavCount)throw std::runtime_error("NRD UAV overflow");m->Transition(list,t,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   D3D12_UNORDERED_ACCESS_VIEW_DESC v{};v.Format=t->GetDesc().Format;v.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;m->device->CreateUnorderedAccessView(t,nullptr,&v,handle(m->srvCount+uav++));}}
  D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&b);if(d.constantBufferDataSize>m->constantStride)throw std::runtime_error("NRD constant overflow");
  if(d.constantBufferDataSize)std::memcpy(static_cast<unsigned char*>(mapping)+pass*m->constantStride,d.constantBufferData,d.constantBufferDataSize);
  list->SetComputeRootConstantBufferView(0,m->constants[slot]->GetGPUVirtualAddress()+UINT64(pass)*m->constantStride);
  auto h=m->heap->GetGPUDescriptorHandleForHeapStart();h.ptr+=UINT64(base)*m->stride;list->SetComputeRootDescriptorTable(1,h);h.ptr+=UINT64(m->srvCount)*m->stride;
  list->SetComputeRootDescriptorTable(2,h);list->SetPipelineState(m->pipelines.at(d.pipelineIndex).Get());list->Dispatch(d.gridWidth,d.gridHeight,1);++m->dispatches;
 }
 m->constants[slot]->Unmap(0,nullptr);for(auto* t:external)m->Transition(list,t,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
 D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&b);
}
UINT64 D3D12Nrd::DispatchCount()const{return m->dispatches;}
}
