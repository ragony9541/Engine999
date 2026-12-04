#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "D3D12LightBaker.h"
#include "D3D12CommandContext.h"
#include "D3D12RtRenderer.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <iostream>
#include <stdexcept>
namespace e999 {
using Microsoft::WRL::ComPtr;
namespace {
void Check(HRESULT hr,const char* message){if(FAILED(hr))throw std::runtime_error(message);}
}
void D3D12LightBaker::SceneBounds(const Scene& scene,DirectX::XMFLOAT3& minimum,DirectX::XMFLOAT3& maximum){
 using namespace DirectX;XMVECTOR lo=XMVectorReplicate(1e30f),hi=XMVectorReplicate(-1e30f);bool any=false;
 for(const auto& object:scene.GetObjects()){if(!object.mesh)continue;XMFLOAT4X4 world=object.transform.hasWorldOverride?object.transform.worldOverride:object.transform.GetMatrix();const auto matrix=XMLoadFloat4x4(&world);
  const auto a=object.mesh->GetMinimum(),b=object.mesh->GetMaximum();for(unsigned c=0;c<8;++c){const auto p=XMVector3TransformCoord(XMVectorSet(c&1?b.x:a.x,c&2?b.y:a.y,c&4?b.z:a.z,1),matrix);lo=XMVectorMin(lo,p);hi=XMVectorMax(hi,p);}any=true;}
 if(!any)throw std::runtime_error("Light baking needs at least one mesh in the scene.");
 // Probes slightly inside the bounds see the scene; keep at least 1 m of height.
 XMStoreFloat3(&minimum,lo);XMStoreFloat3(&maximum,hi);maximum.y=std::max(maximum.y,minimum.y+1);
}
D3D12LightBaker::D3D12LightBaker(const D3D12Device& device,D3D12CommandContext& context,const Scene& scene,const Settings& settings):m_Device(device),m_Scene(scene),m_Settings(settings){
 if(settings.faceSize<4||settings.faceSize>128||settings.frames<1||settings.frames>1024||settings.bounces<1||settings.bounces>8)throw std::invalid_argument("Light bake: face 4..128, frames 1..1024, bounces 1..8.");
 DirectX::XMFLOAT3 lo,hi;SceneBounds(scene,lo,hi);
 // Inset the grid by half a probe spacing (at most a quarter of the extent) so boundary probes do not sit on walls.
 // Thin axes (room height) get at least 4 cells (BakeAxisSpacing); each axis is inset by half its own cell.
 const auto step=BakeAxisSpacing(lo,hi,settings.spacing);const float steps[3]={step.x,step.y,step.z};
 for(float* axis:{&lo.x,&lo.y,&lo.z}){const size_t i=axis==&lo.x?0:axis==&lo.y?1:2;float* top=i==0?&hi.x:i==1?&hi.y:&hi.z;const float inset=std::min(steps[i]*.5f,(*top-*axis)*.25f);*axis+=inset;*top-=inset;}
 m_Lighting=BakedLightingGrid(lo,hi,step,settings.maxProbes);
 const auto created=std::chrono::steady_clock::now();
 m_Renderer=std::make_unique<D3D12RtRenderer>(device);
 {wchar_t v[4]{};if(GetEnvironmentVariableW(L"E999_FRAME_PROFILE",v,4)>0&&v[0]!=L'0')std::cout<<"[light bake] RT renderer created in "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-created).count()<<" s\n"<<std::flush;}m_Renderer->Resize(settings.faceSize,settings.faceSize);m_Renderer->SetPathOptions(true,settings.bounces,false);
 m_Renderer->SetBloom(false,0);m_Renderer->SetFog(false,0,0);m_Renderer->SetAtmosphere(context,settings.sky);m_Renderer->SetHdri(context,settings.hdri,settings.hdriIntensity,settings.hdriRotation);m_Renderer->Prepare(device,context,m_Scene);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=settings.faceSize;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&m_Target)),"Light bake target allocation failed.");
}
D3D12LightBaker::~D3D12LightBaker()=default;
float D3D12LightBaker::Progress()const{const size_t total=m_Lighting.Count()*6;return total?float(m_Next)/float(total):1.f;}
void D3D12LightBaker::ReadFace(D3D12CommandContext& context,std::vector<DirectX::XMFLOAT3>& face){
 auto* image=m_Renderer->RadianceImage();const auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;m_Device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
 if(!m_Readback||m_Readback->GetDesc().Width<bytes){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  Check(m_Device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&m_Readback)),"Light bake readback allocation failed.");}
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION to{};to.pResource=m_Readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION from{};from.pResource=image;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(m_Readback->Map(0,&read,&mapped),"Light bake readback map failed.");const unsigned size=m_Settings.faceSize;face.resize(size_t(size)*size);
 for(unsigned y=0;y<size;++y){const auto* row=static_cast<const unsigned char*>(mapped)+layout.Offset+size_t(y)*layout.Footprint.RowPitch;
  for(unsigned x=0;x<size;++x){auto& out=face[size_t(y)*size+x];
   if(desc.Format==DXGI_FORMAT_R32G32B32A32_FLOAT){const float* p=reinterpret_cast<const float*>(row)+x*4;out={p[0],p[1],p[2]};}
   else if(desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT){const auto* p=reinterpret_cast<const DirectX::PackedVector::HALF*>(row)+x*4;out={DirectX::PackedVector::XMConvertHalfToFloat(p[0]),DirectX::PackedVector::XMConvertHalfToFloat(p[1]),DirectX::PackedVector::XMConvertHalfToFloat(p[2])};}
   else throw std::runtime_error("Light bake: unexpected RT radiance format.");}}
 D3D12_RANGE none{0,0};m_Readback->Unmap(0,&none);
}
bool D3D12LightBaker::Step(D3D12CommandContext& context,double budget){
 const auto start=std::chrono::steady_clock::now();
 while(!Done()){
  const size_t probe=m_Next/6;const unsigned face=unsigned(m_Next%6);const unsigned x=unsigned(probe%m_Lighting.nx),y=unsigned((probe/m_Lighting.nx)%m_Lighting.ny),z=unsigned(probe/(size_t(m_Lighting.nx)*m_Lighting.ny));
  DirectX::XMFLOAT3 forward,up;CubeFaceBasis(face,forward,up);Camera camera;camera.SetFov(90);camera.LookDirection(m_Lighting.Probe(x,y,z),forward,up);
  m_Renderer->SetAccumulationEnabled(false);m_Renderer->SetAccumulationEnabled(true);
  for(unsigned frame=0;frame<m_Settings.frames;++frame)context.RenderRt(m_Target.Get(),*m_Renderer,m_Scene,camera.GetViewProjection(1),camera.GetPosition(),true); // ReadFace waits once
  ReadFace(context,m_Faces[face]);++m_Next;
  if(face==5){const auto sh=ProjectCubeToSh(m_Faces,m_Settings.faceSize,m_Settings.clip);m_Lighting.red[probe]=sh[0];m_Lighting.green[probe]=sh[1];m_Lighting.blue[probe]=sh[2];}
  if(Done())m_Buried=RepairBuriedProbes(m_Lighting);
  if(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()>=budget)break;
 }
 return Done();
}
}
