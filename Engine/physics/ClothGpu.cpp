#include "ClothGpu.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <windows.h>
namespace e999 {
namespace {
using Microsoft::WRL::ComPtr;
void Check(HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(std::string("GPU cloth: ")+what);}
// One root signature / pipeline per device, shared by every GPU cloth.
struct Shared {std::mutex lock;ComPtr<ID3D12Device> device;ComPtr<ID3D12RootSignature> root;ComPtr<ID3D12PipelineState> pipeline;bool failed=false,built=false;};
Shared& Global(){static Shared shared;return shared;}
std::filesystem::path ShaderPath(const wchar_t* name){wchar_t path[32768]{};const DWORD length=GetModuleFileNameW(nullptr,path,32768);if(length==0||length>=32768)return {};return std::filesystem::path(path).parent_path()/L"Shaders"/name;}
std::vector<char> ReadShader(const wchar_t* name){std::ifstream file(ShaderPath(name),std::ios::binary);if(!file)throw std::runtime_error("shader missing");return std::vector<char>((std::istreambuf_iterator<char>(file)),std::istreambuf_iterator<char>());}
// Root parameters: 0 pass constants (b0), 1 settings (b1), 2..7 UAV u0..u5, 8..18 SRV t0..t10.
bool BuildShared(Shared& s){
 if(s.built)return !s.failed;s.built=true;
 try{
  const auto code=ReadShader(L"ClothCompute.cso");
  D3D12_ROOT_PARAMETER parameters[19]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[0].Constants={0,0,4};
  parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;parameters[1].Descriptor={1,0};
  for(UINT i=0;i<6;++i){parameters[2+i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[2+i].Descriptor={i,0};}
  for(UINT i=0;i<11;++i){parameters[8+i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;parameters[8+i].Descriptor={i,0};}
  for(auto& p:parameters)p.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
  D3D12_ROOT_SIGNATURE_DESC desc{19,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};ComPtr<ID3DBlob> blob,error;
  Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error),"root signature");
  Check(s.device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&s.root)),"root signature");
  D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};pso.pRootSignature=s.root.Get();pso.CS={code.data(),code.size()};Check(s.device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&s.pipeline)),"pipeline");
 }catch(const std::exception&){s.failed=true;}
 return !s.failed;
}
struct SettingsGpu {std::uint32_t particles,capsules,boxes,buckets;float dt,inverseDt2,maxStretch,thickness,friction,keep,surfaceDepth,selfDistance;float gravity[4],wind[4],grabPoint[4];std::int32_t grab;std::uint32_t ground;float groundHeight;std::uint32_t stretchColours;float stretchCompliance,bendCompliance;std::uint32_t substeps,colours;};
static_assert(sizeof(SettingsGpu)==128);
// Greedy colouring: no two links of one colour share a particle.
void Colour(std::vector<ClothGpu::LinkData>& links,size_t particles,std::vector<std::pair<std::uint32_t,std::uint32_t>>& ranges){
 std::vector<std::vector<std::uint16_t>> used(particles);std::vector<std::vector<ClothGpu::LinkData>> colours;
 for(auto& l:links){std::uint16_t c=0;auto taken=[&](std::uint16_t colour){return std::find(used[l.a].begin(),used[l.a].end(),colour)!=used[l.a].end()||std::find(used[l.b].begin(),used[l.b].end(),colour)!=used[l.b].end();};while(taken(c))++c;
  if(c>=colours.size())colours.resize(size_t(c)+1);colours[c].push_back(l);used[l.a].push_back(c);used[l.b].push_back(c);}
 links.clear();ranges.clear();for(auto& colour:colours){ranges.push_back({std::uint32_t(links.size()),std::uint32_t(colour.size())});links.insert(links.end(),colour.begin(),colour.end());}
}
}
void ClothGpu::SetDevice(ID3D12Device* device){auto& s=Global();std::lock_guard<std::mutex> guard(s.lock);if(s.device.Get()==device)return;s.device=device;s.root.Reset();s.pipeline.Reset();s.failed=false;s.built=false;}
bool ClothGpu::Available(){auto& s=Global();std::lock_guard<std::mutex> guard(s.lock);if(!s.device)return false;return BuildShared(s);}
ClothGpu::Buffer ClothGpu::Make(size_t bytes,bool upload,bool uav){
 D3D12_HEAP_PROPERTIES heap{};heap.Type=upload?D3D12_HEAP_TYPE_UPLOAD:D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=std::max<size_t>(bytes,16);desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 if(uav)desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;Buffer buffer;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,upload?D3D12_RESOURCE_STATE_GENERIC_READ:D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&buffer)),"buffer");return buffer;
}
void ClothGpu::Write(ID3D12Resource* upload,const void* data,size_t bytes){if(!bytes)return;void* mapped=nullptr;D3D12_RANGE none{0,0};Check(upload->Map(0,&none,&mapped),"map");std::memcpy(mapped,data,bytes);upload->Unmap(0,nullptr);}
ClothGpu::ClothGpu(const std::vector<std::array<float,3>>& positions,const std::vector<float>& inverseMass,const std::vector<float>& strength,
 std::vector<LinkData> stretch,std::vector<LinkData> bend,const std::vector<std::uint32_t>& triangles,const std::vector<std::vector<std::uint32_t>>& neighbours){
 {auto& s=Global();std::lock_guard<std::mutex> guard(s.lock);if(!s.device||!BuildShared(s))throw std::runtime_error("GPU cloth unavailable.");m_Device=s.device;}
 m_Particles=positions.size();m_TriangleCount=triangles.size()/3;while(m_Buckets<2*m_Particles||m_Buckets<64)m_Buckets<<=1;
 Colour(stretch,m_Particles,m_StretchColours);Colour(bend,m_Particles,m_BendColours);for(auto& c:m_BendColours)c.first+=std::uint32_t(stretch.size());
 std::vector<LinkData> links=stretch;links.insert(links.end(),bend.begin(),bend.end());
 D3D12_COMMAND_QUEUE_DESC queue{};queue.Type=D3D12_COMMAND_LIST_TYPE_COMPUTE;Check(m_Device->CreateCommandQueue(&queue,IID_PPV_ARGS(&m_Queue)),"queue");m_Queue->SetName(L"E999 GPU cloth");
 Check(m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE,IID_PPV_ARGS(&m_Allocator)),"allocator");Check(m_Device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_COMPUTE,m_Allocator.Get(),nullptr,IID_PPV_ARGS(&m_List)),"list");Check(m_List->Close(),"list");
 Check(m_Device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&m_Fence)),"fence");m_Event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!m_Event)throw std::runtime_error("GPU cloth: event");
 const size_t n=m_Particles,f4=16;
 m_X=Make(n*f4,false,true);m_Previous=Make(n*f4,false,true);m_V=Make(n*f4,false,true);m_Temp=Make(n*f4,false,true);m_GridCount=Make(m_Buckets*4,false,true);m_GridItems=Make(m_Buckets*8*4,false,true);
 m_Target=Make(n*f4,true,false);m_TargetNormal=Make(n*f4,true,false);m_Settings=Make(256,true,false);m_Readback=nullptr;
 {D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=n*f4;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&m_Readback)),"readback");}
 // Static data: links, rest neighbours (CSR), particle -> triangles (CSR, for wind), triangles.
 std::vector<std::uint32_t> neighbourOffsets{0},neighbourItems;for(auto& list:neighbours){neighbourItems.insert(neighbourItems.end(),list.begin(),list.end());neighbourOffsets.push_back(std::uint32_t(neighbourItems.size()));}
 std::vector<std::vector<std::uint32_t>> incident(n);for(size_t t=0;t+2<triangles.size();t+=3)for(int k=0;k<3;++k)incident[triangles[t+k]].push_back(std::uint32_t(t/3));
 std::vector<std::uint32_t> triangleOffsets{0},triangleItems;for(auto& list:incident){triangleItems.insert(triangleItems.end(),list.begin(),list.end());triangleOffsets.push_back(std::uint32_t(triangleItems.size()));}
 auto upload=[&](Buffer& target,const void* data,size_t bytes){target=Make(bytes,true,false);Write(target.Get(),data,bytes);}; // read-only tables stay in upload memory (small, read through root SRVs)
 upload(m_Links,links.data(),links.size()*sizeof(LinkData));{std::vector<std::uint32_t> ranges;for(auto& c:m_StretchColours){ranges.push_back(c.first);ranges.push_back(c.second);}for(auto& c:m_BendColours){ranges.push_back(c.first);ranges.push_back(c.second);}upload(m_Colours,ranges.data(),ranges.size()*4);}upload(m_NeighbourOffsets,neighbourOffsets.data(),neighbourOffsets.size()*4);upload(m_Neighbours,neighbourItems.data(),neighbourItems.size()*4);
 upload(m_TriangleOffsets,triangleOffsets.data(),triangleOffsets.size()*4);upload(m_TriangleItems,triangleItems.data(),triangleItems.size()*4);upload(m_Triangles,triangles.data(),triangles.size()*4);
 // Initial state: X (w inverse mass), Previous (w attach strength), V = 0.
 std::vector<float> initial(n*12,0.f);for(size_t i=0;i<n;++i){for(int c=0;c<3;++c){initial[i*4+c]=positions[i][c];initial[n*4+i*4+c]=positions[i][c];}initial[i*4+3]=inverseMass[i];initial[n*4+i*4+3]=strength[i];}
 m_Initial=Make(initial.size()*4,true,false);Write(m_Initial.Get(),initial.data(),initial.size()*4);
 Run(nullptr,0,nullptr,nullptr);
}
ClothGpu::~ClothGpu(){if(m_Queue&&m_Fence&&m_Event&&m_Fence->GetCompletedValue()<m_FenceValue){m_Fence->SetEventOnCompletion(m_FenceValue,m_Event);WaitForSingleObject(m_Event,INFINITE);}if(m_Event)CloseHandle(m_Event);}
void ClothGpu::Teleport(const std::vector<std::array<float,3>>& positions){Run(&positions,0,nullptr,nullptr);}
void ClothGpu::Step(float seconds,const ClothSettings& settings,const std::vector<std::array<float,3>>& targets,const std::vector<std::array<float,3>>& targetNormals,
 const std::vector<ClothCapsule>& capsules,const std::vector<ClothBox>& boxes,int grab,const std::array<float,3>& grabPoint,std::vector<std::array<float,3>>& x){
 const size_t n=m_Particles;std::vector<float> packed(n*4,0.f);
 for(size_t i=0;i<n&&i<targets.size();++i)for(int c=0;c<3;++c)packed[i*4+c]=targets[i][c];Write(m_Target.Get(),packed.data(),packed.size()*4);
 std::fill(packed.begin(),packed.end(),0.f);for(size_t i=0;i<n&&i<targetNormals.size();++i)for(int c=0;c<3;++c)packed[i*4+c]=targetNormals[i][c];Write(m_TargetNormal.Get(),packed.data(),packed.size()*4);
 if(capsules.size()>m_CapsuleCapacity||!m_Capsules){m_CapsuleCapacity=std::max<size_t>(capsules.size(),8);m_Capsules=Make(m_CapsuleCapacity*32,true,false);}
 {std::vector<float> data(capsules.size()*8);for(size_t c=0;c<capsules.size();++c){for(int k=0;k<3;++k){data[c*8+k]=capsules[c].a[k];data[c*8+4+k]=capsules[c].b[k];}data[c*8+3]=capsules[c].radius;}Write(m_Capsules.Get(),data.data(),data.size()*4);}
 if(boxes.size()>m_BoxCapacity||!m_Boxes){m_BoxCapacity=std::max<size_t>(boxes.size(),8);m_Boxes=Make(m_BoxCapacity*64,true,false);}
 {std::vector<float> data(boxes.size()*16);for(size_t b=0;b<boxes.size();++b){for(int k=0;k<3;++k){data[b*16+k]=boxes[b].center[k];for(int a=0;a<3;++a)data[b*16+4*(a+1)+k]=boxes[b].axes[a][k];}for(int a=0;a<3;++a)data[b*16+4*(a+1)+3]=boxes[b].half[a];}Write(m_Boxes.Get(),data.data(),data.size()*4);}
 const float dt=seconds/float(settings.substeps);SettingsGpu s{};s.particles=std::uint32_t(n);s.capsules=std::uint32_t(capsules.size());s.boxes=std::uint32_t(boxes.size());s.buckets=std::uint32_t(m_Buckets);
 s.dt=dt;s.inverseDt2=1/(dt*dt);s.maxStretch=settings.maxStretch;s.thickness=settings.thickness;s.friction=settings.friction;s.keep=std::pow(1-settings.damping,dt*60);s.surfaceDepth=settings.surfaceDepth;s.selfDistance=settings.selfDistance;
 for(int c=0;c<3;++c){s.gravity[c]=settings.gravity[c];s.wind[c]=settings.wind[c];s.grabPoint[c]=grabPoint[c];}s.gravity[3]=settings.attachCompliance;s.wind[3]=(settings.wind[0]!=0||settings.wind[1]!=0||settings.wind[2]!=0)?1.f:0.f;s.grabPoint[3]=settings.grabCompliance;
 s.grab=grab;s.ground=settings.ground?1:0;s.groundHeight=settings.groundHeight;s.stretchColours=std::uint32_t(m_StretchColours.size());s.substeps=settings.substeps;s.colours=std::uint32_t(m_StretchColours.size()+m_BendColours.size());s.stretchCompliance=settings.stretchCompliance;s.bendCompliance=settings.bendCompliance;Write(m_Settings.Get(),&s,sizeof(s));
 Run(nullptr,seconds,&settings,&x);
}
void ClothGpu::Run(const std::vector<std::array<float,3>>* teleport,float seconds,const ClothSettings* settings,std::vector<std::array<float,3>>* x){
 auto& shared=Global();const size_t n=m_Particles;
 if(teleport){std::vector<float> data(n*12,0.f);void* mapped=nullptr;D3D12_RANGE all{0,SIZE_T(n*48)};Check(m_Initial->Map(0,&all,&mapped),"map");std::memcpy(data.data(),mapped,n*48);for(size_t i=0;i<n&&i<teleport->size();++i)for(int c=0;c<3;++c){data[i*4+c]=(*teleport)[i][c];data[n*4+i*4+c]=(*teleport)[i][c];}std::memcpy(mapped,data.data(),n*48);m_Initial->Unmap(0,nullptr);}
 Check(m_Allocator->Reset(),"allocator");Check(m_List->Reset(m_Allocator.Get(),nullptr),"list");auto* list=m_List.Get();
 auto transition=[&](ID3D12Resource* r,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&b);};
 const bool initial=!settings&&!teleport; // first run: X, Previous, V from m_Initial (V from its zeroed third block)
 if(initial||teleport){for(auto* r:{m_X.Get(),m_Previous.Get(),m_V.Get()})transition(r,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
  list->CopyBufferRegion(m_X.Get(),0,m_Initial.Get(),0,n*16);list->CopyBufferRegion(m_Previous.Get(),0,m_Initial.Get(),n*16,n*16);list->CopyBufferRegion(m_V.Get(),0,m_Initial.Get(),n*32,n*16);
  for(auto* r:{m_X.Get(),m_Previous.Get(),m_V.Get()})transition(r,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);}
 if(settings&&seconds>0){
  list->SetComputeRootSignature(shared.root.Get());list->SetPipelineState(shared.pipeline.Get());list->SetComputeRootConstantBufferView(1,m_Settings->GetGPUVirtualAddress());
  ID3D12Resource* uavs[6]={m_X.Get(),m_Previous.Get(),m_V.Get(),m_Temp.Get(),m_GridCount.Get(),m_GridItems.Get()};for(UINT i=0;i<6;++i)list->SetComputeRootUnorderedAccessView(2+i,uavs[i]->GetGPUVirtualAddress());
  ID3D12Resource* srvs[11]={m_Target.Get(),m_TargetNormal.Get(),m_Links.Get(),m_Capsules.Get(),m_Boxes.Get(),m_NeighbourOffsets.Get(),m_Neighbours.Get(),m_TriangleOffsets.Get(),m_TriangleItems.Get(),m_Triangles.Get(),m_Colours.Get()};for(UINT i=0;i<11;++i)list->SetComputeRootShaderResourceView(8+i,srvs[i]->GetGPUVirtualAddress());
  D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
  auto dispatch=[&](std::uint32_t pass,std::uint32_t first,std::uint32_t count){if(!count)return;const std::uint32_t constants[4]={pass,first,count,0};list->SetComputeRoot32BitConstants(0,4,constants,0);list->Dispatch((count+63)/64,1,1);list->ResourceBarrier(1,&sync);};
  const bool windy=settings->wind[0]!=0||settings->wind[1]!=0||settings->wind[2]!=0;const std::uint32_t particles=std::uint32_t(n);
  for(unsigned step=0;step<settings->substeps;++step){
   if(windy)dispatch(0,0,particles);dispatch(11,0,particles); // predict + tethers
   for(auto& c:m_StretchColours)dispatch(3,c.first,c.second);for(auto& c:m_BendColours)dispatch(3,c.first,c.second);for(auto& c:m_StretchColours)dispatch(4,c.first,c.second);
   if(settings->selfDistance>0){dispatch(5,0,particles);dispatch(6,0,std::uint32_t(m_Buckets));dispatch(7,0,particles);dispatch(8,0,particles);dispatch(12,0,particles);} // copy back + velocities
   else dispatch(13,0,particles);} // collisions + velocities
  transition(m_X.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);}
 else transition(m_X.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);
 list->CopyBufferRegion(m_Readback.Get(),0,m_X.Get(),0,n*16);transition(m_X.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);
 Check(list->Close(),"list");ID3D12CommandList* lists[]={list};m_Queue->ExecuteCommandLists(1,lists);Check(m_Queue->Signal(m_Fence.Get(),++m_FenceValue),"signal");
 if(m_Fence->GetCompletedValue()<m_FenceValue){Check(m_Fence->SetEventOnCompletion(m_FenceValue,m_Event),"fence");WaitForSingleObject(m_Event,INFINITE);}
 if(m_Device->GetDeviceRemovedReason()!=S_OK)throw std::runtime_error("GPU cloth: device removed");
 if(x){void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(n*16)};Check(m_Readback->Map(0,&read,&mapped),"readback");const float* p=static_cast<const float*>(mapped);x->resize(n);for(size_t i=0;i<n;++i)(*x)[i]={p[i*4],p[i*4+1],p[i*4+2]};D3D12_RANGE none{0,0};m_Readback->Unmap(0,&none);}
}
}
