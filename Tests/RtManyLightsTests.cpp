// RT local-light capacity: up to RT_MAX_LIGHTS lights in structured buffers.
// 1) Unbiasedness: 4 lights (exact loop) vs the same 4 + 1000 out-of-range lights
//    (RIS path) must converge to the same accumulated radiance.
// 2) 1024 active lights render finite results with and without ReSTIR DI.
// 3) 10000 lights with the light grid keep the mean of sampling every light (with and without ReSTIR DI) at far less noise.
// 4) Scene rejects light 16385; raster keeps the 8 most important for a viewpoint.
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <cmath>
#include <cstdlib>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Many-light test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static double Energy(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer,std::vector<float>* pixels=nullptr){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;
    buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));double sum=0;if(pixels)pixels->clear();
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);
        for(UINT x=0;x<desc.Width;++x){float pixel=0;for(UINT c=0;c<3;++c){float f=PackedVector::XMConvertHalfToFloat(row[x*4+c]);Need(std::isfinite(f)&&f>=0,"Nonfinite/negative radiance");sum+=f;pixel+=f;}if(pixels)pixels->push_back(pixel);}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return sum/(double(desc.Width)*desc.Height*3);
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    auto makeScene=[&](unsigned farLights){Scene s;SceneObject o;o.mesh=cube;o.material.baseColor={.7f,.6f,.5f,1};o.material.roughness=.5f;s.Add(o);
        const XMFLOAT3 nearby[4]={{1.2f,1,-2},{-1.4f,.6f,-1.8f},{0,1.8f,-1.5f},{.8f,-1.2f,-2.2f}};
        for(unsigned i=0;i<4;++i){Light l;l.position=nearby[i];l.range=12;l.intensity=6+3.f*i;l.color={1,.9f-.1f*i,.8f+.05f*i};s.AddLight(l);}
        // Far lights: out of range of everything visible, so they add no energy.
        for(unsigned i=0;i<farLights;++i){Light l;l.position={200.f+float(i%32)*3,200,200.f+float(i/32)*3};l.range=5;l.intensity=50;s.AddLight(l);}
        return s;};
    D3D12RtRenderer renderer(device);renderer.Resize(96,96);renderer.SetAccumulationEnabled(true);renderer.SetPathOptions(false,1,false);
    XMFLOAT3 eye{0,0,-3.2f};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.1f,300));
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=96;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    // Average independent frames in double precision on the CPU. The renderer's FP16
    // progressive history rounds tiny 1/N updates and biases sparse, high-variance input.
    auto accumulate=[&](Scene& s,unsigned frames){context.WaitForGpu();renderer.SetAccumulationEnabled(false);renderer.Prepare(device,context,s);double sum=0;for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,s,vp,eye,false);sum+=Energy(device,context,renderer);}return sum/frames;};
    const unsigned frames=quick?512:1024;
    Scene exact=makeScene(0);double reference=accumulate(exact,frames);
    Scene sampled=makeScene(1000);Need(sampled.GetLights().size()==1004,"Scene did not keep 1004 lights");double stochastic=accumulate(sampled,frames);
    const double error=std::abs(stochastic-reference)/std::max(reference,1e-6);
    std::cout<<"Exact 4 lights="<<reference<<" RIS 1004 lights="<<stochastic<<" relative error="<<error<<'\n';
    Need(reference>.001,"Reference scene is unlit");Need(error<.03,"RIS light sampling is biased against the exact loop");
    // The renderer's own progressive accumulation must reach the same mean (FP32 history).
    {context.WaitForGpu();renderer.SetAccumulationEnabled(true);renderer.Prepare(device,context,sampled);for(unsigned i=0;i<768;++i)context.RenderRt(target.Get(),renderer,sampled,vp,eye,false);
     const double accumulated=Energy(device,context,renderer),drift=std::abs(accumulated-stochastic)/stochastic;
     std::cout<<"Engine accumulation 768 frames="<<accumulated<<" relative to CPU mean="<<drift<<'\n';Need(drift<.01,"Progressive accumulation drifts from the sample mean");renderer.SetAccumulationEnabled(false);}
    // A room of 16 lamps (within RT_FULL_LIGHT_LOOP = 32) is shaded exactly with and without ReSTIR DI, so every
    // frame carries the same energy. Under the old cap of 8 such a scene took 2 RIS picks per pixel and the
    // noise, smeared by RR, warped the lighting of a 15-lamp Sponza even with a still camera.
    {Scene room;SceneObject o;o.mesh=cube;o.material.baseColor={.7f,.7f,.7f,1};o.material.roughness=.6f;room.Add(o);
     for(unsigned i=0;i<16;++i){const float a=float(i)*.39269908f;Light l;l.position={2.2f*std::cos(a),1.2f*std::sin(2*a),-1.8f+.4f*std::sin(a)};l.range=10;l.intensity=1.5f;l.color={1,.8f,.6f};l.castsShadow=false;room.AddLight(l);}
     for(bool reuse:{false,true}){renderer.SetReStirEnabled(device,context,reuse);context.WaitForGpu();renderer.SetAccumulationEnabled(false);renderer.Prepare(device,context,room);
      // Per-pixel change between consecutive frames relative to the mean: only sub-pixel jitter remains when exact.
      std::vector<float> previous,current;double energy=0,change=0;for(unsigned i=0;i<8;++i){context.RenderRt(target.Get(),renderer,room,vp,eye,false);energy=Energy(device,context,renderer,&current);
       if(!previous.empty()){double diff=0,mean=0;for(size_t k=0;k<current.size();++k){diff+=std::abs(double(current[k])-previous[k]);mean+=current[k];}change=std::max(change,diff/std::max(mean,1e-9));}previous.swap(current);}
      std::cout<<"16 lights "<<(reuse?"ReSTIR DI":"direct")<<" energy="<<energy<<" frame-to-frame pixel change="<<change<<'\n';
      Need(energy>.001,"16-light room is unlit");Need(change<.05,"16 lights are not shaded exactly (per-pixel light sampling noise)");}
     renderer.SetReStirEnabled(device,context,false);}
    // 1024 active lights spread around the object; with and without ReSTIR DI.
    Scene full;{SceneObject o;o.mesh=cube;o.material.baseColor={.7f,.7f,.7f,1};full.Add(o);for(unsigned i=0;i<1024;++i){float a=float(i)*2.39996323f,r=1.6f+float(i%7)*.15f;Light l;l.position={r*std::cos(a),-1.5f+3.f*float(i)/1024,-1.6f+r*std::sin(a)*.3f};l.range=6;l.intensity=.08f;l.color={.5f+.5f*std::sin(a),.7f,.5f+.5f*std::cos(a)};l.castsShadow=(i%3)==0;full.AddLight(l);}}
    double plain=accumulate(full,64);renderer.SetReStirEnabled(device,context,true);double reused=accumulate(full,64);renderer.SetReStirEnabled(device,context,false);
    std::cout<<"1024 lights energy direct="<<plain<<" ReSTIR DI="<<reused<<'\n';Need(plain>.001&&reused>.001,"1024-light scene rendered no light");
    // ReGIR covers the analytic lights; emissive triangles stay uniform (an emissive panel exercises the split). Same mean as
    // ReSTIR DI without the grid. Its distance-only cell target over emissive triangles once gave whole-cell fireflies.
    {Scene mixed;{SceneObject o;o.mesh=cube;o.material.baseColor={.7f,.7f,.7f,1};mixed.Add(o);SceneObject panel;panel.mesh=cube;panel.transform.scale={.1f,2,2};panel.transform.position={2.2f,0,-1.2f};panel.material.baseColor={0,0,0,1};panel.material.emissiveColor={3,3,3};mixed.Add(panel);
      for(unsigned i=0;i<1024;++i){float a=float(i)*2.39996323f,r=1.6f+float(i%7)*.15f;Light l;l.position={r*std::cos(a),-1.5f+3.f*float(i)/1024,-1.6f+r*std::sin(a)*.3f};l.range=6;l.intensity=.08f;l.color={.5f+.5f*std::sin(a),.7f,.5f+.5f*std::cos(a)};l.castsShadow=(i%3)==0;mixed.AddLight(l);}}
     renderer.SetReStirEnabled(device,context,true);const double grid0=accumulate(mixed,256);renderer.SetReGirEnabled(context,true);const double grid1=accumulate(mixed,256);renderer.SetReGirEnabled(context,false);renderer.SetReStirEnabled(device,context,false);
     const double gridError=std::abs(grid1-grid0)/std::max(grid0,1e-9);std::cout<<"1024 lights + emissive panel ReSTIR DI="<<grid0<<" with ReGIR="<<grid1<<" relative="<<gridError<<'\n';
     Need(grid0>.001,"Mixed light scene rendered no light");Need(gridError<.03,"ReGIR changes the mean of ReSTIR DI");}
    // Light grid (RtSceneLimits.h): 10000 lights over an 80 x 80 m floor seen from above. Every point only considers its cell's
    // list, which must hold every light that can reach it, so the mean equals sampling all lights (grid off), with and without
    // ReSTIR DI. The field puts a few lights on most points (shaded exactly) and more on some (RIS over the list); a cluster of
    // 300 overflows its cells (more than RT_LIGHT_GRID_CAPACITY: those points fall back to all lights).
    {Scene field;{SceneObject floor;floor.mesh=cube;floor.transform.scale={80,.1f,80};floor.transform.position={0,-.6f,0};floor.material.baseColor={.7f,.7f,.7f,1};floor.material.roughness=.6f;field.Add(floor);
      SceneObject box;box.mesh=cube;box.material.baseColor={.7f,.6f,.5f,1};field.Add(box);}
     unsigned state=7;const auto random=[&]{state=state*1664525u+1013904223u;return float(state>>8)/16777216.f;};
     for(unsigned i=0;i<9700;++i){Light l;l.position={-40+80*random(),-.4f+1.6f*random(),-40+80*random()};l.range=1.2f+1.2f*random();l.intensity=.6f;l.color={1,.8f+.2f*random(),.6f+.3f*random()};l.castsShadow=(i%2)==0;field.AddLight(l);}
     for(unsigned i=0;i<300;++i){Light l;l.position={2.5f+1.2f*(random()-.5f),-.3f+random(),1.5f+1.2f*(random()-.5f)};l.range=2.5f;l.intensity=.05f;l.color={.6f,.8f,1};l.castsShadow=(i%3)==0;field.AddLight(l);}
     Need(field.GetLights().size()==10000,"Field scene did not keep 10000 lights");
     const XMFLOAT3 high{0,5,-4};XMFLOAT4X4 fieldVp;XMStoreFloat4x4(&fieldVp,XMMatrixLookAtLH(XMLoadFloat3(&high),XMVectorSet(.5f,-.5f,.5f,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1.2f,1,.1f,300));
     // Mean and per-pixel frame-to-frame change (noise) of independent frames.
     const auto measure=[&](unsigned frames,double& noise){context.WaitForGpu();renderer.SetAccumulationEnabled(false);renderer.Prepare(device,context,field);double sum=0,change=0,level=0;std::vector<float> previous,current;
      for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,field,fieldVp,high,false);sum+=Energy(device,context,renderer,&current);
       if(!previous.empty()){for(size_t k=0;k<current.size();++k){change+=std::abs(double(current[k])-previous[k]);level+=current[k];}}previous.swap(current);}
      noise=change/std::max(level,1e-9);return sum/frames;};
     double noiseAll=0,noiseGrid=0,noiseReuse=0;const UINT64 builds=renderer.LightGridBuildCount();
     renderer.SetLightGridEnabled(false);const double all=measure(quick?384:768,noiseAll);renderer.SetLightGridEnabled(true);
     const double grid=measure(256,noiseGrid);Need(renderer.LightGridBuildCount()>builds,"Light grid was not built for 10000 lights");
     renderer.SetReStirEnabled(device,context,true);const double reuse=measure(256,noiseReuse);renderer.SetReStirEnabled(device,context,false);
     const double gridError=std::abs(grid-all)/std::max(all,1e-9),reuseError=std::abs(reuse-all)/std::max(all,1e-9);
     std::cout<<"10000 lights all="<<all<<" grid="<<grid<<" (relative "<<gridError<<") grid+ReSTIR DI="<<reuse<<" (relative "<<reuseError<<"); frame-to-frame noise all="<<noiseAll<<" grid="<<noiseGrid<<" grid+DI="<<noiseReuse<<'\n';
     Need(all>.001,"10000-light field is unlit");Need(gridError<.03,"Light grid changes the mean of the light loop");Need(reuseError<.03,"Light grid changes the mean of ReSTIR DI");
     // Measured 2026-11-12: all 1.84, grid 1.13 (2 picks from the list), grid + ReSTIR DI 0.29.
     Need(noiseGrid<.75*noiseAll&&noiseReuse<.25*noiseAll,"Light grid did not reduce light sampling noise");
     // ReSTIR PT next-event estimation picks analytic lights from the grid list at each path vertex (PtChooseLightAt): same mean
     // as picking among all 10000, less noise in the indirect light. GPU-based validation of the ReSTIR PT PSOs takes over an hour
     // (CTest timed out at 3600 s), so this case runs in the --quick CTest entry or with E999_FULL_GBV=1.
     if(quick||std::getenv("E999_FULL_GBV")){double noisePtAll=0,noisePtGrid=0;renderer.SetReStirPtEnabled(context,true);
      renderer.SetLightGridEnabled(false);const double ptAll=measure(quick?384:768,noisePtAll);renderer.SetLightGridEnabled(true);const double ptGrid=measure(384,noisePtGrid);renderer.SetReStirPtEnabled(context,false);
      const double ptError=std::abs(ptGrid-ptAll)/std::max(ptAll,1e-9);std::cout<<"10000 lights ReSTIR PT all="<<ptAll<<" grid="<<ptGrid<<" (relative "<<ptError<<"); noise all="<<noisePtAll<<" grid="<<noisePtGrid<<'\n';
      Need(ptAll>.001,"10000-light field is unlit with ReSTIR PT");Need(ptError<.03,"Light grid changes the mean of ReSTIR PT");Need(noisePtGrid<noisePtAll,"Light grid did not reduce ReSTIR PT noise");}}
    while(full.GetLights().size()<Scene::MaxLights)full.AddLight(Light{});Need(full.GetLights().size()==16384,"Scene did not take 16384 lights");
    bool rejected=false;try{full.AddLight(Light{});}catch(const std::length_error&){rejected=true;}Need(rejected,"Light 16385 was accepted");
    auto raster=SelectImportantLights(full.GetLights(),eye,Scene::MaxRasterLights);Need(raster.size()==Scene::MaxRasterLights,"Raster light selection size");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"RT 16384-light buffers, unbiased RIS light loop, ReSTIR DI, light grid, light limit and raster top-8 "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
