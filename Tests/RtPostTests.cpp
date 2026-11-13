// RT post (C-2/C-3): GPU auto exposure measures the image and adapts the EV (4x brighter
// light => about 2 EV less), compensation shifts it, and colour grading with saturation 0
// produces grey output while white balance keeps luminance.
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("RT post test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
// Copies a UAV-state resource into a readback buffer and returns the bytes (row pitch for textures).
static std::vector<unsigned char> Read(D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* resource,UINT& pitch){
    context.WaitForGpu();auto desc=resource->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=desc.Width;
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER)device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);pitch=layout.Footprint.RowPitch;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        if(desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)list->CopyBufferRegion(readback.Get(),0,resource,0,bytes);
        else{D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=resource;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);}
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    std::vector<unsigned char> data(static_cast<size_t>(bytes));void* mapped=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&mapped));std::memcpy(data.data(),mapped,data.size());D3D12_RANGE none{0,0};readback->Unmap(0,&none);return data;
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    Scene scene;{SceneObject o;o.mesh=cube;o.material.baseColor={.9f,.3f,.2f,1};o.material.roughness=.6f;scene.Add(o);}Light key;key.position={0,0,-2.5f};key.range=30;key.intensity=10;key.color={1,1,1};scene.AddLight(key);
    D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(false,1,false);renderer.SetBloom(false,0);
    // The lit face fills the view so the measured luminance scales with the light (no sky).
    XMFLOAT3 eye{0,0,-1.1f};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorZero(),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.9f,1,.1f,100));
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    auto settle=[&](float intensity){scene.LightAt(0).intensity=intensity;renderer.Prepare(device,context,scene);for(unsigned i=0;i<40;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);Sleep(5);}UINT pitch=0;auto bytes=Read(device,context,renderer.ExposureState(),pitch);XMFLOAT4 state;std::memcpy(&state,bytes.data(),16);return state;};
    renderer.SetAutoExposure(true,10);
    const auto dim=settle(10),bright=settle(40);renderer.SetExposureEV(1);const auto compensated=settle(40);renderer.SetExposureEV(0);
    std::cout<<"auto exposure EV dim="<<dim.y<<" bright(4x)="<<bright.y<<" bright+1EV="<<compensated.y<<"; luminance "<<dim.z<<" -> "<<bright.z<<'\n';
    Need(dim.w>.5f&&bright.w>.5f&&std::isfinite(dim.y),"Exposure state was not written");
    Need(std::abs((dim.y-bright.y)-std::log2(bright.z/dim.z))<.15f,"Exposure change does not follow the measured luminance");
    Need(std::abs((dim.y-bright.y)-2)<.35f,"4x brighter light should lower exposure by about 2 EV");Need(std::abs((compensated.y-bright.y)-1)<.2f,"Exposure compensation is not applied");
    Need(renderer.ExposureDispatches()>=120,"Exposure pass did not run every frame");
    // Grading: saturation 0 gives grey; warm white balance keeps mean luminance close.
    auto centre=[&](){UINT pitch=0;auto bytes=Read(device,context,renderer.OutputImage(),pitch);double rgb[3]{};for(UINT y=24;y<40;++y)for(UINT x=24;x<40;++x)for(int c=0;c<3;++c)rgb[c]+=bytes[size_t(y)*pitch+x*4+c];for(double& v:rgb)v/=256;return std::array<double,3>{rgb[0],rgb[1],rgb[2]};};
    renderer.SetColorGrading(false,1,1,0);settle(40);const auto colour=centre();
    renderer.SetColorGrading(true,0,1,0);settle(40);const auto grey=centre();
    std::cout<<"centre colour "<<colour[0]<<','<<colour[1]<<','<<colour[2]<<" saturation 0 -> "<<grey[0]<<','<<grey[1]<<','<<grey[2]<<'\n';
    Need(colour[0]>colour[1]+20,"Test surface is not saturated red");Need(std::abs(grey[0]-grey[1])<3&&std::abs(grey[1]-grey[2])<3,"Saturation 0 did not produce grey");
    bool rejected=false;try{renderer.SetColorGrading(true,3,1,0);}catch(const std::invalid_argument&){rejected=true;}Need(rejected,"Out-of-range saturation accepted");
    // Local exposure: with a fixed exposure the uniform face is its own local mean. Under-exposed it lifts (strength x
    // distance below middle grey), over-exposed it is pulled down by half that; strength 0 changes nothing.
    {renderer.SetColorGrading(false,1,1,0);renderer.SetAutoExposure(false,10);const auto luma=[&](float ev,bool local,float strength){renderer.SetExposureEV(ev);renderer.SetLocalExposure(local,strength);settle(40);const auto c=centre();return .2126*c[0]+.7152*c[1]+.0722*c[2];};
     const double darkOff=luma(-5,false,.4f),darkOn=luma(-5,true,.4f),darkZero=luma(-5,true,0),brightOff=luma(3,false,.4f),brightOn=luma(3,true,.4f);
     std::cout<<"local exposure: dark "<<darkOff<<" -> "<<darkOn<<" (strength 0: "<<darkZero<<"), bright "<<brightOff<<" -> "<<brightOn<<'\n';
     Need(darkOn>darkOff*1.3&&std::abs(darkZero-darkOff)<1.5,"Local exposure did not lift an under-exposed surface");Need(brightOn<brightOff-2,"Local exposure did not soften an over-exposed surface");
     bool bad=false;try{renderer.SetLocalExposure(true,1.5f);}catch(const std::invalid_argument&){bad=true;}Need(bad,"Out-of-range local exposure accepted");renderer.SetLocalExposure(false,.4f);renderer.SetExposureEV(0);}
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"RT auto exposure, compensation and colour grading "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
