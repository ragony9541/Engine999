#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12Ser.h"
#include "Engine/renderer/D3D12/D3D12Omm.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <iostream>
#include <stdexcept>
#include <cstring>
#include <cmath>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("SHaRC test D3D12 operation failed");}
static void Need(bool valid,const char* message){if(!valid)throw std::runtime_error(message);}
static ComPtr<ID3D12Resource> Readback(ID3D12Device* device,UINT64 bytes){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> result;Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&result)));return result;
}
static std::array<UINT,16> Stats(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
    context.WaitForGpu();auto* source=renderer.NrcCounters();Need(source!=nullptr,"Missing actual cache statistics buffer");
    auto result=Readback(device.GetDevice(),8);
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={source,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&b);list->CopyBufferRegion(result.Get(),0,source,0,8);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    std::array<UINT,16> values{};void* mapped=nullptr;D3D12_RANGE range{0,8};Check(result->Map(0,&range,&mapped));std::memcpy(values.data(),mapped,8);D3D12_RANGE none{0,0};result->Unmap(0,&none);return values;
}
static double Energy(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);auto buffer=Readback(device.GetDevice(),bytes);
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=buffer.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(buffer->Map(0,&read,&mapped));double sum=0;
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);
        for(UINT x=0;x<desc.Width;++x)for(UINT c=0;c<3;++c){float f=PackedVector::XMConvertHalfToFloat(row[x*4+c]);Need(std::isfinite(f)&&f>=0,"Nonfinite/negative cache radiance");sum+=f;}}
    D3D12_RANGE none{0,0};buffer->Unmap(0,&none);return sum/(double(desc.Width)*desc.Height*3);
}
int main(int argc,char** argv){try{
    std::cout.setf(std::ios::unitbuf);bool quick=argc>1&&std::string(argv[1])=="--quick";
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(!quick);
    D3D12Device device;if(!D3D12Omm::Supported(device.GetDevice()))return 77;D3D12CommandContext context(device);ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    Scene room;SceneObject backdrop;backdrop.mesh=cube;backdrop.transform.position={0,0,3};backdrop.transform.scale={6,6,.1f};backdrop.material.baseColor={.2f,.7f,.2f,1};room.Add(backdrop);
    std::vector<unsigned char> pixels(32*32*4,255);for(unsigned y=0;y<32;++y)for(unsigned x=0;x<32;++x)pixels[(y*32+x)*4+3]=((x/4+y/4)%2)?255:0;auto texture=std::make_shared<Texture>(device,context,32,32,pixels);
    SceneObject cutout;cutout.mesh=cube;cutout.transform.position={0,0,1};cutout.transform.scale={3,3,.1f};cutout.material.alphaMasked=true;cutout.material.alphaCutoff=.5f;cutout.material.albedoTexture=texture;cutout.material.baseColor={.8f,.2f,.1f,1};cutout.material.doubleSided=true;room.Add(cutout);
    Light light;light.position={0,1,-2};light.range=30;light.intensity=15;light.castsShadow=true;room.AddLight(light);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=48;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    XMFLOAT3 eye{0,0,-2};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,2,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.1f,300));
    auto measure=[&](D3D12RtRenderer& renderer){renderer.Resize(48,48);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(false,1,false);double mean=0;for(unsigned i=0;i<8;++i){context.RenderRt(target.Get(),renderer,room,vp,eye,false);mean+=Energy(device,context,renderer);}return mean/8;};
    std::cout<<"Reference alpha renderer\n";D3D12RtRenderer reference(device);reference.Prepare(device,context,room);double baseline=measure(reference);
    std::cout<<"Native OMM alpha renderer\n";D3D12RtRenderer renderer(device,true,6);renderer.Prepare(device,context,room);Need(renderer.OpacityMicromaps()>0,"No native OMM attached to renderer BLAS");double native=measure(renderer);std::cout<<"Reference="<<baseline<<" OMM="<<native<<"\n";Need(std::abs(native-baseline)/std::max(baseline,.001)<.01,"Native OMM changed reference alpha energy by over 1%");
    std::cout<<"OMM baseline="<<baseline<<" native="<<native<<" micromaps="<<renderer.OpacityMicromaps()<<"\n";
    renderer.SetSerEnabled(context,true);measure(renderer);Need(renderer.SerDispatches()==8,"OMM SER path did not dispatch");renderer.SetSerEnabled(context,false);
    renderer.SetNrdEnabled(context,true);renderer.SetReStirEnabled(device,context,true);renderer.SetReGirEnabled(context,true);measure(renderer);renderer.SetNrdEnabled(context,false);renderer.SetReStirEnabled(device,context,false);renderer.SetReGirEnabled(context,false);
    room.ObjectAt(1).material.uvScale={2,1};room.ObjectAt(1).material.alphaCutoff=.8f;room.ObjectAt(1).material.baseColor.w=.9f;Need(renderer.NeedsPrepare(room),"OMM material signature did not require a rebake");renderer.Prepare(device,context,room);/* A rebake must equal a fresh OMM bake of the changed material. (Not the any-hit reference: since 1.2.5 shadow rays
       read alpha at mip 2 while OMM bakes mip 0, so finer UV tiling differs by ~2.5% by design.) */
    D3D12RtRenderer fresh(device,true,6);fresh.Prepare(device,context,room);double modified=measure(renderer),modifiedFresh=measure(fresh);Need(std::abs(modified-modifiedFresh)/std::max(modifiedFresh,.001)<.001,("OMM material rebake failed: rebaked="+std::to_string(modified)+" fresh="+std::to_string(modifiedFresh)).c_str());
    room.ObjectAt(1).transform.position.x=.3f;measure(renderer);
    std::cout<<"OMM animated BLAS refit\n";room.ObjectAt(1).material.windStrength=.12f;renderer.Prepare(device,context,room);D3D12RtRenderer freshWind(device,true,6);freshWind.Prepare(device,context,room);renderer.AdvanceWind(.2f);freshWind.AdvanceWind(.2f);double wind=measure(renderer),windReference=measure(freshWind);Need(std::abs(wind-windReference)/std::max(windReference,.001)<.01,"OMM deformed BLAS refit changed alpha coverage");
    std::cout<<"OMM NRC and SHaRC tracing\n";renderer.SetPathOptions(true,3,false);renderer.SetNrcEnabled(context,true,16);for(unsigned i=0;i<16;++i)context.RenderRt(target.Get(),renderer,room,vp,eye,false);Need(renderer.NrcFrames()==16,"OMM NRC query/train failed");renderer.SetNrcEnabled(context,false);renderer.SetSharcEnabled(context,true,16);for(unsigned i=0;i<8;++i)context.RenderRt(target.Get(),renderer,room,vp,eye,false);Need(renderer.SharcDispatchCount()>0,"OMM SHaRC tracing failed");renderer.SetSharcEnabled(context,false);
    std::cout<<"OMM ReSTIR PT and Mega Geometry\n";renderer.SetReStirPtEnabled(context,true);context.RenderRt(target.Get(),renderer,room,vp,eye,false);Need(renderer.ReStirPtDispatchCount()>0,"OMM ReSTIR PT tracing failed");renderer.SetReStirPtEnabled(context,false);renderer.SetMegaGeometryEnabled(context,true);renderer.Prepare(device,context,room);context.RenderRt(target.Get(),renderer,room,vp,eye,false);Need(renderer.MegaGeometryClusters()>0&&renderer.OpacityMicromaps()>0,"Mixed CLAS/OMM scene failed");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Actual OMM BLAS traversal, alpha reference, material rebake, motion, SER/NRD/DI/ReGIR and validation passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}






