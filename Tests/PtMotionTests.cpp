#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12Ser.h"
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
struct HistoryStats{double meanM=0;unsigned aged=0,valid=0;};
static HistoryStats History(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){context.WaitForGpu();auto* source=renderer.PtReservoirBuffer();const UINT64 bytes=48*48*64;auto buffer=Readback(device.GetDevice(),bytes);context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={source,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);list->CopyBufferRegion(buffer.Get(),0,source,renderer.PtReservoirSide()*bytes,bytes);std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);});void* mapped=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(buffer->Map(0,&range,&mapped));HistoryStats stats;for(unsigned pixel=0;pixel<48*48;++pixel){const auto* words=static_cast<const UINT*>(mapped)+pixel*16;float m=PackedVector::XMConvertHalfToFloat(static_cast<PackedVector::HALF>(words[5]>>16));if(m>0&&std::isfinite(m)){++stats.valid;stats.meanM+=m;stats.aged+=(words[11]&31)>0;}}D3D12_RANGE none{};buffer->Unmap(0,&none);if(stats.valid)stats.meanM/=stats.valid;return stats;}
static unsigned Transported(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){context.WaitForGpu();auto* source=renderer.PtRcMotionBuffer();const UINT64 bytes=48*48*16;auto buffer=Readback(device.GetDevice(),bytes);context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={source,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);list->CopyBufferRegion(buffer.Get(),0,source,renderer.PtReservoirSide()*bytes,bytes);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(buffer->Map(0,&range,&data));unsigned count=0;for(unsigned i=0;i<48*48;++i)count+=static_cast<float*>(data)[i*4+3]>1.5f;D3D12_RANGE none{};buffer->Unmap(0,&none);return count;}
int main(int argc,char** argv){try{
 bool quick=false,rough=false,wind=false,occlusion=false;for(int argument=1;argument<argc;++argument){quick|=std::string(argv[argument])=="--quick";rough|=std::string(argv[argument])=="--rough";wind|=std::string(argv[argument])=="--wind";occlusion|=std::string(argv[argument])=="--occlusion";}std::cout.setf(std::ios::unitbuf);ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(!quick);D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;D3D12CommandContext context(device);ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));
 auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));Scene room;auto wall=[&](XMFLOAT3 p,XMFLOAT3 scale){SceneObject o;o.mesh=cube;o.transform.position=p;o.transform.scale=scale;o.material.baseColor={.65f,.65f,.65f,1};o.material.roughness=rough?.65f:.2f;room.Add(o);};wall({0,-2,2},{8,.2f,8});wall({0,2,2},{8,.2f,8});wall({-4,0,2},{.2f,4,8});wall({4,0,2},{.2f,4,8});wall({0,0,6},{8,4,.2f});wall({0,0,1},occlusion?XMFLOAT3{3,4,.2f}:XMFLOAT3{1,1,1});if(wind)room.ObjectAt(5).material.windStrength=.25f;Light light;light.position={0,1,0};light.range=30;light.intensity=15;light.castsShadow=true;room.AddLight(light);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=48;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));XMFLOAT3 eye{0,0,-2};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,2,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.1f,300));
 auto run=[&](bool temporal){room.ObjectAt(5).transform.position.x=0;D3D12RtRenderer renderer(device);renderer.Prepare(device,context,room);renderer.Resize(48,48);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,4,false);renderer.SetReStirPtEnabled(context,true);renderer.SetGiPtTemporalEnabled(temporal);double energy=0;unsigned aged=0,transported=0;for(unsigned frame=0;frame<64;++frame){room.ObjectAt(5).transform.position.x=(occlusion?.8f:.2f)*std::sin(float(frame)*.09f);if(wind)renderer.AdvanceWind(1.f/60);context.RenderRt(target.Get(),renderer,room,vp,eye,false);if(frame>=16){energy+=Energy(device,context,renderer);aged+=History(device,context,renderer).aged;transported+=Transported(device,context,renderer);}}std::cout<<"Moving PT temporal="<<temporal<<" mean="<<energy/48<<" aged="<<aged<<" transported="<<transported<<'\n';Need(temporal?aged>100:aged==0,"Moving PT temporal history did not follow its enable setting");if(temporal&&rough)Need(transported>10,"No moving geometric endpoint was transported");return energy/48;};double reference=run(false),temporal=run(true);Need(std::abs(temporal-reference)/std::max(reference,.001)<.2,"Moving PT temporal energy differs by over 20%");context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}std::cout<<"Moving PT replay and geometric endpoint/suffix transport validation passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}



