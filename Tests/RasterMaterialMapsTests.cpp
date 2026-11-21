// Raster emission and ambient-occlusion maps (C-6): the raster profile uses the same emissive /
// occlusion textures as RT. A face whose emission map is red on one half glows only there; a
// black AO map darkens the image-based ambient light of a white face. C-9: a height map moves the
// shading UV along the view ray (parallax occlusion mapping) by about heightScale x tan(view angle).
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Raster map test D3D12 operation failed");}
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
static std::shared_ptr<Texture> Halves(D3D12Device& device,D3D12CommandContext& context,std::array<std::uint8_t,3> left,std::array<std::uint8_t,3> right,TextureColorSpace space){
    std::vector<std::uint8_t> rgba;for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){auto& c=x<8?left:right;rgba.insert(rgba.end(),{c[0],c[1],c[2],255});}return std::make_shared<Texture>(device,context,16,16,rgba,space);}
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
    D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    const UINT size=128;D3D12Pipeline pipeline(device,size,size);pipeline.SetTaaEnabled(false);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=size;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
    Camera camera;camera.LookAt({0,0,-1.3f},{0,0,0});const float clear[4]={0,0,0,1};
    // Mean RGB of a pixel rectangle after a few frames.
    auto render=[&](Scene& scene,UINT x0,UINT x1){std::array<double,3> sum{};for(int frame=0;frame<4;++frame)context.RenderScene(target.Get(),rtv,clear,pipeline,scene,camera.GetViewProjection(1),camera.GetPosition());
        auto pixels=Pixels(device,context,target.Get());unsigned n=0;for(UINT y=48;y<80;++y)for(UINT x=x0;x<x1;++x){for(int c=0;c<3;++c)sum[c]+=pixels[(size_t(y)*size+x)*4+c];++n;}return std::array<double,3>{sum[0]/n,sum[1]/n,sum[2]/n};};
    // 1) Emission map: red on one half of the front face only.
    {Scene scene;SceneObject o;o.mesh=cube;o.material.baseColor={0,0,0,1};o.material.emissiveColor={3,3,3};o.material.emissiveTexture=Halves(device,context,{255,0,0},{0,0,0},TextureColorSpace::SRGB);scene.Add(o);
     auto left=render(scene,30,58),right=render(scene,70,98);std::cout<<"raster emission map left "<<left[0]<<','<<left[1]<<" right "<<right[0]<<','<<right[1]<<'\n';
     const double bright=std::max(left[0],right[0]),dark=std::min(left[0],right[0]);// sRGB 8-bit output: the unlit half keeps only the ambient light of the black base.
     const auto& lit=left[0]>right[0]?left:right;const auto& unlit=left[0]>right[0]?right:left;Need(bright-dark>100&&std::abs(lit[1]-unlit[1])<10,"Raster emission map was not applied");}
    // 2) Occlusion map darkens the ambient term of a white face.
    auto shade=[&](bool occluded){Scene scene;SceneObject o;o.mesh=cube;o.material.baseColor={.9f,.9f,.9f,1};o.material.roughness=.9f;if(occluded){o.material.occlusionTexture=Halves(device,context,{0,0,0},{0,0,0},TextureColorSpace::Linear);o.material.occlusionStrength=1;}scene.Add(o);auto c=render(scene,40,88);return c[1];};
    const double open=shade(false),closed=shade(true);std::cout<<"raster ambient: no AO "<<open<<", black AO "<<closed<<'\n';Need(closed<open*.85,"Raster occlusion map did not darken the ambient light");
    // 3) Height map: red/green albedo halves seen from the side. A white (high) height map keeps the
    // boundary in place; a black (deep) one shifts it; heightScale 0 disables the map.
    auto boundary=[&](std::shared_ptr<Texture> height,float scale){Scene scene;SceneObject o;o.mesh=cube;o.material.albedoTexture=Halves(device,context,{230,20,20},{20,230,20},TextureColorSpace::SRGB);o.material.heightTexture=height;o.material.heightScale=scale;o.material.roughness=.9f;scene.Add(o);
        Camera side;side.LookAt({-.75f,0,-1.25f},{0,0,0});for(int frame=0;frame<4;++frame)context.RenderScene(target.Get(),rtv,clear,pipeline,scene,side.GetViewProjection(1),side.GetPosition());auto pixels=Pixels(device,context,target.Get());
        auto kind=[&](UINT x){auto* p=&pixels[(size_t(64)*size+x)*4];return p[0]>p[1]+40?1:p[1]>p[0]+40?2:0;};// The last red-to-green edge of the row is on the front face (the left side face also shows one).
        double edge=-1;for(UINT x=0;x+4<size;++x)if(kind(x)==1)for(UINT d=1;d<=4;++d){int b=kind(x+d);if(b==2){edge=x+d*.5;break;}if(b==1)break;}return edge;};
    const auto white=Halves(device,context,{255,255,255},{255,255,255},TextureColorSpace::Linear),black=Halves(device,context,{0,0,0},{0,0,0},TextureColorSpace::Linear);
    const double flat=boundary(nullptr,0),high=boundary(white,.2f),deep=boundary(black,.2f),off=boundary(black,0);
    std::cout<<"raster parallax boundary column: no map "<<flat<<", white "<<high<<", black "<<deep<<", scale 0 "<<off<<'\n';
    Need(flat>0&&std::abs(high-flat)<1.5&&std::abs(off-flat)<1.5,"Height map changed the image without relief");Need(deep>0&&std::abs(deep-flat)>8,"Height map did not shift the shading UV");
    // RT (C-9 in the path tracer): the same relief moves the boundary the same way.
    if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){D3D12RtRenderer renderer(device);renderer.Resize(size,size);renderer.SetAccumulationEnabled(true);renderer.SetPathOptions(false,1,false);
     auto rtBoundary=[&](std::shared_ptr<Texture> height,float scale){Scene scene;SceneObject o;o.mesh=cube;o.material.albedoTexture=Halves(device,context,{230,20,20},{20,230,20},TextureColorSpace::SRGB);o.material.heightTexture=height;o.material.heightScale=scale;o.material.roughness=.9f;scene.Add(o);Light light;light.position={-.6f,.3f,-1.4f};light.range=10;light.intensity=6;light.castsShadow=false;scene.AddLight(light);
      Camera side;side.LookAt({-.75f,0,-1.25f},{0,0,0});renderer.Prepare(device,context,scene);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);for(int frame=0;frame<16;++frame)context.RenderRt(target.Get(),renderer,scene,side.GetViewProjection(1),side.GetPosition(),false);auto pixels=Pixels(device,context,target.Get());
      auto kind=[&](UINT x){auto* p=&pixels[(size_t(64)*size+x)*4];return p[0]>p[1]+20?1:p[1]>p[0]+20?2:0;};
      double edge=-1;for(UINT x=0;x+4<size;++x)if(kind(x)==1)for(UINT d=1;d<=4;++d){int b=kind(x+d);if(b==2){edge=x+d*.5;break;}if(b==1)break;}if(edge<0){std::cerr<<"RT row 64:";for(UINT x=0;x<size;x+=8){auto* p=&pixels[(size_t(64)*size+x)*4];std::cerr<<' '<<int(p[0])<<'/'<<int(p[1])<<'/'<<int(p[2]);}std::cerr<<'\n';}return edge;};
     const double rtFlat=rtBoundary(nullptr,0),rtHigh=rtBoundary(white,.2f),rtDeep=rtBoundary(black,.2f),rtOff=rtBoundary(black,0);
     std::cout<<"RT parallax boundary column: no map "<<rtFlat<<", white "<<rtHigh<<", black "<<rtDeep<<", scale 0 "<<rtOff<<'\n';
     Need(rtFlat>0&&std::abs(rtHigh-rtFlat)<1.5&&std::abs(rtOff-rtFlat)<1.5,"RT height map changed the image without relief");Need(rtDeep>0&&std::abs(rtDeep-rtFlat)>8,"RT height map did not shift the shading UV");
     // RT layer maps (lobes variant): the white half of each map turns its layer on; anisotropy and a detail map change their half.
     auto rtHalves=[&](auto setup){Scene scene;SceneObject o;o.mesh=cube;o.material.baseColor={.15f,.15f,.15f,1};o.material.roughness=.85f;setup(o.material);scene.Add(o);Light light;light.position={.3f,.4f,-1.2f};light.range=10;light.intensity=4;light.castsShadow=false;scene.AddLight(light);
      renderer.Prepare(device,context,scene);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);for(int frame=0;frame<24;++frame)context.RenderRt(target.Get(),renderer,scene,camera.GetViewProjection(1),camera.GetPosition(),false);auto pixels=Pixels(device,context,target.Get());
      auto mean=[&](UINT x0,UINT x1){double s=0;unsigned n=0;for(UINT y=48;y<80;++y)for(UINT x=x0;x<x1;++x){s+=pixels[(size_t(y)*size+x)*4+1];++n;}return s/n;};return std::make_pair(mean(30,58),mean(70,98));};
     const auto on=Halves(device,context,{255,255,255},{0,0,0},TextureColorSpace::Linear);
     auto [plainLeft,plainRight]=rtHalves([&](Material&){});
     const auto coatMap=[&]{std::vector<std::uint8_t> rgba;for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x)rgba.insert(rgba.end(),{255,255,std::uint8_t(x<8?200:128),128});return std::make_shared<Texture>(device,context,16,16,rgba,TextureColorSpace::Linear);}();
     auto [coatLeft,coatRight]=rtHalves([&](Material& m){m.clearcoat=1;m.clearcoatRoughness=.05f;m.coatTexture=on;});
     auto [sheenLeft,sheenRight]=rtHalves([&](Material& m){m.sheenColor={1,1,1};m.sheenRoughness=.4f;m.sheenTexture=on;});
     auto [isoLeft,isoRight]=rtHalves([&](Material& m){m.metallic=1;m.baseColor={.9f,.9f,.9f,1};m.roughness=.3f;});
     auto [anisoLeft,anisoRight]=rtHalves([&](Material& m){m.metallic=1;m.baseColor={.9f,.9f,.9f,1};m.roughness=.3f;m.anisotropyStrength=1;m.anisotropyTexture=Halves(device,context,{255,128,255},{255,128,0},TextureColorSpace::Linear);});
     auto [detailLeft,detailRight]=rtHalves([&](Material& m){m.metallic=1;m.baseColor={.9f,.9f,.9f,1};m.roughness=.3f;m.detailTexture=Halves(device,context,{200,128,220},{128,128,255},TextureColorSpace::Linear);m.detailMapScale=1;m.detailMapStrength=1;});
     std::cout<<"RT plain "<<plainLeft<<" / "<<plainRight<<", coat map "<<coatLeft<<" / "<<coatRight<<", sheen map "<<sheenLeft<<" / "<<sheenRight<<", anisotropy "<<anisoLeft<<" / "<<anisoRight<<" (isotropic "<<isoLeft<<" / "<<isoRight<<"), detail map "<<detailLeft<<" / "<<detailRight<<'\n';
     Need(std::abs(plainLeft-plainRight)<25,"RT plain halves differ");Need(std::abs(coatLeft-plainLeft)>3&&std::abs(coatRight-plainRight)<2,"RT clear coat map did not mask the coat");Need(std::abs(sheenLeft-plainLeft)>3&&std::abs(sheenRight-plainRight)<2,"RT sheen map did not mask the sheen");
     Need(std::abs(anisoLeft-isoLeft)>2&&std::abs(anisoRight-isoRight)<2,"RT anisotropy map did not change only its half");Need(std::abs(detailLeft-detailRight)>4,"RT detail normal map not applied");
     // E999 v10 clear coat normal (coat map BA): tilted on the left half, flat on the right.
     auto [coatFlatLeft,coatFlatRight]=rtHalves([&](Material& m){m.clearcoat=1;m.clearcoatRoughness=.05f;m.coatTexture=coatMap;});
     auto [coatBumpLeft,coatBumpRight]=rtHalves([&](Material& m){m.clearcoat=1;m.clearcoatRoughness=.05f;m.coatTexture=coatMap;m.coatNormal=true;});
     std::cout<<"RT coat normal off "<<coatFlatLeft<<" / "<<coatFlatRight<<", on "<<coatBumpLeft<<" / "<<coatBumpRight<<'\n';
     Need(std::abs(coatBumpLeft-coatFlatLeft)>1.5&&std::abs(coatBumpRight-coatFlatRight)<1.5,"RT clear coat normal map not applied to its half");
     // Procedural micro detail (weave / pores): the image changes pixel by pixel against no detail.
     auto rtImage=[&](unsigned kind){Scene scene;SceneObject o;o.mesh=cube;o.material.baseColor={.9f,.9f,.9f,1};o.material.metallic=1;o.material.roughness=.3f;o.material.detail=kind;o.material.detailScale=12;o.material.detailStrength=1;scene.Add(o);Light light;light.position={.3f,.4f,-1.2f};light.range=10;light.intensity=4;light.castsShadow=false;scene.AddLight(light);
      renderer.Prepare(device,context,scene);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);for(int frame=0;frame<24;++frame)context.RenderRt(target.Get(),renderer,scene,camera.GetViewProjection(1),camera.GetPosition(),false);return Pixels(device,context,target.Get());};
     auto change=[&](const std::vector<unsigned char>& a,const std::vector<unsigned char>& b){double s=0;unsigned n=0;for(UINT y=40;y<88;++y)for(UINT x=40;x<88;++x){s+=std::abs(int(a[(size_t(y)*size+x)*4+1])-int(b[(size_t(y)*size+x)*4+1]));++n;}return s/n;};
     const auto none=rtImage(0),noneAgain=rtImage(0),weave=rtImage(1),pores=rtImage(2);const double noise=change(none,noneAgain),weaveChange=change(none,weave),poreChange=change(none,pores);
     std::cout<<"RT procedural detail change: noise "<<noise<<", weave "<<weaveChange<<", pores "<<poreChange<<'\n';Need(weaveChange>noise+3&&poreChange>noise+3,"RT procedural detail not applied");}
    // 4) Layer maps (E999 v9 / script): a white-left / black-right map turns the layer on only on the left half of the front face.
    {auto halves=[&](auto setup){Scene scene;SceneObject o;o.mesh=cube;o.material.baseColor={.15f,.15f,.15f,1};o.material.roughness=.85f;setup(o.material);scene.Add(o);return std::make_pair(render(scene,30,58),render(scene,70,98));};
     const auto on=Halves(device,context,{255,255,255},{0,0,0},TextureColorSpace::Linear);
     auto [coatLeft,coatRight]=halves([&](Material& m){m.clearcoat=1;m.clearcoatRoughness=.05f;m.coatTexture=on;});
     auto [sheenLeft,sheenRight]=halves([&](Material& m){m.sheenColor={1,1,1};m.sheenRoughness=.4f;m.sheenTexture=on;});
     auto [plainLeft,plainRight]=halves([&](Material&){});
     std::cout<<"raster coat map left "<<coatLeft[1]<<" right "<<coatRight[1]<<", sheen map left "<<sheenLeft[1]<<" right "<<sheenRight[1]<<", plain "<<plainLeft[1]<<" / "<<plainRight[1]<<'\n';
     Need(std::abs(plainLeft[1]-plainRight[1])<3,"Plain halves differ");Need(std::abs(coatLeft[1]-coatRight[1])>4,"Raster clear coat map did not mask the coat");Need(std::abs(sheenLeft[1]-sheenRight[1])>3,"Raster sheen map did not mask the sheen");
     // Anisotropy stretches a glossy metal's reflections; a tilted detail normal map changes the shading of its half.
     auto [isoLeft,isoRight]=halves([&](Material& m){m.metallic=1;m.baseColor={.9f,.9f,.9f,1};m.roughness=.35f;});
     auto [anisoLeft,anisoRight]=halves([&](Material& m){m.metallic=1;m.baseColor={.9f,.9f,.9f,1};m.roughness=.35f;m.anisotropyStrength=1;m.anisotropyTexture=Halves(device,context,{255,128,255},{255,128,0},TextureColorSpace::Linear);});
     auto [detailLeft,detailRight]=halves([&](Material& m){m.baseColor={.9f,.9f,.9f,1};m.roughness=.9f;m.detailTexture=Halves(device,context,{128,250,140},{128,128,255},TextureColorSpace::Linear);m.detailMapScale=1;m.detailMapStrength=1;});
     std::cout<<"raster anisotropy left "<<anisoLeft[1]<<" (isotropic "<<isoLeft[1]<<") right "<<anisoRight[1]<<", detail map left "<<detailLeft[1]<<" right "<<detailRight[1]<<'\n';
     Need(std::abs(anisoLeft[1]-isoLeft[1])>2&&std::abs(anisoRight[1]-isoRight[1])<2,"Raster anisotropy map did not change only its half");Need(std::abs(detailLeft[1]-detailRight[1])>4,"Raster detail normal map not applied");
     // E999 v10 clear coat normal (coat map BA): tilted on the left half, flat on the right.
     const auto coatMap=[&]{std::vector<std::uint8_t> rgba;for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x)rgba.insert(rgba.end(),{255,255,std::uint8_t(x<8?250:128),128});return std::make_shared<Texture>(device,context,16,16,rgba,TextureColorSpace::Linear);}();
     auto [coatFlatLeft,coatFlatRight]=halves([&](Material& m){m.clearcoat=1;m.clearcoatRoughness=.05f;m.coatTexture=coatMap;});
     auto [coatBumpLeft,coatBumpRight]=halves([&](Material& m){m.clearcoat=1;m.clearcoatRoughness=.05f;m.coatTexture=coatMap;m.coatNormal=true;});
     std::cout<<"raster coat normal off "<<coatFlatLeft[1]<<" / "<<coatFlatRight[1]<<", on "<<coatBumpLeft[1]<<" / "<<coatBumpRight[1]<<'\n';
     Need(std::abs(coatBumpLeft[1]-coatFlatLeft[1])>.8&&std::abs(coatBumpRight[1]-coatFlatRight[1])<.3,"Raster clear coat normal map not applied to its half");}
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Raster emission / occlusion / height maps and RT height maps passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
