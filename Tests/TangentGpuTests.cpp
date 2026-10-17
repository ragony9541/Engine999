// Vertex tangents (C-10). A 12-segment UV sphere with a constant tilted normal map (strongly
// along the tangent) shows the faceting of per-triangle UV tangents; the same mesh with smooth
// MikkTSpace-style vertex tangents must shade more smoothly in Raster and RT.
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Tangent test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static std::vector<float> Green(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* image,D3D12_RESOURCE_STATES state){
 context.WaitForGpu();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,state,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));std::vector<float> values(size_t(desc.Width)*desc.Height);const bool half=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
 for(UINT y=0;y<desc.Height;++y){auto* row=static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch;for(UINT x=0;x<desc.Width;++x)values[size_t(y)*desc.Width+x]=half?PackedVector::XMConvertHalfToFloat(reinterpret_cast<const PackedVector::HALF*>(row)[x*4+1]):row[x*4+1]/255.f;}
 D3D12_RANGE none{0,0};readback->Unmap(0,&none);return values;
}
// Mean absolute second difference along rows inside the bright disc: facet edges are kinks.
static double Kinks(const std::vector<float>& g,UINT size){double sum=0;unsigned n=0;for(UINT y=size/4;y<size*3/4;++y)for(UINT x=size/4+1;x+1<size*3/4;++x){const float a=g[size_t(y)*size+x-1],b=g[size_t(y)*size+x],c=g[size_t(y)*size+x+1];if(a<.02f||b<.02f||c<.02f)continue;sum+=std::abs(a-2*b+c);++n;}return n?sum/n:0;}
static std::shared_ptr<Mesh> Sphere(D3D12Device& device,D3D12CommandContext& context,bool tangents){
 const unsigned segments=12,rings=8;std::vector<MeshVertex> v;std::vector<std::uint32_t> i;
 for(unsigned r=0;r<=rings;++r)for(unsigned s=0;s<=segments;++s){const float theta=3.14159265f*r/rings,phi=2*3.14159265f*s/segments;MeshVertex m{};
  const float x=std::sin(theta)*std::cos(phi),y=std::cos(theta),z=std::sin(theta)*std::sin(phi);m.position[0]=.5f*x;m.position[1]=.5f*y;m.position[2]=.5f*z;m.normal[0]=x;m.normal[1]=y;m.normal[2]=z;for(float& c:m.color)c=1;m.uv[0]=float(s)/segments;m.uv[1]=float(r)/rings;
  if(tangents){m.tangent[0]=-std::sin(phi);m.tangent[1]=0;m.tangent[2]=std::cos(phi);m.tangent[3]=1;}v.push_back(m);}
 for(unsigned r=0;r<rings;++r)for(unsigned s=0;s<segments;++s){const std::uint32_t a=r*(segments+1)+s,b=a+1,c=a+segments+1,d=c+1;i.insert(i.end(),{a,b,c,b,d,c});}
 return std::make_shared<Mesh>(device,context,v,i);
}
int main(int argc,char** argv){try{
 bool quick=false;for(int k=1;k<argc;++k)quick|=std::string(argv[k])=="--quick";std::cout.setf(std::ios::unitbuf);
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
 D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
 const auto tilt=std::make_shared<Texture>(device,context,1,1,std::vector<std::uint8_t>{235,128,170,255},TextureColorSpace::Linear); // strong +tangent tilt
 auto scene=[&](bool tangents){Scene s;SceneObject o;o.mesh=Sphere(device,context,tangents);o.material.baseColor={.8f,.8f,.8f,1};o.material.roughness=.6f;o.material.normalTexture=tilt;o.material.normalStrength=1;s.Add(o);Light l;l.position={-1.5f,1,-2};l.range=20;l.intensity=40;l.castsShadow=false;s.AddLight(l);return s;};
 const UINT size=160;Camera camera;camera.LookAt({0,0,-1.6f},{0,0,0});
 // Raster
 D3D12Pipeline pipeline(device,size,size);pipeline.SetTaaEnabled(false);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=size;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
 const float clear[4]={0,0,0,1};
 auto raster=[&](bool tangents){auto s=scene(tangents);for(int f=0;f<3;++f)context.RenderScene(target.Get(),rtv,clear,pipeline,s,camera.GetViewProjection(1),camera.GetPosition());return Kinks(Green(device,context,target.Get(),D3D12_RESOURCE_STATE_COMMON),size);};
 const double rasterFacet=raster(false),rasterSmooth=raster(true);
 std::cout<<"raster kinks: triangle tangents "<<rasterFacet<<", vertex tangents "<<rasterSmooth<<'\n';
 Need(rasterSmooth<rasterFacet*.8,"Raster vertex tangents did not reduce faceting");
 // RT (accumulated so noise does not hide the kinks)
 if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){
  D3D12RtRenderer renderer(device);renderer.Resize(size,size);renderer.SetAccumulationEnabled(true);renderer.SetPathOptions(false,1,false);
  auto traced=[&](bool tangents){auto s=scene(tangents);renderer.Prepare(device,context,s);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);for(int f=0;f<(quick?128:256);++f)context.RenderRt(target.Get(),renderer,s,camera.GetViewProjection(1),camera.GetPosition(),true);return Kinks(Green(device,context,renderer.RadianceImage(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS),size);};
  const double rtFacet=traced(false),rtSmooth=traced(true);std::cout<<"RT kinks: triangle tangents "<<rtFacet<<", vertex tangents "<<rtSmooth<<'\n';
  Need(rtSmooth<rtFacet*.8,"RT vertex tangents did not reduce faceting");}
 context.WaitForGpu();for(UINT64 k=0;k<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++k){SIZE_T bytes=0;messages->GetMessage(k,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(k,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"Vertex tangents smooth normal-mapped shading in Raster and RT (debug layer) passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
