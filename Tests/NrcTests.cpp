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
    bool quick=argc>1&&std::string(argv[1])=="--quick";
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
    ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(!quick);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;
    ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));
    D3D12CommandContext context(device);auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    Scene room;auto wall=[&](XMFLOAT3 p,XMFLOAT3 scale){SceneObject o;o.mesh=cube;o.transform.position=p;o.transform.scale=scale;o.material.baseColor={.65f,.65f,.65f,1};o.material.roughness=1;room.Add(o);};
    wall({0,-2,2},{8,.2f,8});wall({0,2,2},{8,.2f,8});wall({-4,0,2},{.2f,4,8});wall({4,0,2},{.2f,4,8});wall({0,0,6},{8,4,.2f});wall({0,0,1},{1,1,1});
    Light light;light.position={0,1,0};light.range=30;light.intensity=15;light.castsShadow=true;room.AddLight(light);
    D3D12RtRenderer renderer(device);renderer.Prepare(device,context,room);renderer.Resize(48,48);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,8,false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=48;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    XMFLOAT3 eye{0,0,-2};XMFLOAT4X4 vp;auto camera=[&]{XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,2,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.1f,300));};camera();
    auto render=[&]{context.RenderRt(target.Get(),renderer,room,vp,eye,false);};
    double reference=0;for(unsigned i=0;i<32;++i){render();reference+=Energy(device,context,renderer);}reference/=32;
    renderer.SetNrcEnabled(context,true,16);double cached=0;UINT64 queries=0,records=0;
    for(unsigned i=0;i<96;++i){render();auto stats=Stats(device,context,renderer);queries+=stats[0];records+=stats[1];if(i>=64)cached+=Energy(device,context,renderer);}cached/=32;
    std::cout<<"NRC queries="<<queries<<" records="<<records<<" frames="<<renderer.NrcFrames()<<" reference="<<reference<<" cached="<<cached<<std::endl;
    Need(queries>0&&records>0&&renderer.NrcFrames()==96,"Actual NRC query/train not executed");Need(std::abs(cached-reference)/std::max(reference,.001)<.15,"NRC room energy differs by over 15%");
    auto* paths=renderer.NrcQueryPaths();auto pathReadback=Readback(device.GetDevice(),48*48*8);context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={paths,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);list->CopyBufferRegion(pathReadback.Get(),0,paths,0,48*48*8);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* pathData=nullptr;D3D12_RANGE pathRange{0,48*48*8};Check(pathReadback->Map(0,&pathRange,&pathData));auto* values=static_cast<const UINT*>(pathData);UINT terminated=0;for(UINT i=0;i<48*48;++i)terminated+=values[i*2+1]!=0xffffffff;D3D12_RANGE none{0,0};pathReadback->Unmap(0,&none);Need(terminated>0,"No image path terminated in NRC");std::cout<<"Image paths terminated="<<terminated<<std::endl;
    room.LightAt(0).intensity=.15f;double dark=0;for(unsigned i=0;i<64;++i){render();if(i>=48)dark+=Energy(device,context,renderer);}dark/=16;Need(dark<cached*.65,"NRC retained stale bright illumination after darkening");std::cout<<"Adapted dark energy="<<dark<<std::endl;room.LightAt(0).intensity=15;
    eye.x=.3f;camera();room.ObjectAt(5).transform.position.x=.4f;for(unsigned i=0;i<16;++i)render();Need(Energy(device,context,renderer)>0,"Moving NRC produced black output");
    renderer.SetNrdEnabled(context,true);render();Need(renderer.NrdDispatchCount()>0,"NRC+NRD did not run");renderer.SetNrdEnabled(context,false);
    renderer.SetReStirEnabled(device,context,true);renderer.SetReGirEnabled(context,true);render();Need(renderer.ReGirDispatchCount()>0,"NRC+DI/ReGIR did not run");renderer.SetReGirEnabled(context,false);renderer.SetReStirEnabled(device,context,false);
    renderer.SetPathOptions(true,1,false);auto before=renderer.NrcFrames();render();Need(renderer.NrcFrames()==before,"Depth1 should skip NRC");renderer.SetPathOptions(true,8,false);
    bool rejected=false;try{renderer.SetReStirGiEnabled(context,true);}catch(const std::invalid_argument&){rejected=true;}Need(rejected,"NRC/GI conflict not rejected");
    renderer.SetNrcEnabled(context,false);render();Need(renderer.NrcCounters()==nullptr,"NRC allocations survived disable");renderer.SetNrcEnabled(context,true,32);render();Need(Stats(device,context,renderer)[0]>0,"NRC re-enable failed");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> data(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());Check(messages->GetMessage(i,message,&size));if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR||message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)throw std::runtime_error(message->pDescription);}
    std::cout<<"NRC actual neural training/query/composite, movement, NRD, DI/ReGIR, toggle and validation passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}