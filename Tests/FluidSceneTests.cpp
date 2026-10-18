// NVIDIA Flow fluids through the engine path (FluidSimulation + FluidPass) in Raster and RT:
// a burning emitter above a floor is simulated for a number of frames inside the renderers'
// own command lists and composited before tone mapping. Checks per renderer:
//  - the plume changes the final image (emitter vs. no emitter),
//  - a wall between camera and emitter hides it (scene depth occludes the fluid),
//  - fluid.clear (Reset) removes it again, and the debug layer reports no errors.
// Arguments: --frames N (default 90), --dump folder (BMPs of each case).
#include "Engine/fluid/FluidSimulation.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Fluid scene test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
constexpr UINT Size=256;
static std::vector<float> Read(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* image){
 context.WaitForGpu();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));std::vector<float> rgb(size_t(Size)*Size*3);
 for(UINT y=0;y<Size;++y){auto* row=static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch;for(UINT x=0;x<Size;++x)for(int c=0;c<3;++c)rgb[(size_t(y)*Size+x)*3+c]=row[x*4+c]/255.f;}
 D3D12_RANGE none{0,0};readback->Unmap(0,&none);return rgb;
}
// Share of pixels that differ by more than 4/255 in any channel.
static double Changed(const std::vector<float>& a,const std::vector<float>& b){size_t n=0;for(size_t p=0;p<size_t(Size)*Size;++p){bool d=false;for(int c=0;c<3;++c)d|=std::fabs(a[p*3+c]-b[p*3+c])>4.f/255;n+=d;}return double(n)/(double(Size)*Size);}
static void Bmp(const std::filesystem::path& path,const std::vector<float>& rgb){
 std::ofstream out(path,std::ios::binary);const std::uint32_t row=Size*3,size=54+row*Size;unsigned char h[54]={'B','M'};auto put=[&](int at,std::uint32_t v){for(int k=0;k<4;++k)h[at+k]=static_cast<unsigned char>(v>>(8*k));};
 put(2,size);put(10,54);put(14,40);put(18,Size);put(22,Size);h[26]=1;h[28]=24;put(34,row*Size);out.write(reinterpret_cast<char*>(h),54);
 for(UINT y=Size;y-->0;)for(UINT x=0;x<Size;++x)for(int c=2;c>=0;--c)out.put(static_cast<char>(static_cast<unsigned char>(std::lround(255*rgb[(size_t(y)*Size+x)*3+c]))));
}
int main(int argc,char** argv){try{
 unsigned frames=90;std::filesystem::path dump;std::cout.setf(std::ios::unitbuf);
 for(int k=1;k<argc;++k){const std::string a=argv[k];if(a=="--frames"&&k+1<argc)frames=unsigned(std::stoul(argv[++k]));else if(a=="--dump"&&k+1<argc){dump=argv[++k];std::filesystem::create_directories(dump);}}
 std::string reason;Need(FluidSimulation::Available(&reason),"Flow unavailable: "+reason);
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
 D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
 auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
 auto box=[&](DirectX::XMFLOAT3 position,DirectX::XMFLOAT3 scale,DirectX::XMFLOAT4 color){SceneObject o;o.mesh=cube;o.transform.position=position;o.transform.scale=scale;o.material.baseColor=color;o.material.roughness=.8f;return o;};
 auto makeScene=[&](bool wall){Scene s;s.Add(box({0,-.05f,0},{8,.1f,8},{.35f,.35f,.38f,1}));if(wall)s.Add(box({0,1.2f,-1.2f},{3,3,.1f},{.3f,.45f,.3f,1}));
  Light l;l.position={-2,3,-2};l.range=30;l.intensity=60;l.castsShadow=false;s.AddLight(l);return s;};
 Scene open=makeScene(false),walled=makeScene(true);
 Camera camera;camera.LookAt({0,1.1f,-3.2f},{0,1,0});
 const auto vp=camera.GetViewProjection(1),view=camera.GetView(),projection=camera.GetProjection(1);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=Size;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC rv{};rv.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;rv.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&rv,rtv);

 FluidSimulation fluid(device.GetDevice(),context.Queue());fluid.SetCellSize(.01f);
 const std::map<std::string,FluidEmitterSettings> none;std::map<std::string,FluidEmitterSettings> torch;{FluidEmitterSettings e;e.position={0,.25f,0};e.radius=.12f;e.velocity={0,2,0};torch["torch"]=e;}
 FluidPass pass=[&](ID3D12GraphicsCommandList* list,const FluidPassTarget& t){fluid.Record(list,t);};
 // Runs one case: fresh simulation, `frames` frames, returns the final image.
 auto run=[&](const char* name,const std::function<void(const Scene&)>& render,const Scene& scene,const std::map<std::string,FluidEmitterSettings>& emitters){
  fluid.Reset();fluid.SetEmitters(emitters);
  for(unsigned f=0;f<frames;++f){fluid.SetFrame(view,projection,1.f/60);render(scene);fluid.Submitted();}
  auto image=Read(device,context,target.Get());if(!dump.empty())Bmp(dump/(std::string(name)+".bmp"),image);return image;};
 const float clear[4]={.02f,.02f,.03f,1};
 struct Result{double plume,occluded,cleared;};double lastFloorGain=1;
 auto measure=[&](const char* label,const std::function<void(const Scene&)>& render){
  const auto base=run((std::string(label)+"-none").c_str(),render,open,none);
  const auto plume=run((std::string(label)+"-plume").c_str(),render,open,torch);
  const auto wallBase=run((std::string(label)+"-wall-none").c_str(),render,walled,none);
  const auto wallPlume=run((std::string(label)+"-wall-plume").c_str(),render,walled,torch);
  // run() resets first: this case starts right after the wall plume, so it checks that Reset drops it.
  const auto after=run((std::string(label)+"-cleared").c_str(),render,open,none);
  Result r{Changed(base,plume),Changed(wallBase,wallPlume),Changed(base,after)};
  // Floor brightness away from the plume (bottom fifth, outer columns): the fire lights it in RT.
  auto floor=[&](const std::vector<float>& image){double sum=0;size_t n=0;for(UINT y=Size*4/5;y<Size;++y)for(UINT x=0;x<Size;++x){if(x>Size*7/20&&x<Size*13/20)continue;for(int c=0;c<3;++c)sum+=image[(size_t(y)*Size+x)*3+c];++n;}return sum/double(n*3);};
  lastFloorGain=floor(plume)/std::max(floor(base),1e-6);
  std::cout<<label<<": plume changes "<<r.plume*100<<"% of pixels, behind the wall "<<r.occluded*100<<"%, after clear "<<r.cleared*100<<"%, floor brightness x"<<lastFloorGain<<"; active blocks "<<fluid.ActiveBlocks()<<'\n';
  Need(r.plume>.01,std::string(label)+": the fluid plume is not visible");
  Need(r.occluded<r.plume*.05,std::string(label)+": scene depth does not occlude the fluid");
  Need(r.cleared<r.plume*.1,std::string(label)+": fluid.clear left smoke behind"); // RT: path-tracing noise only
  return r;};

 // Raster
 {D3D12Pipeline pipeline(device,Size,Size);pipeline.SetTaaEnabled(false);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);pipeline.SetFluidPass(pass);
  auto rasterRender=[&](const Scene& s){context.RenderScene(target.Get(),rtv,clear,pipeline,s,vp,camera.GetPosition());};
  measure("raster",rasterRender);
  // Collision: an (unrendered) 1.2 x 0.05 x 1.2 m plate at 0.8 m stops the plume. Count changed
  // pixels in the rows above the plate with and without it.
  const auto base=run("raster-collide-none",rasterRender,open,none),free=run("raster-collide-free",rasterRender,open,torch);
  FluidCollider plate;plate.id=1;DirectX::XMStoreFloat4x4(&plate.world,DirectX::XMMatrixScaling(1.2f,.05f,1.2f)*DirectX::XMMatrixTranslation(0,.8f,0));
  fluid.SetColliders({plate});const auto blocked=run("raster-collide-plate",rasterRender,open,torch);fluid.SetColliders({});
  DirectX::XMFLOAT4 top;DirectX::XMStoreFloat4(&top,DirectX::XMVector4Transform(DirectX::XMVectorSet(0,.85f,0,1),DirectX::XMLoadFloat4x4(&vp)));
  const UINT plateRow=UINT(std::clamp((.5f-.5f*top.y/top.w)*Size,0.f,float(Size)));
  auto above=[&](const std::vector<float>& image){size_t n=0;for(UINT y=0;y<plateRow;++y)for(UINT x=0;x<Size;++x){bool d=false;for(int c=0;c<3;++c)d|=std::fabs(image[(size_t(y)*Size+x)*3+c]-base[(size_t(y)*Size+x)*3+c])>4.f/255;n+=d;}return n;};
  const size_t freeAbove=above(free),blockedAbove=above(blocked);
  std::cout<<"collision: plume pixels above the plate "<<freeAbove<<" without, "<<blockedAbove<<" with the plate collider\n";
  Need(freeAbove>200,"collision: the free plume does not reach above the plate height");
  Need(blockedAbove<freeAbove/3,"collision: the plate collider does not stop the plume");}
 // RT
 if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){
  D3D12RtRenderer renderer(device);renderer.Resize(Size,Size);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(false,1,false);const Scene* prepared=nullptr;
  // RT path-traces the resampled Flow volume (as the Application does), no screen composite.
  renderer.SetFluidPrepass([&](ID3D12GraphicsCommandList* list){fluid.RecordVolume(list);});renderer.SetFluidVolume(fluid.VolumeTexture(),fluid.VolumeBounds(),fluid.CellSize());
  measure("rt",[&](const Scene& s){if(prepared!=&s){renderer.Prepare(device,context,s);prepared=&s;}context.RenderRt(target.Get(),renderer,s,vp,camera.GetPosition(),false);});
  Need(lastFloorGain>1.02,"rt: the fire does not light the floor");
 }else std::cout<<"RT skipped: DXR 1.1 unavailable\n";

 context.WaitForGpu();
 for(UINT64 k=0;k<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++k){SIZE_T bytes=0;messages->GetMessage(k,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(k,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"NVIDIA Flow fluids composite in Raster and RT with depth occlusion (debug layer) passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
