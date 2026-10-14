#include "Engine/renderer/D3D12/D3D12DisplayScaler.h"
#include <d3d12sdklayers.h>
#include <vector>
#include <iostream>
#include <stdexcept>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT h){if(FAILED(h))throw std::runtime_error("Display test GPU failure.");}
int main(){try{
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(TRUE);
 D3D12Device device;auto* gpu=device.GetDevice();D3D12DisplayScaler display(device);auto cached=std::make_shared<std::vector<std::uint8_t>>(5*5*4,0);for(size_t i=0;i<25;++i){(*cached)[i*4+2]=128;(*cached)[i*4+3]=128;}
 ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;ComPtr<ID3D12Fence> fence;
 Check(gpu->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));Check(gpu->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));Check(list->Close());Check(gpu->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));UINT64 serial=0;
 auto run=[&](UINT rw,UINT rh,UINT width,UINT height,bool aspect,bool checker,bool overlay=false,int vectorMode=0){
  display.Resize(rw,rh,width,height);D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=height;desc.DepthOrArraySize=desc.MipLevels=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;
  ComPtr<ID3D12Resource> back;Check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&back)));
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;gpu->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
  desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;desc.Height=1;desc.Format=DXGI_FORMAT_UNKNOWN;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;heap.Type=D3D12_HEAP_TYPE_READBACK;
  ComPtr<ID3D12Resource> readback;Check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
  ViewportOverlay image;if(overlay){image.x=width/2-2;image.y=height/2-2;image.width=image.height=5;image.rgba.resize(5*5*4);for(size_t i=0;i<25;++i){image.rgba[i*4+2]=128;image.rgba[i*4+3]=128;}image.cachedPixels=cached;}if(vectorMode){auto points=std::make_shared<std::vector<ViewportOverlayVertex>>();float x=float(width/2),y=float(height/2);float corners[6][2]={{x-2,y-2},{x+3,y-2},{x-2,y+3},{x-2,y+3},{x+3,y-2},{x+3,y+3}};for(auto& point:corners){ViewportOverlayVertex v{{point[0],point[1]},{0,0,128.f/255,128.f/255},{-1,-1},{0,1}};if(vectorMode==2){for(float& c:v.color)c=1;v.uv[0]=v.uv[1]=.5f;}points->push_back(v);}image.vertices=points;if(vectorMode==3){image.width=image.height=0;image.rgba.clear();image.cachedPixels.reset();}}display.SetOverlay(std::move(image));
  Check(allocator->Reset());Check(list->Reset(allocator.Get(),nullptr));
  auto transition=[&](ID3D12Resource* resource,D3D12_RESOURCE_STATES a,D3D12_RESOURCE_STATES b){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,a,b};list->ResourceBarrier(1,&barrier);};
  transition(display.Source(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);
  const float color[4]={1,.5f,0,1};list->ClearRenderTargetView(display.Rtv(),color,0,nullptr);
  if(checker)for(UINT y=0;y<rh;++y)for(UINT x=0;x<rw;++x){float value=float((x+y)%2);const float c[4]={value,value,value,1};D3D12_RECT rectangle{LONG(x),LONG(y),LONG(x+1),LONG(y+1)};list->ClearRenderTargetView(display.Rtv(),c,1,&rectangle);}
  transition(display.Source(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COMMON);display.Record(list.Get(),back.Get(),aspect);
  transition(back.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);
  D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=back.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
  Check(list->Close());ID3D12CommandList* commands[]={list.Get()};device.GetCommandQueue()->ExecuteCommandLists(1,commands);Check(device.GetCommandQueue()->Signal(fence.Get(),++serial));
  HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!event)throw std::runtime_error("Fence event failure.");Check(fence->SetEventOnCompletion(serial,event));WaitForSingleObject(event,INFINITE);CloseHandle(event);
  void* mapped=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&mapped));
  auto pixel=[&](UINT x,UINT y){return static_cast<const unsigned char*>(mapped)+footprint.Offset+y*footprint.Footprint.RowPitch+x*4;};
  const auto* center=pixel(width/2,height/2);bool valid=center[0]>=250&&center[2]<=1;
  if(overlay)valid=center[0]>=126&&center[0]<=129&&center[1]>=92&&center[1]<=96&&center[2]>=127&&center[2]<=129;
  if(checker)valid=center[0]>=186&&center[0]<=190&&center[1]==center[0]&&center[2]==center[0];
  else {const auto* corner=pixel(0,0);const bool bars=aspect && uint64_t(rw)*height!=uint64_t(rh)*width;valid=valid&&(bars?(corner[0]==0&&corner[1]==0&&corner[2]==0):corner[0]>=250);}
  if(!valid){std::cerr<<"vector="<<vectorMode<<" center="<<int(center[0])<<","<<int(center[1])<<","<<int(center[2])<<" dims="<<width<<"x"<<height<<"\n";throw std::runtime_error("Display color/aspect/filter mismatch.");}D3D12_RANGE none{0,0};readback->Unmap(0,&none);
  std::cout<<rw<<'x'<<rh<<" -> "<<width<<'x'<<height<<" aspect="<<aspect<<" passed\n";
 };
 run(3840,2160,800,600,true,false);run(127,65,511,287,false,false);run(640,360,640,360,true,false);run(1,1,17,13,false,false);run(32,32,1,1,false,true);
 run(640,360,640,360,true,false,true);run(3840,2160,800,600,true,false,true);run(127,65,511,287,false,false,true);run(640,360,640,360,true,false,false);run(640,360,640,360,true,false,true);
 for(int i=0;i<6;++i)run(640,360,640,360,true,false,true);
 run(640,360,640,360,true,false,true,1);run(3840,2160,800,600,true,false,true,2);for(int i=0;i<6;++i)run(127,65,511,287,false,false,true,i%2+1);
 run(640,360,640,360,true,false,true,3);run(3840,2160,800,600,true,false,true,3);
 ComPtr<ID3D12InfoQueue> messages;Check(gpu->QueryInterface(IID_PPV_ARGS(&messages)));for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> data(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());Check(messages->GetMessage(i,message,&size));if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR||message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)throw std::runtime_error(message->pDescription);}
 return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
