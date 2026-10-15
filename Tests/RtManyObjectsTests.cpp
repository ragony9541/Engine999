// Large-scene capacity (A-4).
// 1) RT renders RT_MAX_OBJECTS instances whose material textures come from a shared,
//    deduplicated texture table: the visible object is the last one and its texture slot
//    differs from its object id, so per-object descriptor indexing would show the wrong colour.
// 2) Prepare rejects RT_MAX_OBJECTS+1 objects before building acceleration structures.
// 3) hierarchy::WorldTable/Validate stay linear for MaxSceneNodes nodes and detect cycles.
#include "Engine/authoring/Hierarchy.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/RtSceneLimits.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Many-object test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static XMFLOAT3 CenterRadiance(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;
    buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));XMFLOAT3 sum{0,0,0};unsigned count=0;
    for(UINT y=desc.Height/2-4;y<desc.Height/2+4;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);
        for(UINT x=UINT(desc.Width)/2-4;x<UINT(desc.Width)/2+4;++x){float c[3];for(UINT i=0;i<3;++i){c[i]=PackedVector::XMConvertHalfToFloat(row[x*4+i]);Need(std::isfinite(c[i])&&c[i]>=0,"Nonfinite/negative radiance");}sum.x+=c[0];sum.y+=c[1];sum.z+=c[2];++count;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return {sum.x/count,sum.y/count,sum.z/count};
}
static void HierarchyScale(){
    // Chains of depth 64: the old Find-based walk was O(N^2 * depth) here.
    std::vector<AuthoringObject> nodes(hierarchy::MaxSceneNodes);
    for(size_t i=0;i<nodes.size();++i){nodes[i].id=i+1;nodes[i].parent=(i%64)?i:0;nodes[i].position={1,0,0};}
    auto start=std::chrono::steady_clock::now();hierarchy::Validate(nodes);hierarchy::WorldTable worlds(nodes);XMFLOAT4X4 last;XMStoreFloat4x4(&last,worlds.World(nodes.back().id));
    for(auto& node:nodes)worlds.World(node.id);
    const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    std::cout<<hierarchy::MaxSceneNodes<<" hierarchy nodes validated and resolved in "<<seconds<<" s\n";
    Need(std::abs(last._41-64)<1e-3f,"WorldTable did not compose the parent chain");Need(seconds<2,"Hierarchy resolution is not linear");
    XMFLOAT4X4 single;XMStoreFloat4x4(&single,hierarchy::World(nodes,nodes.back().id));Need(std::abs(single._41-last._41)<1e-4f,"WorldTable disagrees with hierarchy::World");
    nodes[0].parent=64;bool cycle=false;try{hierarchy::Validate(nodes);}catch(const std::runtime_error&){cycle=true;}Need(cycle,"Hierarchy cycle was accepted");
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    HierarchyScale();
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    // 64 solid textures shared by every object; slot order follows first use.
    std::vector<std::shared_ptr<Texture>> textures;
    for(unsigned i=0;i<64;++i){std::uint8_t r=i==37?255:0,g=i==37?0:255,b=i==37?0:uint8_t(i*4);std::vector<std::uint8_t> rgba;for(unsigned p=0;p<16;++p)rgba.insert(rgba.end(),{r,g,b,255});textures.push_back(std::make_shared<Texture>(device,context,4,4,rgba,TextureColorSpace::Linear));}
    Scene scene;const unsigned count=RT_MAX_OBJECTS;
    for(unsigned i=0;i<count;++i){SceneObject o;o.mesh=cube;o.material.roughness=.6f;o.material.baseColor={1,1,1,1};
        if(i+1==count){o.material.albedoTexture=textures[37];o.transform.position={0,0,0};}
        else{o.material.albedoTexture=textures[i%64==37?0:i%64];o.transform.position={float(i%256)*1.5f-190,float((i/256)%16)*1.5f+30,float(i/4096)*1.5f+40};o.transform.scale={.4f,.4f,.4f};}
        scene.Add(o);}
    Need(scene.GetObjects().size()==count,"Scene did not keep every object");
    Light key;key.position={0,0,-2.5f};key.range=20;key.intensity=20;scene.AddLight(key);
    D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(false,1,false);
    XMFLOAT3 eye{0,0,-3};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.6f,1,.1f,500));
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    auto start=std::chrono::steady_clock::now();renderer.Prepare(device,context,scene);context.WaitForGpu();
    const double prepare=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    XMFLOAT3 colour{0,0,0};for(unsigned frame=0;frame<16;++frame){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);auto c=CenterRadiance(device,context,renderer);colour.x+=c.x;colour.y+=c.y;colour.z+=c.z;}
    // CPU recording cost of a static 65536-object frame (object constants, TLAS refit check).
    double record=0;for(unsigned frame=0;frame<32;++frame){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);record+=context.GetLastCpuRecordMilliseconds();}record/=32;
    // One moving object must not cost a full-scene update.
    double moving=0;for(unsigned frame=0;frame<32;++frame){scene.ObjectAt(5).transform.position.x+=.01f;context.RenderRt(target.Get(),renderer,scene,vp,eye,false);moving+=context.GetLastCpuRecordMilliseconds();}moving/=32;
    // Application calls NeedsPrepare every frame before recording.
    auto check=std::chrono::steady_clock::now();bool rebuild=false;for(unsigned frame=0;frame<32;++frame)rebuild|=renderer.NeedsPrepare(scene);const double needs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-check).count()/32;
    Need(!rebuild,"A moved object forced an acceleration-structure rebuild");
    std::cout<<count<<" RT objects prepared in "<<prepare<<" s; CPU record static "<<record<<" ms, one moving "<<moving<<" ms, NeedsPrepare "<<needs<<" ms; centre radiance "<<colour.x<<','<<colour.y<<','<<colour.z<<'\n';
    Need(record<2&&moving<2&&needs<1,"Per-frame CPU cost of a 65536-object scene regressed");
    Need(colour.x>.01f,"Visible object is unlit");Need(colour.x>4*colour.y&&colour.x>4*colour.z,"Visible object sampled the wrong texture-table slot");
    Scene over=scene;{SceneObject o;o.mesh=cube;over.Add(o);}bool rejected=false;
    try{renderer.Prepare(device,context,over);}catch(const std::runtime_error& e){rejected=std::string(e.what()).find(std::to_string(RT_MAX_OBJECTS))!=std::string::npos;}
    Need(rejected,"RT accepted more than RT_MAX_OBJECTS objects");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"RT "<<RT_MAX_OBJECTS<<" objects, shared texture table, object limit and linear hierarchy "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
