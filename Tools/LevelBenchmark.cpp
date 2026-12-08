// Large-level benchmark (diagnostic tool, not a CTest): loads one or more E999 models into one scene
// (e.g. Intel Sponza + curtains + ivy, Amazon Lumberyard Bistro), frames a camera from the scene
// bounds and measures load time, raster High (GTAO / SSR / TAA / bloom + light bake) and RT Ultra
// (ReSTIR DI / GI, 3 bounces, physical sky, DLSS Ray Reconstruction when available, advanced glass,
// texture filter and colour grading as in the Engine999 standard values), still and moving,
// with GPU section timings and video memory. Writes PNG captures and timings.csv.
//   LevelBenchmark <output folder> <width> <height> <model.E999> [more models...]
#include "Engine/assets/ModelLoader.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12Dlss.h"
#include "Engine/renderer/D3D12/D3D12LightBaker.h"
#include "Engine/renderer/D3D12/D3D12DisplayScaler.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/renderer/scene/Atmosphere.h"
#include "Engine/renderer/scene/SkyImage.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/TextureCooking.h"
#include <DirectXTex.h>
#include <DirectXPackedVector.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <sstream>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
using namespace e999;
using namespace DirectX;
using Microsoft::WRL::ComPtr;
using Clock=std::chrono::steady_clock;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Level benchmark D3D12 operation failed");}
static double Ms(Clock::time_point start){return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
static std::vector<unsigned char> Pixels(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* target){
 context.WaitForGpu();auto desc=target->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={target,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=target;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&data));const size_t row=size_t(desc.Width)*4;std::vector<unsigned char> pixels(row*desc.Height);
 for(UINT y=0;y<desc.Height;++y)std::memcpy(pixels.data()+y*row,static_cast<unsigned char*>(data)+footprint.Offset+y*footprint.Footprint.RowPitch,row);D3D12_RANGE none{0,0};readback->Unmap(0,&none);return pixels;
}
// Mean linear luminance of an RGBA16F texture in UAV state (renderer radiance; diagnostic, drains the GPU first).
static double HdrMeanLuma(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* source){
 context.WaitForGpu();auto desc=source->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={source,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=source;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&data));double sum=0;
 for(UINT y=0;y<desc.Height;++y){const auto* row=reinterpret_cast<const uint16_t*>(static_cast<unsigned char*>(data)+footprint.Offset+y*footprint.Footprint.RowPitch);
  for(UINT x=0;x<UINT(desc.Width);++x)sum+=.2126*DirectX::PackedVector::XMConvertHalfToFloat(row[x*4])+.7152*DirectX::PackedVector::XMConvertHalfToFloat(row[x*4+1])+.0722*DirectX::PackedVector::XMConvertHalfToFloat(row[x*4+2]);}
 D3D12_RANGE none{0,0};readback->Unmap(0,&none);return sum/(double(desc.Width)*desc.Height);
}static void Save(const std::filesystem::path& file,const std::vector<unsigned char>& rgba,UINT w,UINT h){DirectX::Image image{w,h,DXGI_FORMAT_R8G8B8A8_UNORM,size_t(w)*4,size_t(w)*4*h,const_cast<uint8_t*>(rgba.data())};
 Check(DirectX::SaveToWICFile(image,DirectX::WIC_FLAGS_FORCE_SRGB,DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG),file.c_str()));}
int wmain(int argc,wchar_t** argv){try{
 std::cout.setf(std::ios::unitbuf);if(argc<5)throw std::runtime_error("LevelBenchmark <output folder> <width> <height> <model.E999> [more models...]");
 const std::filesystem::path out=argv[1];std::filesystem::create_directories(out);const UINT Width=UINT(std::stoul(argv[2])),Height=UINT(std::stoul(argv[3]));
 // Textures load as the editor ships them: BC7 companions cooked in the background (first run cooks, later runs use them).
 CoInitializeEx(nullptr,COINIT_MULTITHREADED);e999::texturecook::EnableBackgroundCooking(true);D3D12Device device(true);D3D12CommandContext context(device);
 // Load: every model's parts become render objects of one scene.
 Scene level;std::size_t triangles=0;const auto loadStart=Clock::now();
 for(int i=4;i<argc;++i){const auto start=Clock::now();Scene part=ModelLoader::Load(device,context,argv[i]);std::size_t partTriangles=0;
  for(auto& object:part.GetObjects()){partTriangles+=object.mesh?object.mesh->GetIndexCount()/3:0;level.Add(object);}triangles+=partTriangles;
  std::wcout<<L"loaded "<<std::filesystem::path(argv[i]).filename().wstring()<<L": "<<part.GetObjects().size()<<L" objects, "<<partTriangles<<L" triangles, "<<Ms(start)/1000<<L" s\n";}
 context.WaitForGpu();const double loadSeconds=Ms(loadStart)/1000;if(const unsigned failed=e999::texturecook::WaitForBackgroundCooks())std::cout<<failed<<" texture cooks failed\n";
 // Bounds of the whole level (object AABBs in world space).
 // Ground: the lowest of the wide flat objects (under 2 m tall, at least half the widest one), so props
 // or basements below the street do not put the camera underground and roofs are not taken for floors.
 XMVECTOR low=XMVectorReplicate(1e30f),high=XMVectorReplicate(-1e30f);std::vector<std::pair<float,float>> flats;
 for(auto& object:level.GetObjects()){if(!object.mesh)continue;const auto matrix=object.transform.GetMatrix();const auto world=XMLoadFloat4x4(&matrix);const auto a=object.mesh->GetMinimum(),b=object.mesh->GetMaximum();
  XMVECTOR objectLow=XMVectorReplicate(1e30f),objectHigh=XMVectorReplicate(-1e30f);
  for(int c=0;c<8;++c){const auto corner=XMVector3TransformCoord(XMVectorSet(c&1?b.x:a.x,c&2?b.y:a.y,c&4?b.z:a.z,1),world);objectLow=XMVectorMin(objectLow,corner);objectHigh=XMVectorMax(objectHigh,corner);}
  low=XMVectorMin(low,objectLow);high=XMVectorMax(high,objectHigh);XMFLOAT3 l,h;XMStoreFloat3(&l,objectLow);XMStoreFloat3(&h,objectHigh);const float area=(h.x-l.x)*(h.z-l.z);
  if(h.y-l.y<2)flats.push_back({area,h.y});
  /* E999_BENCH_LIST_BLEND=1: list alpha-blended / glass objects (raster vs RT look work). */
  if(std::getenv("E999_BENCH_LIST_FLOOR")&&h.y-l.y<.3f&&area>4)std::cout<<"flat mat '"<<object.material.name<<"' area "<<area<<" y "<<h.y<<" rough "<<object.material.roughness<<" metal "<<object.material.metallic<<" tex a/n/r/m "<<(object.material.albedoTexture?1:0)<<(object.material.normalTexture?1:0)<<(object.material.roughnessTexture?1:0)<<(object.material.metallicTexture?1:0)<<" color "<<object.material.baseColor.x<<','<<object.material.baseColor.y<<','<<object.material.baseColor.z<<"\n";
  if(std::getenv("E999_BENCH_LIST_EMISSIVE")&&(object.material.emissiveColor.x>0||object.material.emissiveColor.y>0||object.material.emissiveColor.z>0))std::cout<<"emissive mat '"<<object.material.name<<"' color "<<object.material.emissiveColor.x<<','<<object.material.emissiveColor.y<<','<<object.material.emissiveColor.z<<" tex "<<(object.material.emissiveTexture?1:0)<<" area "<<area<<" y "<<l.y<<".."<<h.y<<"\n";
  if(std::getenv("E999_BENCH_LIST_BLEND")&&object.material.Transparent())std::cout<<"transparent mat '"<<object.material.name<<"' blend "<<object.material.alphaBlend<<" glass "<<object.material.glass<<" alpha "<<object.material.baseColor.w<<" tex "<<(object.material.albedoTexture?1:0)<<" emissive "<<object.material.emissiveColor.x<<','<<object.material.emissiveColor.y<<','<<object.material.emissiveColor.z<<" box "<<l.x<<','<<l.y<<','<<l.z<<" .. "<<h.x<<','<<h.y<<','<<h.z<<"\n";}
 float groundArea=0,ground=0;for(auto& [area,y]:flats)groundArea=std::max(groundArea,area);bool hasGround=false;
 for(auto& [area,y]:flats)if(area>=groundArea*.5f&&(!hasGround||y<ground)){ground=y;hasGround=true;}
 XMFLOAT3 minimum,maximum;XMStoreFloat3(&minimum,low);XMStoreFloat3(&maximum,high);const XMFLOAT3 size{maximum.x-minimum.x,maximum.y-minimum.y,maximum.z-minimum.z};
 std::cout<<"level: "<<level.GetObjects().size()<<" objects, "<<triangles<<" triangles, bounds "<<size.x<<" x "<<size.y<<" x "<<size.z<<" m, load "<<loadSeconds<<" s\n";
 // Camera: walk along the longest horizontal axis at eye height (1.8 m above the ground), looking along it.
 const float floorY=hasGround&&groundArea>size.x*size.z*.05f?ground:minimum.y;
 const bool alongX=size.x>=size.z;const XMFLOAT3 centre{(minimum.x+maximum.x)/2,floorY+std::min(1.8f,size.y*.3f),(minimum.z+maximum.z)/2};
 std::function<void(Camera&,float)> place=[&](Camera& camera,float t){const float s=(t-.5f)*.7f;XMFLOAT3 eye=centre,target=centre;if(alongX){eye.x+=s*size.x;target.x=eye.x+size.x*.25f;}else{eye.z+=s*size.z;target.z=eye.z+size.z*.25f;}target.y=eye.y+.3f;camera.LookAt(eye,target);};
 // E999_BENCH_CAMERA="ex ey ez tx ty tz" replaces the automatic walk: the eye moves 30% of the way towards the target.
 std::array<float,6> fixedCamera{};bool hasCamera=false;if(const char* text=std::getenv("E999_BENCH_CAMERA")){std::istringstream in(text);for(auto& v:fixedCamera)in>>v;hasCamera=!in.fail();}
 if(hasCamera)place=[&](Camera& camera,float t){const XMFLOAT3 from{fixedCamera[0],fixedCamera[1],fixedCamera[2]},to{fixedCamera[3],fixedCamera[4],fixedCamera[5]};const float s=t*.3f;
  camera.LookAt({from.x+(to.x-from.x)*s,from.y+(to.y-from.y)*s,from.z+(to.z-from.z)*s},to);};
 std::cout<<"bounds min "<<minimum.x<<' '<<minimum.y<<' '<<minimum.z<<" max "<<maximum.x<<' '<<maximum.y<<' '<<maximum.z<<", ground "<<floorY<<(hasCamera?", fixed camera":"")<<"\n";
 // E999_BENCH_LIGHTS=N scatters N shadowed point lights (fixed seed) over the level, 0.5..6 m above the ground;
 // E999_BENCH_LIGHT_RANGE (m, default 6) and E999_BENCH_LIGHT_INTENSITY (default 4). E999_BENCH_NIGHT=1 turns the sky off.
 if(const char* text=std::getenv("E999_BENCH_LIGHTS")){const unsigned n=unsigned(std::stoul(text));const float range=std::getenv("E999_BENCH_LIGHT_RANGE")?std::stof(std::getenv("E999_BENCH_LIGHT_RANGE")):6.f,intensity=std::getenv("E999_BENCH_LIGHT_INTENSITY")?std::stof(std::getenv("E999_BENCH_LIGHT_INTENSITY")):4.f;
  unsigned state=12345;const auto random=[&]{state=state*1664525u+1013904223u;return float(state>>8)/16777216.f;};
  for(unsigned i=0;i<n;++i){Light l;l.position={minimum.x+random()*size.x,floorY+.5f+random()*std::min(5.5f,std::max(.5f,size.y-1)),minimum.z+random()*size.z};l.range=range;l.intensity=intensity;l.color={1,.75f+.25f*random(),.5f+.4f*random()};level.AddLight(l);}
  std::cout<<"benchmark lights: "<<n<<" (range "<<range<<" m)\n";}
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=Width;desc.Height=Height;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
 const float aspect=float(Width)/Height;const float clear[4]={0,0,0,1};const UINT warmup=60,count=240;
 std::ofstream csv(out/"timings.csv");csv<<"renderer,scenario,frames,frame_mean_ms,frame_slow1pct_ms,gpu_mean_ms,vram_mib,detail\n";
 auto vram=[&]{return unsigned(device.QueryVideoMemory().usage>>20);};
 auto report=[&](const char* renderer,const char* scenario,std::vector<double>& frames,std::vector<double>& gpu,const std::string& detail){std::sort(frames.begin(),frames.end());const size_t tail=std::max<size_t>(1,frames.size()/100);
  const double mean=std::accumulate(frames.begin(),frames.end(),0.0)/frames.size(),slow=std::accumulate(frames.end()-tail,frames.end(),0.0)/tail,gpuMean=std::accumulate(gpu.begin(),gpu.end(),0.0)/gpu.size();
  csv<<renderer<<','<<scenario<<','<<frames.size()<<','<<mean<<','<<slow<<','<<gpuMean<<','<<vram()<<','<<detail<<'\n';csv.flush();
  std::cout<<renderer<<' '<<scenario<<": frame "<<mean<<" ms (1% "<<slow<<"), GPU "<<gpuMean<<" ms, VRAM "<<vram()<<" MiB "<<detail<<'\n';};
 const XMFLOAT3 sunDirection=SunDirection(15,30,40);
 // Raster High.
 // E999_BENCH_RTONLY=1 skips the raster measurements.
 if(!std::getenv("E999_BENCH_RTONLY")){D3D12Pipeline pipeline(device,Width,Height);pipeline.SetGpuProfiling(true);pipeline.SetTaaEnabled(true);pipeline.SetBloomEnabled(true);pipeline.SetGtaoEnabled(true);pipeline.SetSsaoEnabled(false);pipeline.SetSsaoSamples(32);pipeline.SetSsrEnabled(true);pipeline.SetSsrSteps(72);
  pipeline.SetFogEnabled(true);pipeline.SetFogDensity(.0008f);pipeline.SetFogDistance(6,6);
  // Engine999 standard raster look (Worker.rb STANDARD_RASTER, applied as Application.cpp does): physical sky panorama
  // and sun (the same 15:00 / 30 deg / 40 deg sky as the RT run), environment 3.0, sun 1.5, filmic, bloom 0.09 and a fixed
  // exposure of -0.3 EV (+1.5 EV with baked lighting). E999_BENCH_RASTER_SUN overrides the sun strength.
  {AtmosphereSettings sky;sky.enabled=true;sky.timeOfDay=15;sky.azimuth=30;sky.latitude=40;const auto state=ComputeAtmosphere(sky);const auto image=AtmosphereEquirect(state,512,sky.clouds);pipeline.SetHdriEnabled(true);pipeline.SetEnvironmentImage(device,&image);
   AtmosphereSettings zenith=sky;zenith.latitude=0;zenith.timeOfDay=12;const auto reference=ComputeAtmosphere(zenith).sunIrradiance;const float scale=1/std::max(1e-6f,(reference.x+reference.y+reference.z)/3);
   pipeline.SetSun(state.sunDirection,{state.sunIrradiance.x*scale,state.sunIrradiance.y*scale,state.sunIrradiance.z*scale});}
  pipeline.SetSceneLighting(3.f,std::getenv("E999_BENCH_RASTER_SUN")?std::stof(std::getenv("E999_BENCH_RASTER_SUN")):1.5f);pipeline.SetFilmicToneMapping(true);pipeline.SetBloomStrength(.09f);pipeline.SetAutoExposureEnabled(false);pipeline.SetExposureEV(-.3f);
  // E999_BENCH_OFF="fog,ssr,gtao,taa,bloom" turns raster effects off (artifact hunting).
  if(const char* off=std::getenv("E999_BENCH_OFF")){const std::string o=off;if(o.find("fog")!=o.npos)pipeline.SetFogEnabled(false);if(o.find("ssr")!=o.npos)pipeline.SetSsrEnabled(false);if(o.find("gtao")!=o.npos)pipeline.SetGtaoEnabled(false);
   if(o.find("taa")!=o.npos)pipeline.SetTaaEnabled(false);if(o.find("bloom")!=o.npos)pipeline.SetBloomEnabled(false);}
  for(int pass=0;pass<2;++pass){
   // E999_BENCH_QUICK=1: raster without bake or RT (optimisation loops).
   if(pass==1){if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1||std::getenv("E999_BENCH_QUICK")||std::getenv("E999_BENCH_NOBAKE"))break;const auto start=Clock::now();D3D12LightBaker::Settings settings;settings.spacing=std::getenv("E999_BENCH_BAKE_SPACING")?std::stof(std::getenv("E999_BENCH_BAKE_SPACING")):std::max(1.f,std::max(size.x,size.z)/24);/* E999_BENCH_BAKE_SPACING (m) */settings.maxProbes=8192;settings.sky.enabled=true;settings.sky.timeOfDay=15;settings.sky.azimuth=30;
    D3D12LightBaker baker(device,context,level,settings);while(!baker.Step(context,1000)){}context.WaitForGpu();const auto& r=baker.Result();if(!std::getenv("E999_BENCH_NOAPPLY")){pipeline.SetBakedLighting(device,&r);pipeline.SetExposureEV(1.5f);}
    /* E999_BENCH_REFLECTION_PROBE=1: one box-projected reflection probe at the camera start (scene bounds box). */
    if(std::getenv("E999_BENCH_REFLECTION_PROBE")){Camera probeCamera;place(probeCamera,.25f);const auto p=probeCamera.GetPosition();pipeline.CaptureReflectionProbe(device,level,p,{minimum.x-.01f,minimum.y-.01f,minimum.z-.01f},{maximum.x+.01f,maximum.y+.01f,maximum.z+.01f});pipeline.SetLocalReflectionEnabled(true);std::cout<<"reflection probe at "<<p.x<<','<<p.y<<','<<p.z<<"\n";}
    {std::vector<float> l0;for(size_t p=0;p<r.Count();++p)l0.push_back(.2126f*r.red[p].x+.7152f*r.green[p].x+.0722f*r.blue[p].x);std::sort(l0.begin(),l0.end());const float median=l0[l0.size()/2];
     std::cout<<"probe irradiance/pi L0: p10 "<<l0[l0.size()/10]<<" median "<<median<<" p90 "<<l0[l0.size()*9/10]<<", below 2% of median: "<<std::count_if(l0.begin(),l0.end(),[&](float v){return v<median*.02f;})<<" / "<<l0.size()<<'\n';}
     /* Per probe layer (bottom to top): mean luminance of irradiance/pi facing up (a+by) and down (a-by), linear. */
     for(unsigned y=0;y<r.ny;++y){double up=0,down=0,blue=0,red=0;for(unsigned z=0;z<r.nz;++z)for(unsigned x=0;x<r.nx;++x){const size_t i=x+size_t(r.nx)*(y+size_t(r.ny)*z);const auto lum=[&](float rr,float gg,float bb){return .2126*rr+.7152*gg+.0722*bb;};
       up+=lum(r.red[i].x+r.red[i].z,r.green[i].x+r.green[i].z,r.blue[i].x+r.blue[i].z);down+=lum(r.red[i].x-r.red[i].z,r.green[i].x-r.green[i].z,r.blue[i].x-r.blue[i].z);red+=r.red[i].x+r.red[i].z;blue+=r.blue[i].x+r.blue[i].z;}
      const double n=double(r.nx)*r.nz;std::cout<<"probe layer "<<y<<" y "<<r.Probe(0,y,0).y<<": up "<<up/n<<" down "<<down/n<<" up blue/red "<<blue/std::max(1e-9,red)<<'\n';}
     std::cout<<"buried probes repaired: "<<baker.BuriedProbes()<<"\n";std::cout<<"light bake: "<<r.nx<<'x'<<r.ny<<'x'<<r.nz<<" probes (spacing "<<settings.spacing<<" m) in "<<Ms(start)/1000<<" s\n";}
   for(const bool moving:{false,true}){Camera camera;camera.SetFov(60);place(camera,.25f);pipeline.ResetTaaHistory();std::vector<double> frames,gpu;
    std::array<double,12> passes{};
    for(UINT f=0;f<warmup+count;++f){if(moving)place(camera,.25f+.5f*float(f)/(warmup+count));pipeline.SetExposureDeltaTime(1.f/60);const auto start=Clock::now();context.RenderScene(target.Get(),rtv,clear,pipeline,level,camera.GetViewProjection(aspect),camera.GetPosition());
     if(f>=warmup){frames.push_back(Ms(start));const auto& t=pipeline.GetGpuTimes();gpu.push_back(std::accumulate(t.begin(),t.end(),0.0));for(size_t i=0;i<t.size();++i)passes[i]+=t[i]/count;}}
    static const char* passNames[]={"csm","local","prepass","ao","opaque","ssr","glass","fog","taa","exposure","bloom","tone"};std::ostringstream detail;detail<<std::fixed<<std::setprecision(2);
    for(size_t i=0;i<passes.size();++i)if(passes[i]>=.05)detail<<passNames[i]<<' '<<passes[i]<<' ';detail<<"draws "<<pipeline.GetDrawCount();
    const auto name=std::string(pass?"raster-baked":"raster")+(moving?"-moving":"-still");Save(out/(name+".png"),Pixels(device,context,target.Get()),Width,Height);report(pass?"raster-high-baked":"raster-high",moving?"moving":"still",frames,gpu,detail.str());}
   // Diagnostic: auto exposure (graphics.raster.auto_exposure = true) instead of the standard fixed exposure.
   {pipeline.SetAutoExposureEnabled(true);Camera camera;camera.SetFov(60);place(camera,.25f);pipeline.ResetTaaHistory();for(UINT f=0;f<120;++f){pipeline.SetExposureDeltaTime(1.f/60);context.RenderScene(target.Get(),rtv,clear,pipeline,level,camera.GetViewProjection(aspect),camera.GetPosition());}
    Save(out/(std::string(pass?"raster-baked":"raster")+"-auto.png"),Pixels(device,context,target.Get()),Width,Height);pipeline.SetAutoExposureEnabled(false);}}}
 // RT Ultra.
 // E999_BENCH_RASTERONLY=1 skips the RT measurements (raster look work).
 if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1&&!std::getenv("E999_BENCH_QUICK")&&!std::getenv("E999_BENCH_RASTERONLY")){
  // Isolation switches: E999_BENCH_BOUNCES (1..8), E999_BENCH_DI=0, E999_BENCH_GI=0 (ReSTIR GI), E999_BENCH_PATHGI=0 (no indirect at all).
  const auto option=[](const char* name,int fallback){const char* v=std::getenv(name);return v?std::atoi(v):fallback;};
  const auto prepare=Clock::now();D3D12RtRenderer renderer(device,option("E999_BENCH_OMM",0)!=0);renderer.Resize(Width,Height);if(option("E999_BENCH_SER",0))renderer.SetSerEnabled(context,true);/* E999_BENCH_OMM=1 / E999_BENCH_SER=1 */renderer.SetPathOptions(option("E999_BENCH_PATHGI",1)!=0,unsigned(option("E999_BENCH_BOUNCES",3)),true);renderer.SetReStirEnabled(device,context,option("E999_BENCH_DI",1)!=0);renderer.SetReStirGiEnabled(context,option("E999_BENCH_GI",1)!=0);if(option("E999_BENCH_REGIR",0))renderer.SetReGirEnabled(context,true);if(option("E999_BENCH_PT",0))renderer.SetReStirPtEnabled(context,true);/* E999_BENCH_PT=1: ReSTIR PT */renderer.SetBloom(true,.09f);/* Engine999 standard RT look (Worker.rb STANDARD_RT): advanced glass, texture filter 1, colour grading. */renderer.SetAdvancedGlass(true,0);renderer.SetTextureFilter(unsigned(option("E999_BENCH_TEXFILTER",1)));renderer.SetColorGrading(true,1.1f,1.1f,.05f);{const char* local=std::getenv("E999_BENCH_LOCAL");renderer.SetLocalExposure(!local||std::stof(local)>0,local?std::stof(local):.4f);}/* E999_BENCH_LOCAL=0..1 local exposure strength (default .4, the Engine.rb default) */renderer.SetFog(true,.0008f,6);
  // E999_BENCH_EXPOSURE=fixed keeps exposure at +1.5 EV (no auto exposure), so settle luma measures radiance only.
  const char* exposure=std::getenv("E999_BENCH_EXPOSURE");const bool fixedExposure=exposure&&std::string(exposure)=="fixed";
  if(option("E999_BENCH_GRID",1)==0)renderer.SetLightGridEnabled(false); /* E999_BENCH_GRID=0: no light grid (comparison) */
  /* E999_BENCH_TIME (hours, default 15) and E999_BENCH_AZIMUTH (degrees, default 30) place the sun. */
  AtmosphereSettings sky;sky.enabled=!std::getenv("E999_BENCH_NIGHT");sky.timeOfDay=std::getenv("E999_BENCH_TIME")?std::stof(std::getenv("E999_BENCH_TIME")):15.f;sky.azimuth=std::getenv("E999_BENCH_AZIMUTH")?std::stof(std::getenv("E999_BENCH_AZIMUTH")):30.f;renderer.SetAtmosphere(context,sky);renderer.SetAutoExposure(!fixedExposure,1.5f);
  // E999_BENCH_DENOISER=nrd forces NRD (what a game without nvngx_dlssd.dll gets); =none uses neither (still frames
  // accumulate, so the settled image is the exact mean of the per-frame estimator).
  const char* denoiser=std::getenv("E999_BENCH_DENOISER");const std::string denoiserName=denoiser?denoiser:"";
  const bool rr=device.Dlss()&&device.Dlss()->RayReconstructionSupported()&&denoiserName!="nrd"&&denoiserName!="none";// E999_BENCH_DLSS=1..5 picks the DLSS mode (1 DLAA, 2 Quality default).
  if(rr)renderer.SetDlssOptions(device,context,unsigned(option("E999_BENCH_DLSS",2)),0,1,true);else if(denoiserName!="none")renderer.SetNrdEnabled(context,true);
  renderer.Prepare(device,context,level);context.WaitForGpu();std::cout<<"RT prepare (BLAS/TLAS, tables): "<<Ms(prepare)/1000<<" s, "<<(rr?"DLSS RR Quality":denoiserName=="none"?"no denoiser":"NRD")<<'\n';
  D3D12DisplayScaler display(device);display.Resize(Width,Height,Width,Height);
  for(const bool moving:{false,true}){Camera camera;camera.SetFov(60);place(camera,.25f);std::vector<double> frames,gpu;std::array<double,D3D12RtRenderer::RtTimingMarks-1> sections{};
   for(UINT f=0;f<warmup+count;++f){if(moving)place(camera,.25f+.5f*float(f)/(warmup+count));const auto start=Clock::now();if(device.Dlss())device.Dlss()->Begin(f);
    context.RenderRt(display.Source(),renderer,level,camera.GetViewProjection(aspect),camera.GetPosition(),true,&display,target.Get());if(device.Dlss()){device.Dlss()->Present(false);device.Dlss()->Present(true);}
    if(f>=warmup){frames.push_back(Ms(start));gpu.push_back(renderer.GetGpuMilliseconds());for(size_t s=0;s<sections.size();++s)sections[s]+=renderer.GetPassMilliseconds()[s];}}
   std::string detail="trace "+std::to_string(sections[2]/count)+" / dlss "+std::to_string(sections[6]/count)+" / setup "+std::to_string(sections[0]/count)+" ms";
   auto image=Pixels(device,context,target.Get());
   if(!moving){
    // Flicker ("sizzle") of the still image: per-pixel standard deviation of display luminance
    // (8-bit) over 16 frames, on flat surfaces only - pixels whose 16-frame mean has a strong
    // local gradient (geometric / texture edges, where sub-pixel jitter legitimately moves
    // colour) are left out. The heat map (rt-flicker.png, std x 16) shows where it sizzles.
    constexpr int frames=16;const size_t pixels=size_t(Width)*Height;std::vector<float> sum(pixels),sumSquares(pixels);
    for(int extra=0;extra<frames;++extra){if(device.Dlss())device.Dlss()->Begin(warmup+count+extra);context.RenderRt(display.Source(),renderer,level,camera.GetViewProjection(aspect),camera.GetPosition(),true,&display,target.Get());if(device.Dlss()){device.Dlss()->Present(false);device.Dlss()->Present(true);}
     image=Pixels(device,context,target.Get());for(size_t i=0;i<pixels;++i){const float l=.2126f*image[i*4]+.7152f*image[i*4+1]+.0722f*image[i*4+2];sum[i]+=l;sumSquares[i]+=l*l;}}
    std::vector<float> deviation,heat(pixels);
    for(UINT y=1;y+1<Height;++y)for(UINT x=1;x+1<Width;++x){const size_t i=size_t(y)*Width+x;const auto mean=[&](size_t k){return sum[k]/frames;};
     const float gradient=std::max(std::abs(mean(i+1)-mean(i-1)),std::abs(mean(i+Width)-mean(i-Width)));const float sd=std::sqrt(std::max(0.f,sumSquares[i]/frames-mean(i)*mean(i)));heat[i]=sd;
     if(gradient<6)deviation.push_back(sd);}
    std::vector<unsigned char> map(pixels*4);for(size_t i=0;i<pixels;++i){const auto v=static_cast<unsigned char>(std::min(255.f,heat[i]*16));map[i*4]=v;map[i*4+1]=v;map[i*4+2]=v;map[i*4+3]=255;}Save(out/"rt-flicker.png",map,Width,Height);
    std::sort(deviation.begin(),deviation.end());const double meanDeviation=std::accumulate(deviation.begin(),deviation.end(),0.0)/std::max<size_t>(1,deviation.size());
    detail+=" / flat flicker sd mean "+std::to_string(meanDeviation)+" p95 "+std::to_string(deviation[deviation.size()*95/100])+" p99 "+std::to_string(deviation[deviation.size()*99/100])+" (flat "+std::to_string(100*deviation.size()/pixels)+"%) / accumulated "+std::to_string(renderer.AccumulatedSamples());}
   else{
    // Noise in motion: the last moving frame against the converged image at the same pose (camera held
    // for 120 frames, last 16 averaged), absolute display luminance difference on flat pixels of the
    // reference. Covers residual noise and lag after disocclusion. Heat map rt-moving-error.png (x 8).
    const size_t pixels=size_t(Width)*Height;const auto last=image;std::vector<float> reference(pixels);constexpr int settle=120,average=16;
    // HDR means of the last moving frame: raw path-traced radiance and the denoiser output (NRD/filter), before tone mapping.
    std::cout<<"moving hdr raw "<<HdrMeanLuma(device,context,renderer.RadianceImage())<<" filtered "<<HdrMeanLuma(device,context,renderer.FilteredImage())<<(renderer.UpscaledImage()?" dlss "+std::to_string(HdrMeanLuma(device,context,renderer.UpscaledImage())):std::string())<<"\n";
    // Exposure is held near its moving value (slowest adaptation) so the comparison sees noise, not re-exposure.
    if(!fixedExposure)renderer.SetAutoExposure(true,.1f);
    for(int extra=0;extra<settle;++extra){if(device.Dlss())device.Dlss()->Begin(warmup+count+extra);context.RenderRt(display.Source(),renderer,level,camera.GetViewProjection(aspect),camera.GetPosition(),true,&display,target.Get());if(device.Dlss()){device.Dlss()->Present(false);device.Dlss()->Present(true);}
     // E999_BENCH_SETTLE=1 prints display luminance at 1, 2, 4 .. 64 still frames (brightness drift after stopping).
     if(std::getenv("E999_BENCH_SETTLE")&&(extra&(extra+1))==0){const auto still=Pixels(device,context,target.Get());double sum=0;for(size_t i=0;i<pixels;++i)sum+=.2126f*still[i*4]+.7152f*still[i*4+1]+.0722f*still[i*4+2];std::cout<<"settle "<<extra+1<<" luma "<<sum/pixels<<" hdr "<<HdrMeanLuma(device,context,renderer.RadianceImage())<<" filtered "<<HdrMeanLuma(device,context,renderer.FilteredImage())<<(renderer.UpscaledImage()?" dlss "+std::to_string(HdrMeanLuma(device,context,renderer.UpscaledImage())):std::string())<<"\n";}
     if(extra>=settle-average){const auto still=Pixels(device,context,target.Get());for(size_t i=0;i<pixels;++i)reference[i]+=(.2126f*still[i*4]+.7152f*still[i*4+1]+.0722f*still[i*4+2])/average;}}
    Save(out/"rt-settled.png",Pixels(device,context,target.Get()),Width,Height); // converged image at the end pose (compare runs)
    // Overall brightness (exposure still adapting, or energy lost in motion) is reported apart and divided out.
    double movingSum=0,referenceSum=0;for(size_t i=0;i<pixels;++i){movingSum+=.2126f*last[i*4]+.7152f*last[i*4+1]+.0722f*last[i*4+2];referenceSum+=reference[i];}const float scale=float(referenceSum/std::max(1.0,movingSum));
    std::vector<float> error;std::vector<unsigned char> map(pixels*4);
    for(UINT y=1;y+1<Height;++y)for(UINT x=1;x+1<Width;++x){const size_t i=size_t(y)*Width+x;const float gradient=std::max(std::abs(reference[i+1]-reference[i-1]),std::abs(reference[i+Width]-reference[i-Width]));
     const float e=std::abs((.2126f*last[i*4]+.7152f*last[i*4+1]+.0722f*last[i*4+2])*scale-reference[i]);const auto v=static_cast<unsigned char>(std::min(255.f,e*8));map[i*4]=map[i*4+1]=map[i*4+2]=v;map[i*4+3]=255;if(gradient<6)error.push_back(e);}
    renderer.SetAutoExposure(!fixedExposure,1.5f);Save(out/"rt-moving-error.png",map,Width,Height);std::sort(error.begin(),error.end());const double meanError=std::accumulate(error.begin(),error.end(),0.0)/std::max<size_t>(1,error.size());
    detail+=" / moving brightness x"+std::to_string(1/scale)+" error mean "+std::to_string(meanError)+" p95 "+std::to_string(error[error.size()*95/100])+" p99 "+std::to_string(error[error.size()*99/100]);}
   Save(out/(std::string("rt-ultra-")+(moving?"moving":"still")+".png"),image,Width,Height);report("rt-ultra",moving?"moving":"still",frames,gpu,detail);}}
 std::cout<<"done\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
