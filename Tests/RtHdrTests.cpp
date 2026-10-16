// HDR output (C-5). With HDR on, the RT tone pass writes linear scRGB into an FP16 output:
// highlights exceed SDR white (paper white / 80), mid tones stay close to the SDR image, the
// display scaler passes the FP16 image through to an FP16 back buffer and the game UI is
// composited at paper white. SDR output stays 8-bit sRGB in [0, 1].
#include "Engine/gameplay/GameUiRenderer.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12DisplayScaler.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("HDR test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
// Mean green of a region; FP16 or UNORM8 (decoded to 0..1, sRGB left encoded).
static float Region(D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* image,D3D12_RESOURCE_STATES state,UINT x0,UINT y0,UINT x1,UINT y1){
    context.WaitForGpu();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,state,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));double sum=0;unsigned count=0;const bool half=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
    for(UINT y=y0;y<y1;++y){auto* row=static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch;for(UINT x=x0;x<x1;++x){float g=half?PackedVector::XMConvertHalfToFloat(reinterpret_cast<const PackedVector::HALF*>(row)[x*4+1]):row[x*4+1]/255.f;Need(std::isfinite(g)&&g>=0,"Invalid output");sum+=g;++count;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return float(sum/count);
}
static float Linear(float v){return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);}
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    // Left: a very bright emitter; right: a grey wall lit to mid tones.
    Scene scene;{SceneObject lamp;lamp.mesh=cube;lamp.material.baseColor={0,0,0,1};lamp.material.emissiveColor={60,60,60};lamp.transform.position={-1.2f,0,1};scene.Add(lamp);}
    {SceneObject wall;wall.mesh=cube;wall.material.baseColor={.5f,.5f,.5f,1};wall.material.roughness=.9f;wall.transform.position={1.2f,0,1};scene.Add(wall);}
    D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,2,false);renderer.SetExposureEV(0);
    D3D12DisplayScaler display(device);display.Resize(64,64,64,64);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    XMFLOAT3 eye{0,0,-3};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,1,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1.2f,1,.05f,100));
    auto dump=[&]{for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());if(SUCCEEDED(messages->GetMessage(i,message,&size))&&message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)std::cerr<<"D3D12: "<<message->pDescription<<'\n';}};
    auto run=[&](bool hdr,float& bright,float& mid){display.SetHdr(hdr,2.5f);renderer.SetHdr(hdr,200,1000);td.Format=hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;ComPtr<ID3D12Resource> back;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_PRESENT,nullptr,IID_PPV_ARGS(&back)));
        renderer.Prepare(device,context,scene);for(int i=0;i<6;++i)context.RenderRt(display.Source(),renderer,scene,vp,eye,false,&display,back.Get());
        bright=Region(device,context,back.Get(),D3D12_RESOURCE_STATE_PRESENT,14,28,20,36);mid=Region(device,context,back.Get(),D3D12_RESOURCE_STATE_PRESENT,44,28,50,36);return back;};
    float sdrBright=0,sdrMid=0,hdrBright=0,hdrMid=0;ComPtr<ID3D12Resource> hdrBack;try{run(false,sdrBright,sdrMid);hdrBack=run(true,hdrBright,hdrMid);}catch(...){dump();throw;}
    const float sdrMidNits=Linear(sdrMid)*200,hdrMidNits=hdrMid*80,hdrBrightNits=hdrBright*80;
    std::cout<<"SDR bright "<<sdrBright<<" mid "<<sdrMid<<" (~"<<sdrMidNits<<" nits at 200); HDR bright "<<hdrBrightNits<<" nits, mid "<<hdrMidNits<<" nits\n";
    Need(sdrBright<=1.f&&sdrBright>.95f,"SDR highlight not clipped to white");Need(hdrBrightNits>400&&hdrBrightNits<=1000.5f,"HDR highlight did not exceed SDR white up to the peak");
    Need(hdrMidNits>sdrMidNits*.6f&&hdrMidNits<sdrMidNits*1.6f,"HDR mid tones drifted from the SDR image");
    // UI composite in HDR: an opaque white panel lands at paper white (2.5).
    GameUiRenderer ui(device,context.Queue());ui.SetPaperWhiteScale(2.5f);std::map<std::string,GameUiNode> nodes;GameUiNode panel;panel.kind="panel";panel.rect={0,0,1280,720};panel.color={1,1,1,1};nodes["white"]=panel;ui.Prepare(nodes,64,64,{},{});
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){ui.Record(list,hdrBack.Get(),false);});const float uiValue=Region(device,context,hdrBack.Get(),D3D12_RESOURCE_STATE_PRESENT,30,30,34,34);
    std::cout<<"HDR UI white "<<uiValue<<'\n';Need(std::abs(uiValue-2.5f)<.05f,"HDR UI was not composited at paper white");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR&&std::string(message->pDescription).rfind("ID3D12CompatibilityDevice::ReflectSharedProperties",0)!=0)throw std::runtime_error(message->pDescription);}
    std::cout<<"HDR scRGB tone output, display pass-through, SDR clip and HDR UI composite passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
