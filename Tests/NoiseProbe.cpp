// Noise probe (diagnostic tool, not a CTest): renders the gallery with a moving camera in the raster
// renderer (high-preset effects) and the RT renderer (ultra lighting, NRD and, when available, DLSS
// Ray Reconstruction), writes PNGs to the output folder and prints a noise score: the median
// absolute Laplacian of luminance over flat regions (edges excluded), in 8-bit units.
//   NoiseProbe <output folder> [frames]
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12Dlss.h"
#include "Engine/renderer/D3D12/D3D12LightBaker.h"
#include "Engine/renderer/D3D12/D3D12DisplayScaler.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/renderer/scene/GalleryScene.h"
#include "Engine/world/Scene.h"
#include <DirectXTex.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Noise probe D3D12 operation failed");}
constexpr UINT Width=960,Height=540;
static std::vector<unsigned char> Pixels(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* target){
 context.WaitForGpu();auto desc=target->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={target,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=target;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&data));const size_t row=size_t(desc.Width)*4;std::vector<unsigned char> pixels(row*desc.Height);
 for(UINT y=0;y<desc.Height;++y)std::memcpy(pixels.data()+y*row,static_cast<unsigned char*>(data)+footprint.Offset+y*footprint.Footprint.RowPitch,row);D3D12_RANGE none{0,0};readback->Unmap(0,&none);return pixels;
}
static double NoiseScore(const std::vector<unsigned char>& rgba,UINT w,UINT h){
 std::vector<float> l(size_t(w)*h),blur(l.size());for(size_t i=0;i<l.size();++i)l[i]=.2126f*rgba[i*4]+.7152f*rgba[i*4+1]+.0722f*rgba[i*4+2];
 for(UINT y=2;y+2<h;++y)for(UINT x=2;x+2<w;++x){float s=0;for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx)s+=l[(y+dy)*w+x+dx];blur[size_t(y)*w+x]=s/25;}
 std::vector<float> values;for(UINT y=3;y+3<h;++y)for(UINT x=3;x+3<w;++x){const size_t i=size_t(y)*w+x;const float gx=blur[i+1]-blur[i-1],gy=blur[i+w]-blur[i-w];if(std::sqrt(gx*gx+gy*gy)>2)continue; // flat only
  values.push_back(std::abs(4*l[i]-l[i-1]-l[i+1]-l[i-w]-l[i+w]));}
 if(values.empty())return 0;std::nth_element(values.begin(),values.begin()+values.size()/2,values.end());return values[values.size()/2];
}
// Isolated bright pixels (speckles) per 100k pixels: luminance > 1.8x and > 6 above the mean of its 8 neighbours.
static double Speckles(const std::vector<unsigned char>& rgba,UINT w,UINT h){auto lum=[&](size_t i){return .2126f*rgba[i*4]+.7152f*rgba[i*4+1]+.0722f*rgba[i*4+2];};size_t count=0;
 for(UINT y=1;y+1<h;++y)for(UINT x=1;x+1<w;++x){const size_t i=size_t(y)*w+x;float mean=0;for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(dx||dy)mean+=lum(size_t(std::ptrdiff_t(i)+std::ptrdiff_t(dy)*std::ptrdiff_t(w)+dx));mean/=8;const float c=lum(i);if(c>mean*1.8f&&c-mean>6)++count;}
 return count*100000.0/(double(w)*h);}
static void Save(const std::filesystem::path& file,const std::vector<unsigned char>& rgba,UINT w,UINT h){DirectX::Image image{w,h,DXGI_FORMAT_R8G8B8A8_UNORM,size_t(w)*4,size_t(w)*4*h,const_cast<uint8_t*>(rgba.data())};
 Check(DirectX::SaveToWICFile(image,DirectX::WIC_FLAGS_FORCE_SRGB,DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG),file.c_str()));}
int main(int argc,char** argv){try{
 std::cout.setf(std::ios::unitbuf);if(argc<2)throw std::runtime_error("NoiseProbe <output folder> [frames]");const std::filesystem::path out=argv[1];std::filesystem::create_directories(out);const int frames=argc>2?std::stoi(argv[2]):90;
 CoInitializeEx(nullptr,COINIT_MULTITHREADED);D3D12Device device(true);D3D12CommandContext context(device);Scene gallery=CreateGalleryScene(device,context);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=Width;desc.Height=Height;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
 auto move=[&](Camera& camera,int frame){camera.Rotate(std::sin(frame*.15f)*.8f,0);camera.Move(0,.01f*std::cos(frame*.1f),0,1);};
 const float aspect=float(Width)/Height;const float clear[4]={0,0,0,1};
 {D3D12Pipeline pipeline(device,Width,Height);pipeline.SetTaaEnabled(true);pipeline.SetBloomEnabled(true);pipeline.SetGtaoEnabled(true);pipeline.SetSsaoEnabled(false);pipeline.SetSsrEnabled(true);pipeline.SetSsrSteps(64);pipeline.SetFogEnabled(true);pipeline.SetFogDensity(0.0008f);pipeline.SetFogDistance(6.f,6.f);pipeline.SetFogColor({0.12f,0.16f,0.2f});pipeline.SetVolumetricEnabled(true);pipeline.SetLocalVolumetricEnabled(true);pipeline.SetSceneLighting(.25f,0);pipeline.SetAutoExposureEnabled(false);pipeline.SetExposureEV(-.3f);pipeline.SetFilmicToneMapping(true);
  for(const int variant:{0,1,2,3,4}){const bool moving=variant==1||variant>=3;pipeline.SetVolumetricEnabled(variant!=2&&variant!=4);pipeline.SetLocalVolumetricEnabled(variant!=2&&variant!=4);pipeline.SetHalfFog(variant!=3);Camera camera;SetGalleryCamera(camera);pipeline.ResetTaaHistory();for(int f=0;f<frames;++f){if(moving)move(camera,f);context.RenderScene(target.Get(),rtv,clear,pipeline,gallery,camera.GetViewProjection(aspect),camera.GetPosition());}
   const auto pixels=Pixels(device,context,target.Get());const auto name=std::string("raster-")+(variant==2?"no-scattering":variant==3?"moving-fullfog":variant==4?"moving-no-scattering":moving?"moving":"still");Save(out/(name+".png"),pixels,Width,Height);std::cout<<name<<" noise "<<NoiseScore(pixels,Width,Height)<<" speckles "<<Speckles(pixels,Width,Height)<<'\n';}
  // High preset look: baked lighting (RT bake of the gallery) in the raster renderer, scattering off.
  if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){D3D12LightBaker::Settings settings;settings.spacing=1.5f;settings.maxProbes=1024;D3D12LightBaker baker(device,context,gallery,settings);while(!baker.Step(context,1000)){}
   context.WaitForGpu();pipeline.SetBakedLighting(device,&baker.Result());pipeline.SetVolumetricEnabled(false);pipeline.SetLocalVolumetricEnabled(false);Camera camera;SetGalleryCamera(camera);pipeline.ResetTaaHistory();
   for(int f=0;f<frames;++f)context.RenderScene(target.Get(),rtv,clear,pipeline,gallery,camera.GetViewProjection(aspect),camera.GetPosition());const auto pixels=Pixels(device,context,target.Get());Save(out/"raster-baked.png",pixels,Width,Height);pipeline.SetExposureEV(1.5f);pipeline.ResetTaaHistory();for(int f=0;f<frames;++f)context.RenderScene(target.Get(),rtv,clear,pipeline,gallery,camera.GetViewProjection(aspect),camera.GetPosition());Save(out/"raster-baked-ev15.png",Pixels(device,context,target.Get()),Width,Height);pipeline.SetExposureEV(-.3f);
   for(int v=0;v<3;++v){pipeline.SetFogEnabled(v!=0);pipeline.SetBloomEnabled(v!=1);pipeline.SetTaaEnabled(v!=2);pipeline.ResetTaaHistory();for(int f=0;f<frames;++f)context.RenderScene(target.Get(),rtv,clear,pipeline,gallery,camera.GetViewProjection(aspect),camera.GetPosition());const char* names[]={"raster-baked-nofog","raster-baked-nobloom","raster-baked-notaa"};Save(out/(std::string(names[v])+".png"),Pixels(device,context,target.Get()),Width,Height);}
   pipeline.SetFogEnabled(true);pipeline.SetBloomEnabled(true);pipeline.SetTaaEnabled(true);
   for(int v=0;v<2;++v){pipeline.SetSceneLighting(v==0?0.f:.25f,0);pipeline.SetSsrEnabled(v!=1);pipeline.ResetTaaHistory();for(int f=0;f<frames;++f)context.RenderScene(target.Get(),rtv,clear,pipeline,gallery,camera.GetViewProjection(aspect),camera.GetPosition());Save(out/(v==0?"raster-baked-noenv.png":"raster-baked-nossr.png"),Pixels(device,context,target.Get()),Width,Height);}
   pipeline.SetSceneLighting(.25f,0);pipeline.SetSsrEnabled(true);
   std::cout<<"raster-baked ("<<baker.Result().nx<<"x"<<baker.Result().ny<<"x"<<baker.Result().nz<<" probes) speckles "<<Speckles(pixels,Width,Height)<<'\n';}}
 if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){
  D3D12RtRenderer renderer(device);renderer.Resize(Width,Height);renderer.SetPathOptions(true,3,true);renderer.SetReStirEnabled(device,context,true);renderer.SetReStirGiEnabled(context,true);renderer.SetNrdEnabled(context,true);renderer.SetBloom(true,.09f);renderer.SetFog(true,.0008f,6);renderer.SetExposureEV(1.5f);
  renderer.Prepare(device,context,gallery);
  // Which feature leaves speckles in a still view (90 frames each)?
  for(int variant=0;variant<4;++variant){const bool nrd=variant==0||variant==3,di=variant==1||variant==3,gi=variant==2||variant==3;renderer.SetNrdEnabled(context,nrd);renderer.SetReStirEnabled(device,context,di);renderer.SetReStirGiEnabled(context,gi);
   Camera camera;SetGalleryCamera(camera);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);for(int f=0;f<frames;++f)context.RenderRt(target.Get(),renderer,gallery,camera.GetViewProjection(aspect),camera.GetPosition(),true);
   const auto pixels=Pixels(device,context,target.Get());const char* names[]={"nrd-only","restir-di-only","restir-gi-only","all"};Save(out/(std::string("rt-variant-")+names[variant]+".png"),pixels,Width,Height);std::cout<<"rt-variant-"<<names[variant]<<" speckles "<<Speckles(pixels,Width,Height)<<'\n';}  // Fallback without RR while moving: NRD versus the engine spatial filter (both with ReSTIR DI/GI).
  for(const bool nrd:{true,false}){renderer.SetNrdEnabled(context,nrd);renderer.SetReStirEnabled(device,context,true);renderer.SetReStirGiEnabled(context,true);Camera camera;SetGalleryCamera(camera);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);
   for(int f=0;f<90;++f){camera.Rotate(std::sin(f*.15f)*.8f,0);context.RenderRt(target.Get(),renderer,gallery,camera.GetViewProjection(aspect),camera.GetPosition(),true);}
   const auto pixels=Pixels(device,context,target.Get());const auto name=std::string("rt-fallback-moving-")+(nrd?"nrd":"spatial");Save(out/(name+".png"),pixels,Width,Height);std::cout<<name<<" speckles "<<Speckles(pixels,Width,Height)<<'\n';}
  // Reference: pure progressive accumulation (no NRD / ReSTIR), long still render.
  {renderer.SetNrdEnabled(context,false);renderer.SetReStirEnabled(device,context,false);renderer.SetReStirGiEnabled(context,false);Camera camera;SetGalleryCamera(camera);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);
   for(int f=0;f<frames*3;++f)context.RenderRt(target.Get(),renderer,gallery,camera.GetViewProjection(aspect),camera.GetPosition(),true);const auto pixels=Pixels(device,context,target.Get());Save(out/"rt-accumulated-still.png",pixels,Width,Height);std::cout<<"rt-accumulated-still noise "<<NoiseScore(pixels,Width,Height)<<'\n';
   renderer.SetNrdEnabled(context,true);renderer.SetReStirEnabled(device,context,true);renderer.SetReStirGiEnabled(context,true);}
  for(const bool rr:{false,true}){
   if(rr){if(!device.Dlss()||!device.Dlss()->RayReconstructionSupported()){std::cout<<"RR unavailable\n";break;}renderer.Resize(Width,Height);renderer.SetDlssOptions(device,context,2,0,1,true);}
   D3D12DisplayScaler display(device);display.Resize(Width,Height,Width,Height);
   for(const bool moving:{false,true}){Camera camera;SetGalleryCamera(camera);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);for(int f=0;f<frames;++f){if(moving)move(camera,f);if(device.Dlss())device.Dlss()->Begin(unsigned(f));context.RenderRt(display.Source(),renderer,gallery,camera.GetViewProjection(aspect),camera.GetPosition(),true,&display,target.Get());if(device.Dlss()){device.Dlss()->Present(false);device.Dlss()->Present(true);}}
    const auto pixels=Pixels(device,context,target.Get());const auto name=std::string("rt-")+(rr?"rr-":"nrd-")+(moving?"moving":"still");Save(out/(name+".png"),pixels,Width,Height);std::cout<<name<<" noise "<<NoiseScore(pixels,Width,Height)<<" speckles "<<Speckles(pixels,Width,Height)<<'\n';}}
 }
 return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
