#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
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
static std::array<UINT,3> GiStats(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
 context.WaitForGpu();auto* source=renderer.GiReservoirBuffer();auto bytes=source->GetDesc().Width;auto readback=Readback(device.GetDevice(),bytes);
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={source,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);list->CopyResource(readback.Get(),source);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&data));const auto* words=static_cast<const UINT*>(data);UINT w=renderer.InputWidth(),h=renderer.InputHeight(),blocks=(w+15)/16,pitch=blocks*((h+15)/16)*256;std::array<UINT,3> result{};
 for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x){UINT index=renderer.GiReservoirSide()*pitch+(y/16)*blocks*256+(x/16)*256+(y%16)*16+x%16;auto* r=words+index*8;UINT m=r[3]&255,age=(r[3]>>8)&255;if(m&&r[4]){++result[0];if(m>1)++result[1];if(age)++result[2];}}
 D3D12_RANGE none{0,0};readback->Unmap(0,&none);return result;
}
int main(int argc,char** argv){try{
 bool quick=argc>1&&std::string(argv[1])=="--quick";
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
 D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
 auto vertices=std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end());auto cube=std::make_shared<Mesh>(device,context,vertices,std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
 Scene room;auto wall=[&](XMFLOAT3 p,XMFLOAT3 scale){SceneObject o;o.mesh=cube;o.transform.position=p;o.transform.scale=scale;o.material.baseColor={.65f,.65f,.65f,1};o.material.roughness=1;room.Add(o);};wall({0,-2,2},{8,.2f,8});wall({0,2,2},{8,.2f,8});wall({-4,0,2},{.2f,4,8});wall({4,0,2},{.2f,4,8});wall({0,0,6},{8,4,.2f});wall({0,0,1},{1,1,1});Light light;light.position={0,1,0};light.range=30;light.intensity=15;light.castsShadow=true;room.AddLight(light);
 D3D12RtRenderer renderer(device);renderer.Prepare(device,context,room);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,5,false);renderer.SetReStirGiEnabled(context,true);renderer.SetGiPtTemporalEnabled(false);renderer.SetGiMotionSpatialEnabled(false);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 XMFLOAT3 eye{0,0,-2};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,2,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.1f,300));auto render=[&]{context.RenderRt(target.Get(),renderer,room,vp,eye,false);};
 double reference=0;for(UINT i=0;i<48;++i){room.ObjectAt(5).transform.position.x=.3f*std::sin(float(i)*.2f);render();reference+=Energy(device,context,renderer);}reference/=48;Need(GiStats(device,context,renderer)[1]==0,"Disabled reuse mixed neighbors");
 renderer.SetGiMotionSpatialEnabled(true);double spatial=0;UINT mixed=0;for(UINT i=0;i<48;++i){room.ObjectAt(5).transform.position.x=.3f*std::sin(float(i)*.2f);render();auto stats=GiStats(device,context,renderer);Need(stats[2]==0,"Moving GI reused temporal radiance");mixed+=stats[1];spatial+=Energy(device,context,renderer);}spatial/=48;
 Need(mixed>100&&renderer.GiMotionSpatialDispatchCount()>=48,"Moving GI did not actually combine current-frame neighbors");Need(std::abs(reference-spatial)/std::max(reference,.001)<.15,"Moving GI energy diverged by more than 15 percent");
 renderer.SetGiPtTemporalEnabled(true);for(UINT i=0;i<24;++i)render();Need(GiStats(device,context,renderer)[2]>0,"Stationary GI lost temporal reuse");room.ObjectAt(5).transform.position.x+=.5f;render();Need(GiStats(device,context,renderer)[2]==0,"Motion retained stale history");
 renderer.SetNrdEnabled(context,true);renderer.SetAdvancedVolume(true,.1f,.4f,.3f,3);renderer.SetFog(true,.02f,0);for(UINT i=0;i<8;++i){room.ObjectAt(5).transform.position.x+=.02f;render();Energy(device,context,renderer);}Need(renderer.NrdDispatchCount()>0,"NRD/volume coexistence did not execute");renderer.SetNrdEnabled(context,false);renderer.SetAdvancedVolume(false,.1f,.4f,.3f,3);renderer.SetFog(false,.02f,0);
 renderer.SetReStirGiEnabled(context,false);room.ObjectAt(5).transform.position={0,0,1};renderer.Prepare(device,context,room);render();room.ObjectAt(5).transform.rotation.y=.6f;render();auto probe=renderer.ProbeHistorySurface(context);Need(probe[0].w==6&&probe[1].w==6&&std::abs(probe[1].z+1)<.01&&std::abs(probe[0].x)> .4,"Previous rigid shading used current transform");
 auto asset=std::make_shared<ModelAsset>();AssetBone bone;bone.name="Root";for(UINT i=0;i<16;++i)bone.inverseBind[i]=i%5==0?1.f:0.f;asset->bones.push_back(bone);auto pose=std::make_shared<SkeletonPose>(asset);for(auto& v:vertices){v.joints[0]=0;v.weights[0]=1;}auto skin=std::make_shared<Mesh>(device,context,vertices,std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));room.ObjectAt(5).mesh=skin;room.ObjectAt(5).skeleton=pose;room.ObjectAt(5).transform.rotation.y=0;renderer.Prepare(device,context,room);render();XMStoreFloat4x4(&pose->matrices[0],XMMatrixRotationY(.6f));pose->normalMatrices[0]=pose->matrices[0];render();probe=renderer.ProbeHistorySurface(context);Need(probe[0].w==6&&probe[1].w==6&&std::abs(probe[1].z+1)<.01&&std::abs(probe[0].x)>.4,"Previous skin shading lost old deformed normal");
 context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"Motion-safe GI current-frame mixed pixels="<<mixed<<", reference="<<reference<<", spatial="<<spatial<<"; age rejection, stationary temporal, NRD/volume, previous rigid/skinned shading and "<<(quick?"debug-layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
