// Emission and occlusion maps (C-1).
// 1) Primary hits: an emissive face whose map is red on the left half and black on the
//    right glows only on the left.
// 2) Light sampling: a wall lit only by an emissive panel receives light when the panel's
//    map is white and (almost) none when it is black.
// 3) Occlusion: a black AO map removes indirect diffuse but keeps direct light.
// 4) E999 v5 round-trips emission and occlusion fields.
#include "Engine/assets/E999File.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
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
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Material map test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
// Mean radiance of a pixel rectangle of the HDR radiance image.
static XMFLOAT3 Region(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer,UINT x0,UINT y0,UINT x1,UINT y1){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));XMFLOAT3 sum{0,0,0};unsigned count=0;
    for(UINT y=y0;y<y1;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);for(UINT x=x0;x<x1;++x){float c[3];for(int i=0;i<3;++i){c[i]=PackedVector::XMConvertHalfToFloat(row[x*4+i]);Need(std::isfinite(c[i])&&c[i]>=0,"Invalid radiance");}sum.x+=c[0];sum.y+=c[1];sum.z+=c[2];++count;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return {sum.x/count,sum.y/count,sum.z/count};
}
static std::shared_ptr<Texture> Solid(D3D12Device& device,D3D12CommandContext& context,std::array<std::uint8_t,3> left,std::array<std::uint8_t,3> right,TextureColorSpace space){
    std::vector<std::uint8_t> rgba;for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){auto& c=x<8?left:right;rgba.insert(rgba.end(),{c[0],c[1],c[2],255});}return std::make_shared<Texture>(device,context,16,16,rgba,space);}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    {// 4) E999 v5 round trip (CPU).
     ModelAsset asset;AssetMesh mesh;mesh.name="tri";for(auto p:std::vector<std::array<float,3>>{{0,0,0},{1,0,0},{0,1,0}}){AssetVertex v;v.position=p;mesh.vertices.push_back(v);}mesh.indices={0,1,2};asset.meshes.push_back(mesh);
     AssetMaterial m;m.name="lamp";m.emissive={1,.5f,.25f};m.emissiveStrength=40;m.emissiveTexture="glow.png";m.occlusionTexture="ao.png";m.occlusionStrength=.7f;asset.materials.push_back(m);AssetObject o;o.name="o";asset.objects.push_back(o);
     wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto file=std::filesystem::path(temp)/(L"e999-maps-"+std::to_wstring(GetCurrentProcessId())+L".E999");E999File::Save(file,asset);auto loaded=E999File::Load(file);std::filesystem::remove(file);
     const auto& r=loaded.materials[0];Need(r.emissive==m.emissive&&r.emissiveStrength==40&&r.emissiveTexture=="glow.png"&&r.occlusionTexture=="ao.png"&&r.occlusionStrength==.7f,"E999 v5 emission/occlusion did not round-trip");}
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    auto render=[&](Scene& scene,const XMFLOAT3& eye,const XMFLOAT3& at,unsigned frames,UINT x0,UINT y0,UINT x1,UINT y1){XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMLoadFloat3(&at),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.8f,1,.05f,100));
        renderer.Prepare(device,context,scene);XMFLOAT3 sum{0,0,0};for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);auto r=Region(device,context,renderer,x0,y0,x1,y1);sum.x+=r.x;sum.y+=r.y;sum.z+=r.z;}return XMFLOAT3{sum.x/frames,sum.y/frames,sum.z/frames};};
    // 1) Primary hit emission follows the map.
    {renderer.SetPathOptions(false,1,false);Scene scene;SceneObject o;o.mesh=cube;o.material.baseColor={0,0,0,1};o.material.emissiveColor={4,4,4};o.material.emissiveTexture=Solid(device,context,{255,0,0},{0,0,0},TextureColorSpace::SRGB);scene.Add(o);
     const XMFLOAT3 eye{0,0,-1.2f},at{0,0,0};const auto left=render(scene,eye,at,4,8,24,24,40),right=render(scene,eye,at,4,40,24,56,40);
     std::cout<<"emissive map left "<<left.x<<','<<left.y<<','<<left.z<<" right "<<right.x<<'\n';
     // Which half is "left" in UV depends on the cube's UV layout; one half glows red, the other not.
     const float bright=std::max(left.x,right.x),dark=std::min(left.x,right.x);Need(bright>2&&dark<.05f*bright,"Emission map was not applied at primary hits");Need(std::max(left.y,right.y)<.05f*bright,"Emission map colour was lost");}
    // 2) Light sampling uses the emission map: a black-mapped panel does not light the wall.
    renderer.SetPathOptions(true,2,false);
    auto lit=[&](std::array<std::uint8_t,3> panel,float emission=20){Scene scene;SceneObject wall;wall.mesh=cube;wall.material.baseColor={.8f,.8f,.8f,1};wall.material.roughness=.9f;wall.transform.position={0,0,1.5f};wall.transform.scale={4,4,.2f};scene.Add(wall);
        SceneObject lamp;lamp.mesh=cube;lamp.material.baseColor={0,0,0,1};lamp.material.emissiveColor={emission,emission,emission};lamp.material.emissiveTexture=Solid(device,context,panel,panel,TextureColorSpace::SRGB);lamp.transform.position={0,1.2f,.6f};lamp.transform.scale={.6f,.1f,.6f};scene.Add(lamp);
        return render(scene,{0,0,-1.5f},{0,0,1.5f},quick?32:16,16,40,48,56);};
    // The sky also lights the wall: compare against the same scene with a non-emissive panel.
    const auto white=lit({255,255,255}),black=lit({0,0,0}),baseline=lit({255,255,255},0);
    std::cout<<"wall lit by white-mapped panel "<<white.y<<", black-mapped "<<black.y<<", no emission "<<baseline.y<<'\n';
    Need(white.y-baseline.y>.05f,"Emissive panel did not light the wall");Need(std::abs(black.y-baseline.y)<.08f*(white.y-baseline.y),"Emissive light sampling ignored the emission map");
    // ReSTIR DI resamples with constant emission and applies the map to the final sample.
    renderer.SetReStirEnabled(device,context,true);
    const auto whiteDi=lit({255,255,255}),blackDi=lit({0,0,0}),baselineDi=lit({255,255,255},0);renderer.SetReStirEnabled(device,context,false);
    std::cout<<"ReSTIR DI: white-mapped "<<whiteDi.y<<", black-mapped "<<blackDi.y<<", no emission "<<baselineDi.y<<'\n';
    Need(whiteDi.y-baselineDi.y>.05f,"ReSTIR DI emissive panel did not light the wall");Need(std::abs(blackDi.y-baselineDi.y)<.08f*(whiteDi.y-baselineDi.y),"ReSTIR DI ignored the emission map");
    Need(std::abs(whiteDi.y-white.y)<.15f*white.y,"ReSTIR DI and NEE disagree on textured emission");
    // 3) Occlusion removes indirect diffuse but keeps direct light.
    auto shade=[&](bool occluded){Scene scene;SceneObject floor;floor.mesh=cube;floor.material.baseColor={.8f,.8f,.8f,1};floor.material.roughness=.9f;floor.transform.position={0,-1,0};floor.transform.scale={6,.2f,6};
        if(occluded){floor.material.occlusionTexture=Solid(device,context,{0,0,0},{0,0,0},TextureColorSpace::Linear);floor.material.occlusionStrength=1;}scene.Add(floor);
        SceneObject wall;wall.mesh=cube;wall.material.baseColor={.9f,.9f,.9f,1};wall.material.roughness=.9f;wall.transform.position={0,0,1.5f};wall.transform.scale={6,4,.2f};scene.Add(wall);
        Light light;light.position={0,.5f,1};light.range=20;light.intensity=30;scene.AddLight(light);
        return render(scene,{0,.5f,-2},{0,-1,0},quick?48:24,8,48,56,64);};
    const auto open=shade(false),closed=shade(true);
    std::cout<<"floor radiance no AO "<<open.y<<", black AO "<<closed.y<<'\n';
    Need(closed.y<open.y*.97f,"Occlusion map did not reduce indirect light");Need(closed.y>open.y*.3f,"Occlusion map removed direct light");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Emission/occlusion maps (primary, light sampling, indirect AO) and E999 v5 "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
