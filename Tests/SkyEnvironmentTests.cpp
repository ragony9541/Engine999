// Sky and environment panoramas (2026-10-19): raster physical sky / project HDRI as IBL, raster sun
// direction and colour, RT HDRI sky. CPU: the raster sky panorama follows the RT sky LUT (blue
// noon zenith, red sunset horizon), HDRI LUT mapping and rotation agree between renderers.
// GPU (debug layer): a front-lit face goes dark when the sun moves behind it and takes the sun
// colour; a red / blue panorama tints the raster IBL; night sky is darker than noon; the RT sky
// shows the HDRI and its rotation.
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/renderer/scene/SkyImage.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Sky test D3D12 operation failed");}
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
// 64x32 panorama: colour a for longitudes left of the seam (u < .5), b for the rest.
static HdrImage Panorama(std::array<float,3> a,std::array<float,3> b){HdrImage image;image.width=64;image.height=32;for(int y=0;y<32;++y)for(int x=0;x<64;++x){auto& c=x<32?a:b;image.pixels.insert(image.pixels.end(),c.begin(),c.end());}return image;}
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    // CPU: physical sky panorama.
    {AtmosphereSettings noon;noon.enabled=true;noon.timeOfDay=12;noon.latitude=0;const auto image=AtmosphereEquirect(ComputeAtmosphere(noon),256);
     auto at=[&](const HdrImage& i,int x,int y){const size_t k=(size_t(y)*i.width+x)*3;return std::array<float,3>{i.pixels[k],i.pixels[k+1],i.pixels[k+2]};};
     const auto zenith=at(image,128,2);Need(zenith[2]>zenith[0]*1.3f&&zenith[2]>0,"Noon zenith is not blue");
     AtmosphereSettings dusk=noon;dusk.timeOfDay=18.1f;const auto state=ComputeAtmosphere(dusk);const auto sunset=AtmosphereEquirect(state,256);
     // Horizon pixel towards the sun (u = atan2(z,x)/2pi + .5).
     const int sx=int((std::atan2(state.sunDirection.z,state.sunDirection.x)/6.2831853+.5)*256)%256;const auto horizon=at(sunset,sx,63);
     std::cout<<"noon zenith "<<zenith[0]<<','<<zenith[1]<<','<<zenith[2]<<" sunset horizon "<<horizon[0]<<','<<horizon[1]<<','<<horizon[2]<<'\n';
     Need(horizon[0]>horizon[2],"Sunset horizon towards the sun is not red");
     // HDRI LUT: left half (u<.5, longitude -180..0) red. LUT texel (x,y) with u<.5 must be red.
     const auto halves=Panorama({1,0,0},{0,0,1});auto lut=HdriSkyLut(halves,64,32);Need(lut[16*64+8].x>.9f&&lut[16*64+8].z<.1f&&lut[16*64+56].z>.9f,"HDRI LUT longitude mapping wrong");
     auto turned=HdriSkyLut(halves,64,32,1,180);Need(turned[16*64+8].z>.9f&&turned[16*64+56].x>.9f,"HDRI LUT rotation wrong");
     const auto rotated=TransformHdri(halves,2,180);Need(rotated.pixels[(16*64+8)*3+2]>1.9f&&rotated.pixels[(16*64+56)*3]>1.9f,"Raster HDRI rotation/intensity differs from RT");
     {AtmosphereSettings cloudy=noon;cloudy.clouds=.8f;const auto state=ComputeAtmosphere(cloudy);const auto clear=AtmosphereEquirect(state,256,0),covered=AtmosphereEquirect(state,256,.8f);double change=0,whiteness=0;unsigned n=0;
      for(int y=8;y<56;++y)for(int x=0;x<256;++x){const size_t k=(size_t(y)*256+x)*3;change+=std::abs(covered.pixels[k]-clear.pixels[k]);whiteness+=covered.pixels[k]/std::max(1e-6f,covered.pixels[k+2]);++n;}
      const auto lutClouds=CloudySkyLut(state,.8f,256,128);double lutChange=0;const auto plain=ResizeSkyLut(state.lut,AtmosphereState::LutWidth,AtmosphereState::LutHeight,256,128);for(size_t i=0;i<plain.size();++i)lutChange+=std::abs(lutClouds[i].x-plain[i].x);
      std::cout<<"clouds: sky change "<<change/n<<" red/blue "<<whiteness/n<<" LUT change "<<lutChange/plain.size()<<'\n';
      Need(change/n>.01&&whiteness/n>.6&&lutChange>0,"Clouds did not appear in the sky");
      const auto below=AtmosphereEquirect(state,256,1);Need(std::abs(below.pixels[(size_t(120)*256+10)*3]-clear.pixels[(size_t(120)*256+10)*3])<1e-6f,"Clouds drawn below the horizon");}
     auto big=ResizeSkyLut(std::vector<DirectX::XMFLOAT4>(4*2,{.5f,.25f,.125f,1}),4,2,32,16);Need(std::abs(big[100].x-.5f)<1e-5f,"Sky LUT resize wrong");}
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
    D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    const UINT size=128;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=size;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
    Camera camera;camera.LookAt({0,0,-1.6f},{0,0,0});const float clear[4]={0,0,0,1};
    Scene scene;{SceneObject o;o.mesh=cube;o.material.baseColor={.8f,.8f,.8f,1};o.material.roughness=.9f;scene.Add(o);}
    // Raster: mean RGB of the front face centre.
    {D3D12Pipeline pipeline(device,size,size);pipeline.SetTaaEnabled(false);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);pipeline.SetAutoExposureEnabled(false);
     auto face=[&]{for(int frame=0;frame<4;++frame)context.RenderScene(target.Get(),rtv,clear,pipeline,scene,camera.GetViewProjection(1),camera.GetPosition());auto pixels=Pixels(device,context,target.Get());std::array<double,3> sum{};unsigned n=0;
      for(UINT y=54;y<74;++y)for(UINT x=54;x<74;++x){for(int c=0;c<3;++c)sum[c]+=pixels[(size_t(y)*size+x)*4+c];++n;}return std::array<double,3>{sum[0]/n,sum[1]/n,sum[2]/n};};
     pipeline.SetSceneLighting(0,1);pipeline.SetSun({0,.3f,-1},{1,1,1});const auto front=face();pipeline.SetSun({0,.3f,1},{1,1,1});const auto behind=face();pipeline.SetSun({0,.3f,-1},{1,0,0});const auto red=face();
     std::cout<<"raster sun front "<<front[0]<<" behind "<<behind[0]<<" red sun "<<red[0]<<','<<red[1]<<'\n';
     Need(front[0]>behind[0]+40,"Raster sun direction does not light the facing side");Need(red[0]>red[1]+40,"Raster sun colour not applied");
     pipeline.SetSun({-.3713907f,.7427814f,-.5570860f},{1,1,1});pipeline.SetSceneLighting(1,0);pipeline.SetHdriEnabled(true);
     const auto redPanorama=Panorama({4,0,0},{4,0,0}),bluePanorama=Panorama({0,0,4},{0,0,4});
     context.WaitForGpu();pipeline.SetEnvironmentImage(device,&redPanorama);const auto redIbl=face();context.WaitForGpu();pipeline.SetEnvironmentImage(device,&bluePanorama);const auto blueIbl=face();
     std::cout<<"raster IBL red "<<redIbl[0]<<','<<redIbl[2]<<" blue "<<blueIbl[0]<<','<<blueIbl[2]<<'\n';
     Need(redIbl[0]>redIbl[2]+30&&blueIbl[2]>blueIbl[0]+30,"Raster HDRI panorama does not light the scene");
     AtmosphereSettings sky;sky.enabled=true;sky.timeOfDay=12;auto noonImage=AtmosphereEquirect(ComputeAtmosphere(sky));sky.timeOfDay=0;auto nightImage=AtmosphereEquirect(ComputeAtmosphere(sky));
     context.WaitForGpu();pipeline.SetEnvironmentImage(device,&noonImage);const auto noon=face();context.WaitForGpu();pipeline.SetEnvironmentImage(device,&nightImage);const auto night=face();
     std::cout<<"raster sky noon "<<noon[2]<<" night "<<night[2]<<'\n';Need(noon[2]>night[2]+10,"Raster night sky is not darker than noon");
     context.WaitForGpu();pipeline.SetEnvironmentImage(device,nullptr);face();}
    // RT: the sky seen past the cube shows the HDRI; rotating by 180 degrees swaps the halves.
    if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){
     D3D12RtRenderer renderer(device);renderer.Resize(size,size);renderer.SetPathOptions(false,1,false);renderer.SetBloom(false,0);renderer.SetFog(false,0,0);
     Scene probe;{SceneObject o;o.mesh=cube;o.transform.scale={.05f,.05f,.05f};o.transform.position={0,-2,4};probe.Add(o);}renderer.Prepare(device,context,probe);
     Camera forward;forward.LookAt({0,0,0},{0,0,1}); // +Z: u = atan2(1,0)/2pi + .5 = .75 -> right half of the panorama
     auto skyColour=[&]{renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);for(int frame=0;frame<4;++frame)context.RenderRt(target.Get(),renderer,probe,forward.GetViewProjection(1),forward.GetPosition(),false);auto pixels=Pixels(device,context,target.Get());
      std::array<double,3> sum{};unsigned n=0;for(UINT y=20;y<40;++y)for(UINT x=54;x<74;++x){for(int c=0;c<3;++c)sum[c]+=pixels[(size_t(y)*size+x)*4+c];++n;}return std::array<double,3>{sum[0]/n,sum[1]/n,sum[2]/n};};
     const auto gradient=skyColour();
     auto halves=std::make_shared<HdrImage>(Panorama({2,0,0},{0,0,2}));renderer.SetHdri(context,halves,1,0);const auto shown=skyColour();renderer.SetHdri(context,halves,1,180);const auto turned=skyColour();
     renderer.SetHdri(context,nullptr);const auto back=skyColour();
     std::cout<<"RT sky gradient "<<gradient[0]<<','<<gradient[2]<<" HDRI "<<shown[0]<<','<<shown[2]<<" rotated "<<turned[0]<<','<<turned[2]<<" cleared "<<back[0]<<','<<back[2]<<'\n';
     Need(shown[2]>shown[0]+40,"RT sky does not show the HDRI (+Z is the blue half)");Need(turned[0]>turned[2]+40,"RT HDRI rotation does not move the panorama");
     Need(std::abs(back[0]-gradient[0])<4&&std::abs(back[2]-gradient[2])<4,"Clearing the RT HDRI did not restore the gradient sky");
     AtmosphereSettings sky;sky.enabled=true;sky.timeOfDay=12;renderer.SetAtmosphere(context,sky);const auto clearSky=skyColour();sky.clouds=.9f;renderer.SetAtmosphere(context,sky);const auto cloudySky=skyColour();sky.clouds=0;renderer.SetAtmosphere(context,sky);const auto clearAgain=skyColour();
     std::cout<<"RT physical sky "<<clearSky[0]<<','<<clearSky[2]<<" with clouds "<<cloudySky[0]<<','<<cloudySky[2]<<" cleared "<<clearAgain[0]<<','<<clearAgain[2]<<'\n';
     Need(std::abs(cloudySky[0]-clearSky[0])+std::abs(cloudySky[2]-clearSky[2])>10,"RT clouds did not change the sky");Need(std::abs(clearAgain[0]-clearSky[0])<4,"RT sky did not clear the clouds");
    }else std::cout<<"RT HDRI skipped: DXR 1.1 unavailable\n";
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Sky panorama (noon blue / sunset red), HDRI LUT mapping and rotation, raster sun direction / colour, raster HDRI and physical-sky IBL, RT HDRI sky passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
