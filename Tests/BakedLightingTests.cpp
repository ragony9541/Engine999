// Baked lighting (high preset): SH projection of cube captures, file round trip, probe grid, an RT
// bake next to a red emissive wall (the probe's +X irradiance is red), and the raster renderer
// lighting a face from a baked volume instead of the environment irradiance (debug layer on).
#include "Engine/renderer/D3D12/D3D12LightBaker.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Baked lighting test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static std::vector<unsigned char> Pixels(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* target){
    context.WaitForGpu();auto desc=target->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={target,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=target;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&data));const size_t row=size_t(desc.Width)*4;std::vector<unsigned char> pixels(row*desc.Height);
    for(UINT y=0;y<desc.Height;++y)std::memcpy(pixels.data()+y*row,static_cast<unsigned char*>(data)+footprint.Offset+y*footprint.Footprint.RowPitch,row);D3D12_RANGE none{0,0};readback->Unmap(0,&none);return pixels;
}
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    // CPU: SH projection.
    {const unsigned size=16;std::array<std::vector<DirectX::XMFLOAT3>,6> uniform;for(auto& face:uniform)face.assign(size*size,{1,1,1});auto sh=ProjectCubeToSh(uniform,size);
     Need(std::abs(sh[0].x-1)<.02f&&std::abs(sh[0].y)+std::abs(sh[0].z)+std::abs(sh[0].w)<.02f,"Uniform radiance is not irradiance/pi = 1");
     std::array<std::vector<DirectX::XMFLOAT3>,6> sky;for(unsigned f=0;f<6;++f)sky[f].assign(size*size,f==2?DirectX::XMFLOAT3{1,1,1}:DirectX::XMFLOAT3{0,0,0});sh=ProjectCubeToSh(sky,size);
     const float up=sh[0].x+sh[0].z,down=sh[0].x-sh[0].z;std::cout<<"+Y face only: up "<<up<<" down "<<down<<'\n';Need(up>.35f&&down<.05f,"+Y capture does not light upward normals");
     for(unsigned f=0;f<6;++f){DirectX::XMFLOAT3 forward,u;CubeFaceBasis(f,forward,u);const auto d=CubeTexelDirection(f,size/2,size/2,size);Need(d.x*forward.x+d.y*forward.y+d.z*forward.z>.99f,"Cube face centre direction wrong");}
     auto grid=BakedLightingGrid({0,0,0},{10,2,10},2);Need(grid.nx==6&&grid.ny==2&&grid.nz==6,"Probe grid spacing wrong");
     for(size_t i=0;i<grid.Count();++i){grid.red[i]={float(i),.1f,.2f,.3f};grid.green[i]={1,0,0,0};grid.blue[i]={2,0,0,0};}
     wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const auto file=std::filesystem::path(temp)/(L"e999-baked-"+std::to_wstring(GetCurrentProcessId())+L".e999light");grid.Save(file);const auto loaded=BakedLighting::Load(file);std::filesystem::remove(file);
     Need(loaded.nx==6&&loaded.red[7].x==7&&loaded.blue[3].x==2,"Baked lighting file round trip failed");
     const auto value=loaded.Evaluate(loaded.Probe(1,0,0),{0,1,0});Need(std::abs(value.y-1)<1e-4f&&std::abs(value.z-2)<1e-4f,"CPU evaluation wrong");
     // Buried probes: a black probe inside a lit grid takes its neighbours' light; lit probes stay.
     auto lit=BakedLightingGrid({0,0,0},{4,4,4},2);for(size_t i=0;i<lit.Count();++i)lit.red[i]=lit.green[i]=lit.blue[i]={1,0,0,0};const size_t centre=1+3*(1+3*1);lit.red[centre]=lit.green[centre]=lit.blue[centre]={0,0,0,0};
     const unsigned repaired=RepairBuriedProbes(lit);Need(repaired==1&&std::abs(lit.red[centre].x-1)<1e-4f&&lit.red[0].x==1,"Buried probe repair wrong");
     // A probe inside a machine sees only back faces: 8% of a uniformly lit neighbourhood (the 3%-of-brightest
     // test alone kept it) is buried; a dim probe beside one bright lamp probe (median of the rest dim) is not.
     lit.red[centre]=lit.green[centre]=lit.blue[centre]={.08f,0,0,0};Need(RepairBuriedProbes(lit)==1&&std::abs(lit.red[centre].x-1)<1e-4f,"Probe at 8% of lit neighbours not repaired");
     auto lamp=BakedLightingGrid({0,0,0},{4,4,4},2);for(size_t i=0;i<lamp.Count();++i)lamp.red[i]=lamp.green[i]=lamp.blue[i]={.05f,0,0,0};lamp.red[0]=lamp.green[0]=lamp.blue[0]={1,0,0,0};
     lamp.red[centre]=lamp.green[centre]=lamp.blue[centre]={.07f,0,0,0};Need(RepairBuriedProbes(lamp)==0&&lamp.red[centre].x==.07f,"Dim probe beside a lamp was treated as buried");
     // Stale bake: Zero Day's old bake (z -6.74..-0.43, 5 probes) after the model moved +4.6 m in z is detected; the
     // re-bake (z -2.15..4.17) and the half-cell inset of a normal bake are accepted.
     BakedLighting old;old.minimum={-31.39f,.43f,-6.74f};old.maximum={43.41f,3.f,-.43f};old.nx=39;old.ny=5;old.nz=5;
     Need(!BakeCoversScene(old,{-32.75f,-.37f,-2.94f},{43.63f,3.41f,4.96f}),"Bake that misses the moved scene was accepted");
     BakedLighting fresh=old;fresh.minimum={-31.96f,.05f,-2.15f};fresh.maximum={42.84f,2.62f,4.17f};
     Need(BakeCoversScene(fresh,{-32.75f,-.37f,-2.94f},{43.63f,3.41f,4.96f}),"Fresh bake reported as not covering its scene");}
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
    D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    // RT bake: a red emissive wall at +X, a grey floor; the probe between them sees red towards +X.
    if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){
     Scene room;{SceneObject floor;floor.mesh=cube;floor.transform.scale={6,.1f,6};floor.transform.position={0,-.05f,0};floor.material.baseColor={.5f,.5f,.5f,1};room.Add(floor);}
     {SceneObject wall;wall.mesh=cube;wall.transform.scale={.1f,3,6};wall.transform.position={3,1.5f,0};wall.material.baseColor={0,0,0,1};wall.material.emissiveColor={8,0,0};room.Add(wall);}
     D3D12LightBaker::Settings settings;settings.spacing=2.5f;settings.faceSize=8;settings.frames=8;settings.maxProbes=64;
     const auto begin=std::chrono::steady_clock::now();D3D12LightBaker baker(device,context,room,settings);unsigned steps=0;while(!baker.Step(context,50))++steps;
     const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();const auto& result=baker.Result();
     const auto probe=result.Probe(result.nx-1,result.ny/2,result.nz/2);const auto towards=result.Evaluate(probe,{1,0,0}),away=result.Evaluate(probe,{-1,0,0});
     std::cout<<"bake "<<result.nx<<'x'<<result.ny<<'x'<<result.nz<<" probes in "<<seconds<<" s ("<<steps<<" steps); towards wall "<<towards.x<<','<<towards.y<<" away "<<away.x<<'\n';
     Need(towards.x>away.x*2&&towards.x>towards.y*3,"Baked probes do not see the red wall at +X");Need(baker.Progress()==1,"Bake progress not complete");
     // Vertical axis and the other horizontal axis: a green emissive ceiling lights upward normals (ceiling light
     // must not land on ceilings), a blue wall at +Z lights +Z normals.
     Scene hall;{SceneObject floor;floor.mesh=cube;floor.transform.scale={6,.1f,6};floor.transform.position={0,-.05f,0};floor.material.baseColor={.5f,.5f,.5f,1};hall.Add(floor);}
     {SceneObject ceiling;ceiling.mesh=cube;ceiling.transform.scale={6,.1f,6};ceiling.transform.position={0,3.05f,0};ceiling.material.baseColor={0,0,0,1};ceiling.material.emissiveColor={0,8,0};hall.Add(ceiling);}
     {SceneObject wall;wall.mesh=cube;wall.transform.scale={6,3,.1f};wall.transform.position={0,1.5f,3};wall.material.baseColor={0,0,0,1};wall.material.emissiveColor={0,0,8};hall.Add(wall);}
     D3D12LightBaker hallBaker(device,context,hall,settings);while(!hallBaker.Step(context,50)){}
     const auto& lit=hallBaker.Result();const auto centre=lit.Probe(lit.nx/2,lit.ny/2,lit.nz/2);
     const auto up=lit.Evaluate(centre,{0,1,0}),down=lit.Evaluate(centre,{0,-1,0}),front=lit.Evaluate(centre,{0,0,1}),back=lit.Evaluate(centre,{0,0,-1});
     std::cout<<"ceiling bake: up "<<up.y<<" down "<<down.y<<"; +Z wall: front "<<front.z<<" back "<<back.z<<'\n';
     Need(up.y>down.y*2,"Baked probes put ceiling light on downward normals (vertical axis flipped)");
     Need(front.z>back.z*2,"Baked probes do not see the blue wall at +Z");
    }else std::cout<<"RT bake skipped: DXR 1.1 unavailable\n";
    // Raster: a red baked volume lights the face red; without it the face uses the white environment.
    {const UINT size=128;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=size;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
     ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
     D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
     Scene scene;{SceneObject o;o.mesh=cube;o.material.baseColor={.8f,.8f,.8f,1};o.material.roughness=1;o.material.metallic=0;scene.Add(o);}
     Camera camera;camera.LookAt({0,0,-1.6f},{0,0,0});const float clear[4]={0,0,0,1};
     D3D12Pipeline pipeline(device,size,size);pipeline.SetTaaEnabled(false);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);pipeline.SetAutoExposureEnabled(false);pipeline.SetSceneLighting(1,0);pipeline.SetSsaoEnabled(false);pipeline.SetGtaoEnabled(false);
     auto face=[&]{for(int frame=0;frame<4;++frame)context.RenderScene(target.Get(),rtv,clear,pipeline,scene,camera.GetViewProjection(1),camera.GetPosition());auto pixels=Pixels(device,context,target.Get());std::array<double,3> sum{};unsigned n=0;
      for(UINT y=54;y<74;++y)for(UINT x=54;x<74;++x){for(int c=0;c<3;++c)sum[c]+=pixels[(size_t(y)*size+x)*4+c];++n;}return std::array<double,3>{sum[0]/n,sum[1]/n,sum[2]/n};};
     const auto environment=face();
     auto lighting=BakedLightingGrid({-2,-2,-2},{2,2,2},2);for(size_t i=0;i<lighting.Count();++i){lighting.red[i]={1.2f,0,0,0};lighting.green[i]={.05f,0,0,0};lighting.blue[i]={.05f,0,0,0};}
     context.WaitForGpu();pipeline.SetBakedLighting(device,&lighting);Need(pipeline.HasBakedLighting(),"Baked lighting not enabled");const auto baked=face();
     context.WaitForGpu();pipeline.SetBakedLighting(device,nullptr);const auto cleared=face();
     std::cout<<"raster face: environment "<<environment[0]<<','<<environment[1]<<" baked "<<baked[0]<<','<<baked[1]<<" cleared "<<cleared[0]<<','<<cleared[1]<<'\n';
     Need(baked[0]>baked[1]+60,"Raster did not use the baked volume");Need(std::abs(cleared[0]-environment[0])<3&&std::abs(cleared[1]-environment[1])<3,"Clearing baked lighting did not restore the environment");}
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Baked lighting: SH projection, file, grid, RT bake direction, raster baked volume passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
