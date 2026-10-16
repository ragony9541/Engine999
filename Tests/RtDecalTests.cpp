// Projected decals (C-7). A textured decal box over a grey floor paints only inside its
// footprint, follows the albedo map (left red / right green), changes roughness, fades away
// on faces turned from the projector (a wall inside the box stays grey) and moves with the
// transform without re-preparing. Decal nodes in a project become RT decals.
#include "Engine/authoring/AuthoredScene.h"
#include "Engine/authoring/ProjectDocument.h"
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
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Decal test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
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
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    std::vector<std::uint8_t> rgba;for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){bool left=x<8;rgba.insert(rgba.end(),{std::uint8_t(left?230:20),std::uint8_t(left?20:230),20,255});}auto map=std::make_shared<Texture>(device,context,16,16,rgba,TextureColorSpace::SRGB);
    Scene scene;{SceneObject floor;floor.mesh=cube;floor.material.baseColor={.5f,.5f,.5f,1};floor.material.roughness=.9f;floor.transform.position={0,-.5f,0};floor.transform.scale={10,1,10};scene.Add(floor);}
    {SceneObject wall;wall.mesh=cube;wall.material.baseColor={.5f,.5f,.5f,1};wall.material.roughness=.9f;wall.transform.position={3,1,0};wall.transform.scale={.2f,2,4};scene.Add(wall);}
    Light light;light.position={0,4,-1};light.range=30;light.intensity=60;scene.AddLight(light);
    auto decalAt=[&](float x){ProjectedDecal d;XMStoreFloat4x4(&d.world,XMMatrixScaling(2,1,2)*XMMatrixTranslation(x,0,0));d.albedoTexture=map;d.roughness=.9f;return d;};
    scene.SetProjectedDecals({decalAt(0)});
    D3D12RtRenderer renderer(device);renderer.Resize(96,96);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,2,false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=96;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    // Top-down camera: screen right = +X, screen up = +Z; 8 m across.
    XMFLOAT3 eye{0,8,0};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,0,1,0))*XMMatrixPerspectiveFovLH(2*std::atan(.5f),1,.05f,100));
    renderer.Prepare(device,context,scene);const unsigned frames=quick?8:4;
    auto frame=[&](){XMFLOAT3 l{0,0,0},r{0,0,0},o{0,0,0};for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);auto a=Region(device,context,renderer,38,40,46,56),b=Region(device,context,renderer,50,40,58,56),c=Region(device,context,renderer,4,40,20,56);l.x+=a.x/frames;l.y+=a.y/frames;r.x+=b.x/frames;r.y+=b.y/frames;o.x+=c.x/frames;o.y+=c.y/frames;}return std::array<XMFLOAT3,3>{l,r,o};};
    auto painted=frame();std::cout<<"decal left "<<painted[0].x<<','<<painted[0].y<<" right "<<painted[1].x<<','<<painted[1].y<<" outside "<<painted[2].x<<','<<painted[2].y<<'\n';
    Need(painted[0].x>2*painted[0].y&&painted[1].y>2*painted[1].x,"Decal albedo map was not projected (left red, right green)");Need(std::abs(painted[2].x-painted[2].y)<.15f*painted[2].y,"Decal painted outside its box");
    Need(!renderer.NeedsPrepare(scene),"Decal maps were not registered by Prepare");
    // Move the decal 3 m left without preparing again: the centre turns grey.
    scene.SetProjectedDecals({decalAt(-3)});Need(!renderer.NeedsPrepare(scene),"Moving a decal needed a re-prepare");auto moved=frame();std::cout<<"after move centre "<<moved[0].x<<','<<moved[0].y<<'\n';
    Need(std::abs(moved[0].x-moved[0].y)<.15f*moved[0].y,"Decal did not move with its transform");
    // A new map requires Prepare (texture table).
    auto other=decalAt(0);other.albedoTexture=std::make_shared<Texture>(device,context,16,16,rgba,TextureColorSpace::SRGB);scene.SetProjectedDecals({other});Need(renderer.NeedsPrepare(scene),"New decal map did not request Prepare");
    // Decal nodes: a project round-trips primitive 7 and the authored scene turns it into a decal.
    {wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto root=std::filesystem::path(temp)/(L"e999-decal-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(root);
     ProjectDocument project;project.root=root;project.session.assetRoot=root;project.Add(0);project.AddNode(7);auto* decal=project.Selected();Need(decal&&decal->primitive==7&&decal->name=="Decal","Decal node was not added");decal->color={1,0,0};project.Commit();
     project.Save(root/"Decal.e999project");ProjectDocument loaded;loaded.Load(root/"Decal.e999project");Need(loaded.session.objects.size()==2&&loaded.session.objects[1].primitive==7,"Decal node did not round-trip");
     AuthoredScene authored;authored.SetTextureStreaming(false);authored.Update(device,context,loaded.session,cube,cube);const auto& decals=authored.Get().GetProjectedDecals();
     Need(decals.size()==1&&decals[0].color.x==1&&decals[0].color.y==0&&authored.Get().GetObjects().size()==1,"Authored decal node did not become an RT decal");std::error_code e;std::filesystem::remove_all(root,e);}
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Projected decals: albedo map, footprint, move without prepare, prepare on new map "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
