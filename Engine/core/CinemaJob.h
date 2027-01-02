#pragma once
#include "Engine/core/CinemaSampling.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/assets/ExrImage.h"
#include <DirectXPackedVector.h>
#include <iomanip>
#include <sstream>
#include <fstream>

struct CinemaJob {
 std::filesystem::path dir;
 unsigned fps=24,frames=4320,samples=e999::cinema_sampling::Default,width=3840,height=2160,index=0;
 bool rr=false,dlaa=false,exr=false,resume=false,passes=false;
 unsigned first=0,last=0;
 std::filesystem::path media;
 std::string plane;
 unsigned mediaCount=0;
 std::filesystem::path texture()const{
  std::ostringstream name;
  name<<"frame_"<<std::setw(6)<<std::setfill('0')<<std::min(index,mediaCount-1)<<".png";
  return media/name.str();
 }
 float lens=-1;
 static constexpr const char* layers[]={"Depth","Normal","ObjectID","Alpha","Motion","Emission"};
 bool ready(const std::filesystem::path& path)const{
  return resume&&std::filesystem::is_regular_file(path)&&std::filesystem::file_size(path)>0;
 }
 std::filesystem::path layer(const char* name)const{
  auto file=output().filename();file.replace_extension(".exr");return dir/name/file;
 }
 bool needGuides()const{
  if(!passes||index<first)return false;
  for(auto name:layers)if(!ready(layer(name)))return true;
  return false;
 }
 std::wstring sequence;
 std::filesystem::path output()const{
  std::wostringstream s;
  s<<L"frame_"<<std::setw(6)<<std::setfill(L'0')<<index<<(exr?L".exr":L".png");
  return dir/s.str();
 }
 void prepare(const std::filesystem::path& project){
  if(rr&&dlaa)throw std::runtime_error("Choose either --rr or --dlaa. RR already runs at native resolution.");
  if(dlaa&&exr)throw std::runtime_error("DLAA is a PNG output option. EXR stores native linear samples.");
  if(first>last||last>=frames||!std::isfinite(lens)||(lens!=-1&&(lens<0||lens>1))||fps<10||fps>120||!frames||frames>999999||!samples||samples>e999::cinema_sampling::Maximum||
     width<64||width>7680||height<64||height>4320)
   throw std::runtime_error("Invalid cinema dimensions, frames, fps or samples.");
  std::filesystem::create_directories(dir);
  auto manifest=dir/"cinema.txt";
  std::ostringstream s;
  s<<std::filesystem::absolute(project).u8string()<<'\n'<<std::filesystem::path(sequence).u8string()<<'\n'
   <<width<<' '<<height<<' '<<fps<<' '<<frames<<' '<<samples<<' '<<exr<<'\n';
  if(!media.empty()){
   if(plane.empty())throw std::runtime_error("Missing screen object name.");
   for(const auto& item:std::filesystem::directory_iterator(media)){
    auto file=item.path().filename().string();
    if(file.size()==16&&file.substr(0,6)=="frame_"&&file.substr(12)==".png")++mediaCount;
   }
   if(!mediaCount)throw std::runtime_error("No frame_000000.png sequence.");
   s<<"screen "<<plane<<" "<<std::filesystem::absolute(media).u8string()<<'\n';
  }
  if(rr)s<<"rr 1\n";
  if(dlaa)s<<"dlaa 1\n";
  if(passes||lens!=-1)s<<"layers "<<passes<<" lens "<<std::setprecision(9)<<lens<<'\n';
  if(resume){
   std::ifstream f(manifest,std::ios::binary);
   if(!f||std::string(std::istreambuf_iterator<char>(f),{})!=s.str())
    throw std::runtime_error("Resume settings differ from cinema.txt.");
  }else{
   if(!std::filesystem::is_empty(dir))throw std::runtime_error("Use an empty output directory or --resume.");
   std::ofstream f(manifest,std::ios::binary);
   f<<s.str();f.close();if(!f)throw std::runtime_error("Cannot create cinema.txt.");
  }
  if(passes)for(auto name:layers)std::filesystem::create_directories(dir/name);
  if(!sequence.empty()){
   if(sequence.find_first_of(L"/\\|:")!=std::wstring::npos)throw std::runtime_error("Use a cutscene name without its extension.");
   SetEnvironmentVariableW(L"E999_AUTOPLAY",(L"sequence|"+sequence).c_str());
  }
 }
 void configure(e999::EngineControls& c)const{
  c.renderer=e999::RendererMode::RayTracing;
  c.renderWidth=width;c.renderHeight=height;c.autoQuality=false;
  c.rtHdr=false;c.frameMultiplier=1;c.dlssQuality=(dlaa||rr)?1:0;c.rtRayReconstruction=rr;
  c.rtHairReconstruction=false;c.rtGi=true;c.rtBounces=8;c.rtAccumulation=true;
  c.rtNrd=c.rtDenoise=c.rtReStirPt=c.rtReStirGi=c.rtReStirDi=c.rtReGir=false;
  c.rtNrc=c.rtSharc=false;
  if(lens>=0){c.rtDof=lens>0;c.rtLensRadius=lens;}
 }
 std::vector<unsigned char> readPixels(e999::D3D12CommandContext& ctx,ID3D12Resource* src,unsigned pixelBytes,bool uav){
  auto desc=src->GetDesc();
  if(desc.Width!=width||desc.Height!=height)throw std::runtime_error("Cinema resolution mismatch.");
  Microsoft::WRL::ComPtr<ID3D12Device> device;
  if(FAILED(src->GetDevice(IID_PPV_ARGS(&device))))throw std::runtime_error("Cinema device unavailable.");
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
  UINT64 bytes=0;
  device->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
  buffer.Width=bytes;buffer.Height=buffer.SampleDesc.Count=1;buffer.DepthOrArraySize=buffer.MipLevels=1;
  buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  Microsoft::WRL::ComPtr<ID3D12Resource> read;
  if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&read))))
   throw std::runtime_error("Cinema readback allocation failed.");
  ctx.ExecuteCompute([&](ID3D12GraphicsCommandList* list){
   D3D12_RESOURCE_BARRIER b{};
   b.Transition={src,0,uav?D3D12_RESOURCE_STATE_UNORDERED_ACCESS:D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};
   list->ResourceBarrier(1,&b);
   D3D12_TEXTURE_COPY_LOCATION dest{},from{};
   dest.pResource=read.Get();dest.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dest.PlacedFootprint=layout;
   from.pResource=src;
   list->CopyTextureRegion(&dest,0,0,0,&from,nullptr);
   std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);
  });
  void* mapped=nullptr;
  if(FAILED(read->Map(0,nullptr,&mapped)))throw std::runtime_error("Cinema readback failed.");
  const size_t stride=size_t(width)*pixelBytes;
  std::vector<unsigned char> pixels(stride*height);
  for(unsigned y=0;y<height;++y)std::memcpy(pixels.data()+stride*y,static_cast<unsigned char*>(mapped)+size_t(y)*layout.Footprint.RowPitch,stride);
  read->Unmap(0,nullptr);
  return pixels;
 }
 void guides(e999::D3D12CommandContext& ctx,ID3D12Resource* emissionId,ID3D12Resource* depth,ID3D12Resource* normal,ID3D12Resource* motion){
  using namespace DirectX::PackedVector;
  const size_t count=size_t(width)*height;
  std::vector<float> rgba(count*4);
  auto save=[&](const char* name,bool half=true){
   const auto path=layer(name);
   if(ready(path))return;
   auto temp=path;temp+=L".part";
   e999::SaveCinemaExr(temp,rgba.data(),width,height,half);
   std::filesystem::rename(temp,path);
  };
  auto scalar=[&](size_t i,float value){
   auto* dst=&rgba[4*i];dst[0]=dst[1]=dst[2]=value;dst[3]=1;
  };
  {
   auto data=readPixels(ctx,emissionId,16,true);
   auto* src=reinterpret_cast<const float*>(data.data());
   for(size_t i=0;i<count;++i)scalar(i,src[4*i+3]);
   save("ObjectID",false);
   for(size_t i=0;i<count;++i)scalar(i,src[4*i+3]>0?1.f:0.f);
   save("Alpha");
   for(size_t i=0;i<count;++i){std::copy_n(src+4*i,3,&rgba[4*i]);rgba[4*i+3]=1;}
   save("Emission");
  }
  {
   auto data=readPixels(ctx,depth,4,true);
   for(size_t i=0;i<count;++i)scalar(i,reinterpret_cast<const float*>(data.data())[i]);
   save("Depth",false);
  }
  for(bool vectors:{false,true}){
   const unsigned channels=vectors?2:4;
   auto data=readPixels(ctx,vectors?motion:normal,channels*2,true);
   auto* src=reinterpret_cast<const HALF*>(data.data());
   for(size_t i=0;i<count;++i){
    auto* dst=&rgba[4*i];
    for(unsigned c=0;c<3;++c)dst[c]=c<channels?XMConvertHalfToFloat(src[channels*i+c]):0;
    if(vectors){dst[0]*=width;dst[1]*=height;if(!index)dst[0]=dst[1]=0;}
    dst[3]=1;
   }
   save(vectors?"Motion":"Normal");
  }
 }
 void write(e999::D3D12CommandContext& ctx,ID3D12Resource* color,ID3D12Resource* linear){
  auto path=output();
  if(index<first||ready(path))return;
  auto temp=path;temp+=L".part";
  auto src=exr?linear:color;
  auto pixels=readPixels(ctx,src,exr?(rr?8:16):4,exr);
  if(exr&&rr){
   // Streamline returns linear RGBA16F. Beauty alpha is opaque.
   const auto* half=reinterpret_cast<const DirectX::PackedVector::HALF*>(pixels.data());
   std::vector<float> rgba(size_t(width)*height*4);
   for(size_t i=0;i<rgba.size();++i)rgba[i]=(i%4==3)?1.f:DirectX::PackedVector::XMConvertHalfToFloat(half[i]);
   e999::SaveCinemaExr(temp,rgba.data(),width,height);
  }else if(exr)e999::SaveCinemaExr(temp,reinterpret_cast<const float*>(pixels.data()),width,height);
  else{
   for(size_t i=0;i<pixels.size();i+=4)std::swap(pixels[i],pixels[i+2]);
   SavePixelsPng(temp.wstring(),width,height,pixels);
  }
  std::filesystem::rename(temp,path);
  std::cout<<"Cinema "<<index-first+1<<"/"<<last-first+1<<std::endl;
 }
};
