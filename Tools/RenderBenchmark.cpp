#include "Engine/renderer/D3D12/D3D12Device.h"
#include "Engine/core/BackgroundMode.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12SwapChain.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12RaytracingScene.h"
#include "Engine/core/Window.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/scene/GalleryScene.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/renderer/scene/Visibility.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/SphereMesh.h"
#include <d3d12sdklayers.h>
#include <psapi.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <cstring>
#include <string>
#include <cmath>

using Clock = std::chrono::steady_clock;
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr) { if (FAILED(hr)) throw std::runtime_error("Benchmark D3D12 operation failed."); }

static std::vector<unsigned char> Pixels(const D3D12Device& device, D3D12CommandContext& context, ID3D12Resource* target)
{
    context.WaitForGpu();
    auto desc = target->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device.GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width = bytes;
    buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1; buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    Check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(readback.GetAddressOf())));
    Check(device.GetDevice()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(allocator.GetAddressOf())));
    Check(device.GetDevice()->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(list.GetAddressOf())));
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; barrier.Transition.pResource = target;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON; barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = target; from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource = readback.Get(); to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint = footprint;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter); list->ResourceBarrier(1, &barrier);
    Check(list->Close()); ID3D12CommandList* lists[] = {list.Get()}; device.GetCommandQueue()->ExecuteCommandLists(1, lists);
    context.WaitForGpu();
    void* data = nullptr; D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)};
    Check(readback->Map(0, &range, &data));
    const size_t row = static_cast<size_t>(desc.Width) * 4;
    std::vector<unsigned char> pixels(row * desc.Height);
    for (UINT y = 0; y < desc.Height; ++y)
        std::memcpy(pixels.data() + y * row, static_cast<unsigned char*>(data) + footprint.Offset + y * footprint.Footprint.RowPitch, row);
    D3D12_RANGE written{0,0}; readback->Unmap(0, &written);
    return pixels;
}

static void SaveBmp(const std::filesystem::path& path, UINT width, UINT height, std::vector<unsigned char> pixels)
{
    for (size_t i = 0; i < pixels.size(); i += 4) std::swap(pixels[i], pixels[i+2]);
    BITMAPFILEHEADER file{}; file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(BITMAPINFOHEADER); file.bfSize = file.bfOffBits + static_cast<DWORD>(pixels.size());
    BITMAPINFOHEADER info{}; info.biSize = sizeof(info); info.biWidth = static_cast<LONG>(width);
    info.biHeight = -static_cast<LONG>(height); info.biPlanes = 1; info.biBitCount = 32; info.biCompression = BI_RGB;
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(&file), sizeof(file));
    stream.write(reinterpret_cast<const char*>(&info), sizeof(info));
    stream.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(pixels.size()));
    if (!stream) throw std::runtime_error("Capture write failed.");
}

static void FeatureProbe(const D3D12Device& device,D3D12CommandContext& context,D3D12Pipeline& pipeline,const std::filesystem::path& output,bool separation=false)
{
    constexpr UINT width=512,height=288;
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),
        std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    auto sphere=SphereMesh::Create(device,context,32,64);
    auto lowSphere=SphereMesh::Create(device,context,8,16);
    Scene scene;
    SceneObject wall; wall.mesh=cube; wall.transform.position={0,1,4}; wall.transform.scale={12,8,.2f};
    wall.material.baseColor={.4f,.6f,.8f,1}; wall.material.emissiveColor={1.5f,.3f,.15f}; wall.boxOccluder=true; scene.Add(wall);
    SceneObject floor=wall; floor.transform.position={0,-1,1}; floor.transform.scale={12,.1f,12}; floor.material.emissiveColor={0,0,0}; scene.Add(floor);
    SceneObject metal; metal.mesh=sphere; metal.transform.position={0,0,1}; metal.transform.scale={2,2,2};
    metal.material.metallic=1; metal.material.roughness=.1f; metal.reflectionProbe=0;
    metal.lods={{lowSphere,10000}}; scene.Add(metal);
    for (unsigned i=0;i<2;++i)
    {
        SceneObject glass=metal; glass.lods.clear(); glass.reflectionProbe=-1; glass.castsShadow=false;
        glass.material.glass=true; glass.material.doubleSided=true; glass.material.metallic=0; glass.material.thickness=.7f;
        glass.material.baseColor=i ? DirectX::XMFLOAT4{.6f,.85f,.99f,1}:DirectX::XMFLOAT4{.99f,.75f,.4f,1};
        glass.transform.position={-.55f+i*1.0f,0,-.7f+i*.4f}; glass.transform.scale={1.8f,1.8f,1.8f}; scene.Add(glass);
    }
    Decal decal; decal.transform.position={1.5f,-.94f,0}; decal.transform.scale={3,.2f,3};
    decal.color={.9f,.02f,.01f,1}; decal.pattern=1; scene.AddDecal(decal);
    pipeline.SetTaaEnabled(false); pipeline.SetFogEnabled(false); pipeline.SetSsaoEnabled(false); pipeline.SetSsrEnabled(false);
    pipeline.SetBloomEnabled(false); pipeline.SetWindEnabled(false); pipeline.SetSceneLighting(1,0); pipeline.SetExposureEV(0);
    pipeline.SetFilmicToneMapping(false); pipeline.SetLodEnabled(false); pipeline.Resize(width,height);
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=width; desc.Height=height;
    desc.DepthOrArraySize=desc.MipLevels=1; desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ComPtr<ID3D12Resource> target;
    Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> rtvs; Check(device.GetDevice()->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvs)));
    auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();
    D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
    device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
    Camera camera; camera.LookAt({3,2,-6},{0,0,1});
    const auto vp=camera.GetViewProjection(float(width)/height); const float clear[4]={0,0,0,1};
    const auto render=[&](const Scene& input,const char* name)
    {
        context.RenderScene(target.Get(),rtv,clear,pipeline,input,vp,camera.GetPosition());
        auto pixels=Pixels(device,context,target.Get()); SaveBmp(output/(std::string(name)+".bmp"),width,height,pixels); return pixels;
    };
    const auto differences=[](const auto& a,const auto& b)
    {
        size_t changed=0; unsigned maximum=0; double sum=0;
        for(size_t i=0;i<a.size();++i) if(i%4!=3) { unsigned difference=unsigned(std::abs(int(a[i])-int(b[i]))); if(difference)++changed; maximum=std::max(maximum,difference); sum+=difference; }
        return std::array<double,3>{double(changed),double(maximum),sum/(a.size()/4*3)};
    };
    const auto baseline=render(scene,"features-oit");
    if(separation)
    {
        if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1) throw std::runtime_error("RT separation validation requires DXR1.1.");
        D3D12RtRenderer rt(device); rt.Prepare(device,context,scene); rt.Resize(width,height);
        for(UINT i=0;i<32;++i) context.RenderRt(target.Get(),rt,scene,vp,camera.GetPosition(),true);
        context.WaitForGpu();
        const auto rayPixels=Pixels(device,context,target.Get()); SaveBmp(output/"standalone-rt.bmp",width,height,rayPixels);
        if(differences(baseline,rayPixels)[0]<1000 || rt.GetDispatchCount()!=32 || rt.GetInstanceCount()!=scene.GetObjects().size())
            throw std::runtime_error("Separate primary-ray renderer did not replace raster rendering / include glass.");
        if(differences(baseline,render(scene,"raster-restored-after-rt"))[1]!=0)
            throw std::runtime_error("Returning from standalone RT changed frozen raster output.");
        std::cout<<"Standalone RT dispatches=32; all instances including glass traced; restored raster pixel difference=0.\n";
        return;
    }
    Scene reversed;
    for(auto i=scene.GetObjects().rbegin();i!=scene.GetObjects().rend();++i) reversed.Add(*i);
    for(const auto& d:scene.GetDecals()) reversed.AddDecal(d);
    const auto reverse=render(reversed,"features-oit-reversed");
    const auto order=differences(baseline,reverse);
    std::cout<<"OIT reordered max="<<order[1]<<" mean="<<order[2]<<"\n";
    if(order[1]>2 || order[2]>.05) throw std::runtime_error("Transparency depends on object insertion order.");
    pipeline.SetDecalsEnabled(false); const auto noDecals=render(scene,"features-no-decals");
    if(differences(baseline,noDecals)[0]<64) throw std::runtime_error("Projected decal did not affect visible surfaces.");
    pipeline.SetDecalsEnabled(true); pipeline.SetOrderIndependentTransparency(false); render(scene,"features-sorted-glass");
    pipeline.SetOrderIndependentTransparency(true); pipeline.SetFilmicToneMapping(true);
    if(differences(baseline,render(scene,"features-filmic"))[0]<64) throw std::runtime_error("Filmic tone mapping had no effect.");
    pipeline.SetColorGrade(.5f,.2f,.75f,1.1f); render(scene,"features-color-grade");
    pipeline.SetExposureCompensation(-1); render(scene,"features-exposure-compensation");
    pipeline.SetColorGrade(0,0,1,1); pipeline.SetExposureCompensation(0); pipeline.SetFilmicToneMapping(false);
    pipeline.SetSsaoEnabled(true); pipeline.SetSsaoSamples(32); pipeline.SetGtaoEnabled(true); pipeline.SetSsaoDebug(true);
    const auto gtao=render(scene,"features-gtao");
    unsigned minimum=255; for(size_t i=0;i<gtao.size();i+=4) minimum=std::min(minimum,unsigned(gtao[i]));
    if(minimum>=250) throw std::runtime_error("GTAO failed to find contact occlusion.");
    pipeline.SetGtaoEnabled(false); render(scene,"features-ssao");
    pipeline.SetSsaoDebug(false); pipeline.SetSsaoEnabled(false); pipeline.SetGtaoEnabled(true);
    pipeline.SetSsaoEnabled(true); pipeline.SetDepthPrepassReuse(false);
    const auto originalDepth=render(scene,"features-depth-original");
    pipeline.SetDepthPrepassReuse(true);
    if(differences(originalDepth,render(scene,"features-depth-reused"))[1]>1)
        throw std::runtime_error("Depth prepass reuse changed opaque/transparency output.");
    Scene coplanar=scene;
    auto duplicate=scene.ObjectAt(0); duplicate.material.emissiveColor={0,8,0};
    coplanar.Add(duplicate);
    pipeline.SetDepthPrepassReuse(false);
    const auto originalCoplanar=render(coplanar,"features-depth-coplanar-original");
    pipeline.SetDepthPrepassReuse(true);
    if(differences(originalCoplanar,render(coplanar,"features-depth-coplanar-reused"))[1]>1)
        throw std::runtime_error("Depth prepass reuse changed coplanar surface ownership.");
    pipeline.SetSsaoEnabled(false);
    pipeline.SetLodEnabled(true); render(scene,"features-lod");
    if(!pipeline.GetLodCount()) throw std::runtime_error("LOD was not selected.");
    pipeline.SetLodEnabled(false);
    pipeline.SetFogEnabled(true); pipeline.SetLocalVolumetricEnabled(true);
    for(bool half:{false,true})
    {
        pipeline.SetHalfFog(half); pipeline.SetFogBlending(false);
        const auto referenceFog=render(scene,half ? "features-fog-half-reference" : "features-fog-full-reference");
        pipeline.SetFogBlending(true);
        if(differences(referenceFog,render(scene,half ? "features-fog-half-blended" : "features-fog-full-blended"))[1]>1)
            throw std::runtime_error("Fog blend changed the copied-scene reference output.");
    }
    pipeline.SetFogEnabled(false); pipeline.SetLocalVolumetricEnabled(false);
    SceneObject occluder; occluder.mesh=cube; occluder.boxOccluder=true; occluder.transform.position={0,0,3}; occluder.transform.scale={8,8,1};
    SceneObject hidden=occluder; hidden.boxOccluder=false; hidden.transform.position={1,0,6}; hidden.transform.scale={.1f,.1f,.1f};
    const auto projection=DirectX::XMMatrixPerspectiveFovLH(DirectX::XM_PIDIV4,1,.1f,300);
    VisibilityTiles tiles; tiles.Add(occluder,projection);
    if(!tiles.Hidden(hidden,projection,.01f)) throw std::runtime_error("Conservative box occlusion failed to hide covered object.");
    hidden.transform.position.x=30;
    if(tiles.Hidden(hidden,projection,.01f)) throw std::runtime_error("Occlusion removed an uncovered object.");
    occluder.transform.position.z=0; VisibilityTiles nearTiles; nearTiles.Add(occluder,projection); hidden.transform.position.x=1;
    if(nearTiles.Hidden(hidden,projection,.01f)) throw std::runtime_error("Near-plane occluder must fail open.");
    Scene occlusionScene; occluder.transform.position={0,0,3}; occlusionScene.Add(occluder); occlusionScene.Add(hidden);
    Camera occlusionCamera; occlusionCamera.LookAt({0,0,0},{0,0,3}); const auto occlusionVp=occlusionCamera.GetViewProjection(float(width)/height);
    pipeline.SetOcclusionCulling(true); context.RenderScene(target.Get(),rtv,clear,pipeline,occlusionScene,occlusionVp,occlusionCamera.GetPosition());
    const auto culled=Pixels(device,context,target.Get());
    if(!pipeline.GetOcclusionCulledCount()) throw std::runtime_error("Camera pass did not use occlusion tiles.");
    pipeline.SetOcclusionCulling(false); context.RenderScene(target.Get(),rtv,clear,pipeline,occlusionScene,occlusionVp,occlusionCamera.GetPosition());
    if(culled!=Pixels(device,context,target.Get())) throw std::runtime_error("Occlusion changed the visible image.");
    pipeline.SetOcclusionCulling(true);
    pipeline.CaptureReflectionProbe(device,scene,{0,0,1},{-6,-2,-4},{6,6,5},0);
    pipeline.ConfigureDynamicProbe({0,0,1},{-6,-2,-4},{6,6,5},0); pipeline.SetDynamicProbeEnabled(true);
    // Keep frames using the static map in flight while publishing its replacement.
    for(unsigned i=0;i<128 && pipeline.GetDynamicProbeUpdates()<1;++i)
    {
        context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition(),true);
        pipeline.UpdateDynamicProbe(device,scene,true);
    }
    context.WaitForGpu();
    if(pipeline.GetDynamicProbeUpdates()!=1) throw std::runtime_error("Dynamic reflection did not publish a six-face capture.");
    const auto firstProbe=render(scene,"features-dynamic-first");
    scene.ObjectAt(0).material.emissiveColor={.05f,.1f,6};
    for(unsigned i=0;i<128 && pipeline.GetDynamicProbeUpdates()<2;++i)
    {
        pipeline.UpdateDynamicProbe(device,scene,true);
        context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition(),true);
    }
    context.WaitForGpu();
    if(pipeline.GetDynamicProbeUpdates()!=2) throw std::runtime_error("Asynchronous dynamic reflection did not refresh.");
    // Restore direct scene appearance; the changed pixels must now come from the probe.
    scene.ObjectAt(0).material.emissiveColor={1.5f,.3f,.15f};
    if(differences(firstProbe,render(scene,"features-dynamic-updated"))[0]<64)
        throw std::runtime_error("Updated reflection was not visible on the metal object.");
    context.WaitForGpu();
    std::cout<<"GTAO, transparency, decals, LOD/occlusion, tone mapping and dynamic reflection regressions passed.\n";
}

static void TemporalProbe(const D3D12Device& device, D3D12CommandContext& context,
    D3D12Pipeline& pipeline, const std::filesystem::path& output)
{
    constexpr UINT width = 512, height = 288;
    Scene scene;
    auto mesh = std::make_shared<Mesh>(device, context,
        std::vector<MeshVertex>(CubeMesh::Vertices.begin(), CubeMesh::Vertices.end()),
        std::vector<std::uint16_t>(CubeMesh::Indices.begin(), CubeMesh::Indices.end()));
    SceneObject background; background.mesh = mesh;
    background.material.baseColor = {0,0,0,1}; background.material.roughness = 1;
    background.transform.position = {0,0,1}; background.transform.scale = {20,20,.01f}; scene.Add(background);
    SceneObject rod; rod.mesh = mesh; rod.material.emissiveColor = {12,12,12};
    rod.transform.position = {.123f,.057f,0}; rod.transform.scale = {.045f,2.0f,.045f};
    rod.transform.rotation.z = .22f; scene.Add(rod);
    pipeline.SetSceneLighting(0,0); pipeline.SetExposureEV(0); pipeline.SetFogEnabled(false);
    pipeline.SetSsaoEnabled(false); pipeline.SetSsrEnabled(false); pipeline.SetBloomEnabled(false);
    pipeline.SetWindEnabled(false);
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width; desc.Height = height; desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ComPtr<ID3D12Resource> target;
    Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(target.GetAddressOf())));
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> rtvs; Check(device.GetDevice()->CreateDescriptorHeap(&hd,IID_PPV_ARGS(rtvs.GetAddressOf())));
    auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();
    D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
    device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
    Camera camera; camera.LookAt({0,0,-4},{0,0,0});
    const auto vp=camera.GetViewProjection(static_cast<float>(width)/height);
    const float clear[4]={0,0,0,1};
    std::ofstream csv(output/"temporal.csv");
    csv << "taa,centroid_span_x_px,centroid_span_y_px,mean_frame_difference_8bit\n";
    for (bool taa : {true,false})
    {
        pipeline.SetTaaEnabled(taa); pipeline.ResetTaaHistory();
        if (taa)
        {
            // Initialize the lighting before measuring an identical republication.
            pipeline.ConfigureDynamicProbe({0,0,0},{-10,-10,-10},{10,10,10},0);
            pipeline.SetDynamicProbeEnabled(true);
            for (unsigned face=0;face<6;++face)
            {
                context.WaitForGpu(); pipeline.UpdateDynamicProbe(device,scene);
            }
        }
        double minX=width,maxX=0,minY=height,maxY=0,difference=0;
        std::vector<unsigned char> previous;
        for (UINT frame=0;frame<80;++frame)
        {
            context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition(),true);
            if (frame<64) continue;
            auto pixels=Pixels(device,context,target.Get());
            double mass=0,xSum=0,ySum=0;
            for (UINT y=0;y<height;++y) for (UINT x=0;x<width;++x)
            {
                const size_t index=(static_cast<size_t>(y)*width+x)*4;
                const double weight=std::max(0.0,static_cast<double>(pixels[index])-80);
                mass+=weight; xSum+=weight*(x+.5); ySum+=weight*(y+.5);
                if (!previous.empty()) difference+=std::abs(int(pixels[index])-int(previous[index]));
            }
            if (mass<=0) throw std::runtime_error("Temporal probe geometry missing.");
            minX=std::min(minX,xSum/mass); maxX=std::max(maxX,xSum/mass);
            minY=std::min(minY,ySum/mass); maxY=std::max(maxY,ySum/mass);
            if (frame==64 || frame==71) SaveBmp(output/(std::string(taa ? "taa-on-" : "taa-off-")+std::to_string(frame)+".bmp"),width,height,pixels);
            previous=std::move(pixels);
        }
        csv << taa << ',' << maxX-minX << ',' << maxY-minY << ',' << difference/(15*width*height) << '\n';
        std::cout << "TAA=" << taa << " centroid span=" << maxX-minX << ',' << maxY-minY << " pixels\n";
        if (taa && (maxX-minX > .15 || maxY-minY > .15 || difference/(15*width*height) > .08))
            throw std::runtime_error("Stationary geometry TAA jitter regression.");
        if (taa)
        {
            // Publishing lighting must not discard AA on unrelated silhouettes.
            for (unsigned face=0;face<6;++face)
            {
                context.WaitForGpu(); pipeline.UpdateDynamicProbe(device,scene);
            }
            double publicationDifference=0;
            for (unsigned frame=0;frame<8;++frame)
            {
                context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition(),true);
                auto pixels=Pixels(device,context,target.Get());
                for (size_t i=0;i<pixels.size();i+=4)
                    publicationDifference+=std::abs(int(pixels[i])-int(previous[i]));
                previous=std::move(pixels);
            }
            publicationDifference/=8*width*height;
            std::cout << "Probe publication silhouette difference=" << publicationDifference << '\n';
            if (publicationDifference>.08)
                throw std::runtime_error("Reflection publication reset silhouette accumulation.");
            pipeline.SetDynamicProbeEnabled(false);
        }
    }
    const auto centroid = [&](const std::vector<unsigned char>& pixels)
    {
        double mass=0,xSum=0,ySum=0;
        for (UINT y=0;y<height;++y) for (UINT x=0;x<width;++x)
        {
            const double weight=std::max(0.0,static_cast<double>(pixels[(static_cast<size_t>(y)*width+x)*4])-80);
            mass+=weight; xSum+=weight*(x+.5); ySum+=weight*(y+.5);
        }
        if (mass<=0) throw std::runtime_error("Moving geometry missing.");
        return std::array<double,2>{xSum/mass,ySum/mass};
    };
    D3D12Pipeline referencePipeline(device,width,height);
    referencePipeline.SetSceneLighting(0,0); referencePipeline.SetExposureEV(0);
    referencePipeline.SetFogEnabled(false); referencePipeline.SetSsaoEnabled(false);
    referencePipeline.SetSsrEnabled(false); referencePipeline.SetBloomEnabled(false);
    referencePipeline.SetWindEnabled(false); referencePipeline.SetTaaEnabled(false);
    for (float movementStep : {.01f,.03f})
    for (bool cameraMotion : {false,true})
    {
        double contourError=0, contourWorst=0;
        unsigned contourRows=0;
        scene.ObjectAt(1).transform.position.x=.123f;
        camera.LookAt({0,0,-4},{0,0,0});
        pipeline.SetTaaEnabled(true); pipeline.ResetTaaHistory();
        for (UINT frame=0;frame<64;++frame)
        {
            if (cameraMotion)
            {
                const float x=frame*movementStep;
                camera.LookAt({x,0,-4},{x,0,0});
            }
            else scene.ObjectAt(1).transform.position.x=.123f+frame*movementStep;
            context.RenderScene(target.Get(),rtv,clear,pipeline,scene,
                camera.GetViewProjection(static_cast<float>(width)/height),camera.GetPosition(),true);
            if (frame>=16 && frame%4==0)
            {
                const auto moving=Pixels(device,context,target.Get());
                context.RenderScene(target.Get(),rtv,clear,referencePipeline,scene,
                    camera.GetViewProjection(static_cast<float>(width)/height),camera.GetPosition());
                const auto reference=Pixels(device,context,target.Get());
                for (UINT y=height/4;y<height*3/4;++y)
                {
                    double mass[2]{}, position[2]{};
                    for (UINT x=0;x<width;++x)
                    for (unsigned sample=0;sample<2;++sample)
                    {
                        const auto& pixels=sample==0 ? moving : reference;
                        const double w=std::max(0,int(pixels[(static_cast<size_t>(y)*width+x)*4])-80);
                        mass[sample]+=w; position[sample]+=w*(x+.5);
                    }
                    if (mass[0]>0 && mass[1]>0)
                    {
                        const double error=std::abs(position[0]/mass[0]-position[1]/mass[1]);
                        contourError+=error; contourWorst=std::max(contourWorst,error); ++contourRows;
                    }
                }
            }
        }
        auto accumulated=Pixels(device,context,target.Get());
        const auto tracked=centroid(accumulated);
        pipeline.SetTaaEnabled(false);
        context.RenderScene(target.Get(),rtv,clear,pipeline,scene,
            camera.GetViewProjection(static_cast<float>(width)/height),camera.GetPosition());
        auto reference=Pixels(device,context,target.Get());
        const auto truth=centroid(reference);
        const double lag=std::hypot(tracked[0]-truth[0],tracked[1]-truth[1]);
        std::cout << (cameraMotion ? "Camera" : "Object") << " movement tracking error=" << lag << " pixels\n";
        std::cout << "Moving contour mean=" << contourError/std::max(1u,contourRows)
            << " worst=" << contourWorst << " step=" << movementStep << " pixels\n";
        if (contourRows==0 || contourError/contourRows > .1 || contourWorst > 1.0)
            throw std::runtime_error("Moving TAA silhouette deformation regression.");
        if (lag > 1.5) throw std::runtime_error("TAA movement tracking regression.");
        SaveBmp(output/(cameraMotion ? "camera-moving.bmp" : "object-moving.bmp"),width,height,accumulated);
        SaveBmp(output/(cameraMotion ? "camera-reference.bmp" : "object-reference.bmp"),width,height,reference);
    }
    // Curved silhouette plus a moving foreground occluder: centroid alone
    // cannot detect a locally stretched or retained edge on either side.
    Scene curved;
    curved.Add(background);
    SceneObject ball=rod;
    ball.mesh=SphereMesh::Create(device,context);
    ball.transform.rotation={0,0,0}; ball.transform.scale={1.6f,1.9f,1.6f};
    curved.Add(ball);
    SceneObject occluder=background;
    occluder.transform.position={-.8f,0,-.8f}; occluder.transform.scale={.25f,3,.05f};
    curved.Add(occluder);
    camera.LookAt({0,0,-4},{0,0,0});
    pipeline.SetTaaEnabled(true); pipeline.ResetTaaHistory();
    double curvedError=0, curvedWorst=0; unsigned curvedEdges=0;
    for (UINT frame=0;frame<96;++frame)
    {
        curved.ObjectAt(1).transform.position.x=.6f*std::sin(frame*.07f);
        curved.ObjectAt(2).transform.position.x=-.8f+frame*.017f;
        context.RenderScene(target.Get(),rtv,clear,pipeline,curved,vp,camera.GetPosition());
        if (frame<16 || frame%4!=0) continue;
        const auto accumulated=Pixels(device,context,target.Get());
        context.RenderScene(target.Get(),rtv,clear,referencePipeline,curved,vp,camera.GetPosition());
        const auto reference=Pixels(device,context,target.Get());
        const auto edge=[&](const std::vector<unsigned char>& pixels,int x,int y)
        {
            if (x<1 || y<1 || x>=int(width)-1 || y>=int(height)-1) return false;
            const auto solid=[&](int px,int py) { return pixels[(static_cast<size_t>(py)*width+px)*4]>=128; };
            return solid(x,y) && (!solid(x-1,y) || !solid(x+1,y) || !solid(x,y-1) || !solid(x,y+1));
        };
        // Symmetric 2D contour distance also handles disconnected visible
        // slivers; comparing the first pixel of a row can jump across a hole.
        for (unsigned side=0;side<2;++side)
        {
            const auto& source=side==0 ? accumulated : reference;
            const auto& destination=side==0 ? reference : accumulated;
            for (int y=int(height/4);y<int(height*3/4);++y)
            for (int x=1;x<int(width)-1;++x)
            {
                if (!edge(source,x,y)) continue;
                double error=4;
                for (int dy=-3;dy<=3;++dy) for (int dx=-3;dx<=3;++dx)
                    if (edge(destination,x+dx,y+dy))
                        error=std::min(error,std::hypot(double(dx),double(dy)));
                curvedError+=error; ++curvedEdges; curvedWorst=std::max(curvedWorst,error);
            }
        }
        if (frame==32 || frame==64 || frame==92)
            SaveBmp(output/("curved-moving-"+std::to_string(frame)+".bmp"),width,height,accumulated);
    }
    std::cout << "Curved/occluded edge mean=" << curvedError/std::max(1u,curvedEdges)
        << " worst=" << curvedWorst << " pixels\n";
    if (curvedEdges==0 || curvedError/curvedEdges>.6 || curvedWorst>2.0)
        throw std::runtime_error("Curved moving TAA edge retained stale geometry.");
    // Explicit history reset must not retain the old object's location.
    scene.ObjectAt(1).transform.position.x=-1;
    camera.LookAt({0,0,-4},{0,0,0});
    pipeline.SetTaaEnabled(true); pipeline.ResetTaaHistory();
    context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition());
    const auto resetCenter=centroid(Pixels(device,context,target.Get()));
    pipeline.SetTaaEnabled(false);
    context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition());
    const auto resetReference=centroid(Pixels(device,context,target.Get()));
    if (std::hypot(resetCenter[0]-resetReference[0],resetCenter[1]-resetReference[1]) > 1.5)
        throw std::runtime_error("TAA reset retained stale geometry.");
    // A near clear zone must preserve actual foreground radiance, while a
    // medium starting at the camera must still affect the same foreground.
    const auto clearForeground=Pixels(device,context,target.Get());
    pipeline.SetFogDensity(.035f); pipeline.SetFogDistance(6,6);
    pipeline.SetFogEnabled(true);
    context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition());
    const auto nearFog=Pixels(device,context,target.Get());
    pipeline.SetFogDistance(0,2);
    context.RenderScene(target.Get(),rtv,clear,pipeline,scene,vp,camera.GetPosition());
    const auto cameraFog=Pixels(device,context,target.Get());
    unsigned changed=0;
    for (UINT y=height/4;y<height*3/4;++y)
    for (UINT x=width/4;x<width*3/4;++x)
    for (UINT c=0;c<3;++c)
    {
        const size_t index=(static_cast<size_t>(y)*width+x)*4+c;
        if (clearForeground[index]!=nearFog[index])
            throw std::runtime_error("Fog clear zone altered near geometry.");
        changed+=cameraFog[index]!=nearFog[index];
    }
    if (changed<1000) throw std::runtime_error("Fog medium did not affect geometry beyond its start.");
    std::cout << "Fog clear zone preserved foreground; medium changed " << changed << " channels.\n";
    context.WaitForGpu();
    Scene aoScene=curved;
    for(size_t i=0;i<aoScene.GetObjects().size();++i)
    {
        auto& material=aoScene.ObjectAt(i).material;
        material.baseColor={.5f,.5f,.5f,1}; material.emissiveColor={0,0,0};
        material.metallic=0; material.roughness=1;
    }
    pipeline.SetSceneLighting(1,0); pipeline.SetSsaoEnabled(true);
    pipeline.SetGtaoEnabled(true); pipeline.SetSsaoSamples(64); pipeline.SetTaaEnabled(true);
    camera.LookAt({0,0,-4},{0,0,0}); const auto aoVp=camera.GetViewProjection(float(width)/height);
    std::vector<unsigned char> previousAo;
    double aoDifference=0;
    for(unsigned frame=0;frame<80;++frame)
    {
        context.RenderScene(target.Get(),rtv,clear,pipeline,aoScene,aoVp,camera.GetPosition(),true);
        if(frame<64) continue;
        auto pixels=Pixels(device,context,target.Get());
        if(!previousAo.empty()) for(size_t i=0;i<pixels.size();++i)
            if(i%4!=3) aoDifference+=std::abs(int(pixels[i])-int(previousAo[i]));
        if(frame==64 || frame==71) SaveBmp(output/("gtao-temporal-"+std::to_string(frame)+".bmp"),width,height,pixels);
        previousAo=std::move(pixels);
    }
    aoDifference/=15*width*height*3;
    std::cout << "Temporal GTAO mean frame difference=" << aoDifference << '\n';
    if(aoDifference>.15) throw std::runtime_error("Temporal GTAO introduced visible stationary flicker.");
    Scene glassScene;
    glassScene.Add(background);
    SceneObject stripe=rod;
    stripe.transform.position={0,0,.5f}; stripe.transform.scale={2.5f,.04f,.04f};
    stripe.transform.rotation.z=.2f; glassScene.Add(stripe);
    SceneObject transparent=ball;
    transparent.transform.position={.13f,0,-.3f}; transparent.transform.scale={1.8f,1.8f,1.8f};
    transparent.material.emissiveColor={0,0,0}; transparent.material.glass=true;
    transparent.material.doubleSided=true; transparent.material.transmission=.92f;
    transparent.material.baseColor={.95f,.98f,1,1}; transparent.material.thickness=.7f;
    transparent.castsShadow=false; glassScene.Add(transparent);
    transparent.transform.position={-.6f,.1f,-.5f}; glassScene.Add(transparent);
    pipeline.SetSsaoEnabled(false); pipeline.SetFogEnabled(false);
    pipeline.SetOrderIndependentTransparency(true); pipeline.ResetTaaHistory();
    camera.LookAt({0,0,-4},{0,0,0});
    std::vector<unsigned char> previousGlass;
    double glassDifference=0;
    for(unsigned frame=0;frame<96;++frame)
    {
        context.RenderScene(target.Get(),rtv,clear,pipeline,glassScene,aoVp,camera.GetPosition(),true);
        if(frame<80) continue;
        auto pixels=Pixels(device,context,target.Get());
        if(!previousGlass.empty()) for(UINT y=height/4;y<height*3/4;++y)
            for(UINT x=width/4;x<width*3/4;++x) for(UINT c=0;c<3;++c)
            {
                size_t i=(static_cast<size_t>(y)*width+x)*4+c;
                glassDifference+=std::abs(int(pixels[i])-int(previousGlass[i]));
            }
        if(frame==80 || frame==87) SaveBmp(output/("glass-temporal-"+std::to_string(frame)+".bmp"),width,height,pixels);
        previousGlass=std::move(pixels);
    }
    glassDifference/=15*(width/2)*(height/2)*3;
    std::cout << "Overlapping refractive glass mean frame difference=" << glassDifference << '\n';
    if(glassDifference>.5) throw std::runtime_error("Overlapping refractive glass stationary jitter regression.");
    // A changing background behind stationary glass must still converge:
    // surface velocity alone does not describe the transmitted image.
    glassScene.ObjectAt(1).material.emissiveColor={0,0,0};
    for(unsigned frame=0;frame<24;++frame)
        context.RenderScene(target.Get(),rtv,clear,pipeline,glassScene,aoVp,camera.GetPosition(),true);
    const auto settledGlass=Pixels(device,context,target.Get());
    pipeline.SetTaaEnabled(false);
    context.RenderScene(target.Get(),rtv,clear,pipeline,glassScene,aoVp,camera.GetPosition());
    const auto glassReference=Pixels(device,context,target.Get());
    double glassResidual=0;
    for(size_t i=0;i<settledGlass.size();++i) if(i%4!=3)
        glassResidual+=std::abs(int(settledGlass[i])-int(glassReference[i]));
    glassResidual/=width*height*3;
    std::cout << "Glass changed-background residual=" << glassResidual << '\n';
    if(glassResidual>1) throw std::runtime_error("Glass retained stale transmitted background.");
    if (!csv) throw std::runtime_error("Temporal metrics write failed.");
}

int main(int argc, char** argv)
{
    ComPtr<ID3D12InfoQueue> messages;
    try
    {
        const std::filesystem::path output = argc > 1 ? argv[1] : "benchmark";
        const bool separation=argc>2 && std::string(argv[2])=="--separation-validate";
        const bool features = separation || (argc > 2 && (std::string(argv[2]) == "--features" || std::string(argv[2]) == "--features-validate"));
        const bool validate = argc > 2 && (std::string(argv[2]) == "--validate" || std::string(argv[2]) == "--features-validate" || std::string(argv[2]) == "--quality240-validate");
        const bool temporal = argc > 2 && std::string(argv[2]) == "--temporal";
        const bool taaProfile = argc > 2 && std::string(argv[2]) == "--taa-profile";
        const bool quality = argc > 2 && std::string(argv[2]) == "--quality";
        const bool performance = argc > 2 && std::string(argv[2]) == "--performance";
        const bool presentProfile=argc>2 && (std::string(argv[2])=="--quality240-present");
        const bool quality240 = presentProfile || (argc > 2 && (std::string(argv[2]) == "--quality240" || std::string(argv[2]) == "--quality240-validate"));
        const bool featureGallery = quality240 || (argc > 2 && std::string(argv[2]) == "--feature-gallery");
        std::filesystem::create_directories(output);
        if (validate || separation)
        {
            ComPtr<ID3D12Debug> debug; Check(D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf())));
            debug->EnableDebugLayer();
            // GPU-based validation of the path-tracing PSOs commits tens of GB (the 2026-10-16 page-file incident; under the
            // 16 GB test cap the shader instrumentation dies with "LLVM ERROR: out of memory"), so it is opt-in as in
            // RtBenchmark: E999_FULL_GBV=1. The debug layer stays on.
            const bool fullGbv=[]{char* v=nullptr;size_t n=0;const bool on=_dupenv_s(&v,&n,"E999_FULL_GBV")==0&&v&&std::string(v)=="1";free(v);return on;}();
            ComPtr<ID3D12Debug1> gpuDebug; Check(debug.As(&gpuDebug)); if(fullGbv)gpuDebug->SetEnableGPUBasedValidation(TRUE);
            std::cout<<(fullGbv?"GPU-based validation ON":"Debug layer validation (GPU-based validation: E999_FULL_GBV=1)")<<std::endl;
        }
        D3D12Device device;
        device.GetDevice()->QueryInterface(IID_PPV_ARGS(messages.GetAddressOf()));
        ComPtr<IDXGIAdapter3> adapter;
        Check(device.GetFactory()->EnumAdapterByLuid(device.GetDevice()->GetAdapterLuid(), IID_PPV_ARGS(adapter.GetAddressOf())));
        DXGI_ADAPTER_DESC description{}; Check(adapter->GetDesc(&description));
        D3D12Pipeline pipeline(device, temporal || features ? 512 : 1920, temporal || features ? 288 : 1080);
        D3D12CommandContext context(device); // Drains before pipeline destruction.
        if (temporal) { TemporalProbe(device,context,pipeline,output); return 0; }
        if (features)
        {
            FeatureProbe(device,context,pipeline,output,separation);
            context.WaitForGpu();
            if(messages) for(UINT64 i=0;i<messages->GetNumStoredMessages();++i)
            {
                SIZE_T bytes=0; Check(messages->GetMessage(i,nullptr,&bytes)); std::vector<unsigned char> storage(bytes);
                auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); Check(messages->GetMessage(i,message,&bytes));
                if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) throw std::runtime_error(message->pDescription);
            }
            return 0;
        }
        Scene gallery = CreateGalleryScene(device, context);
        if(featureGallery) gallery=CreateRasterFeatureScene(device,context,gallery);
        pipeline.SetSceneLighting(.25f, 0); pipeline.SetExposureEV(-.3f);
        pipeline.CaptureReflectionProbe(device, gallery, {0,2,0}, {-8,0,-7}, {8,7,9});
        pipeline.CaptureReflectionProbe(device, gallery, {0,2.65f,1}, {-8,0,-7}, {8,7,9}, 0);
        pipeline.CaptureReflectionProbe(device, gallery, {-4,1.45f,4}, {-8,0,-7}, {8,7,9}, 1);
        pipeline.CaptureReflectionProbe(device, gallery, {4,1.45f,4}, {-8,0,-7}, {8,7,9}, 2);
        pipeline.SetFogDensity(.0008f); pipeline.SetFogDistance(6,6); pipeline.SetFogColor({.12f,.16f,.2f});
        pipeline.SetVolumetricEnabled(false); pipeline.SetBloomStrength(.09f);
        if (performance) { pipeline.SetSsaoSamples(16); pipeline.SetSsrSteps(48); pipeline.SetLocalVolumetricEnabled(false); pipeline.SetSsrEnabled(false); pipeline.SetSsaoEnabled(false); }
        if(performance || featureGallery) pipeline.SetFilmicToneMapping(true);
        if(featureGallery)
        {
            pipeline.SetSsaoSamples(32); pipeline.SetSsrSteps(48); pipeline.SetLocalVolumetricEnabled(false);
            pipeline.ConfigureDynamicProbe({0,2.65f,1},{-8,0,-7},{8,7,9},0); pipeline.SetDynamicProbeEnabled(true);
            if(quality240) { pipeline.SetSsaoSamples(64); pipeline.SetSsrSteps(72); pipeline.SetLocalVolumetricEnabled(true); pipeline.SetDynamicProbeFrameBudget(3.4f); }
        }
        pipeline.SetGpuProfiling(true);
        std::ofstream csv(output / "timings.csv");
        csv << "width,height,scenario,frames,wall_ms,cpu_submit_mean_ms,cpu_submit_p95_ms,gpu_ms,cpu_record_mean_ms,local_vram_mib,private_ram_mib,CSM,LocalShadows,Motion,SSAO,Opaque,SSR,Glass,Fog,TAA,Exposure,Bloom,ToneMap,gpu_p95_ms,gpu_p99_ms,gpu_slow1pct_mean_ms,gpu_max_ms,frame_p99_ms,frame_slow1pct_mean_ms,frame_max_ms,probe_updates,probe_hz,present\n";
        const UINT sizes[][2] = {{1920,1080},{2560,1440},{3840,2160}};
        const float clear[4] = {0,0,0,1};
        for (const auto& size : sizes)
        {
            if(quality240 && size[0]!=3840) continue;
            std::unique_ptr<Window> displayWindow;
            std::unique_ptr<D3D12SwapChain> displaySwap;
            if(presentProfile)
            {
                SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                displayWindow=std::make_unique<Window>(size[0],size[1],L"Engine 999 - 4K 240Hz validation (auto closes)");
                const HWND handle=displayWindow->GetNativeHandle();
                MONITORINFOEXW monitor{}; monitor.cbSize=sizeof(monitor);
                if(!GetMonitorInfoW(MonitorFromWindow(handle,MONITOR_DEFAULTTOPRIMARY),&monitor)) throw std::runtime_error("Monitor query failed.");
                DEVMODEW mode{}; mode.dmSize=sizeof(mode);
                if(EnumDisplaySettingsW(monitor.szDevice,ENUM_CURRENT_SETTINGS,&mode))
                    std::cout << "Present monitor: " << mode.dmPelsWidth << 'x' << mode.dmPelsHeight << " @ " << mode.dmDisplayFrequency << " Hz\n";
                if(monitor.rcMonitor.right-monitor.rcMonitor.left!=LONG(size[0]) || monitor.rcMonitor.bottom-monitor.rcMonitor.top!=LONG(size[1]))
                    throw std::runtime_error("Present validation requires a native 3840x2160 monitor.");
                SetWindowLongPtrW(handle,GWL_STYLE,WS_POPUP|WS_VISIBLE);
                SetWindowPos(handle,BackgroundMode()?HWND_BOTTOM:HWND_TOP,monitor.rcMonitor.left,monitor.rcMonitor.top,size[0],size[1],SWP_FRAMECHANGED|(BackgroundMode()?SWP_NOACTIVATE|SWP_NOMOVE:0));if(BackgroundMode())PlaceInBackground(handle);
                displaySwap=std::make_unique<D3D12SwapChain>(device,handle);
                displaySwap->SetVsync(false);
            }
            context.WaitForGpu(); pipeline.Resize(size[0], size[1]);
            D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = size[0]; desc.Height = size[1]; desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            ComPtr<ID3D12Resource> target;
            Check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(target.GetAddressOf())));
            D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 1;
            ComPtr<ID3D12DescriptorHeap> rtvs; Check(device.GetDevice()->CreateDescriptorHeap(&hd, IID_PPV_ARGS(rtvs.GetAddressOf())));
            auto rtv = rtvs->GetCPUDescriptorHandleForHeapStart();
            D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            device.GetDevice()->CreateRenderTargetView(target.Get(), &view, rtv);
            const char* scenarios[] = {"static_async", "static_sync", "moving_async", "ssr_off", "original_ssao"};
            for (UINT mode = 0; mode < 5; ++mode)
            {
                if ((taaProfile || quality) && mode != 0) continue;
                if ((performance || featureGallery) && mode != 0 && mode != 2) continue;
                context.WaitForGpu(); Camera camera; SetGalleryCamera(camera);
                pipeline.ResetTaaHistory(); pipeline.SetSsrEnabled(!performance && mode != 3);
                pipeline.SetPrecomputedSsaoKernel(mode != 4);
                const UINT warmup = validate ? 8 : (performance || quality240) ? 1200 : featureGallery ? 240 : 40, count = validate ? 24 : (performance || quality240) ? 4800 : featureGallery ? 960 : 240;
                auto lastProbe=Clock::now();
                std::vector<double> cpu;
                std::vector<double> gpuSamples;
                std::vector<double> frameSamples;
                std::array<double,12> gpu{};
                double record = 0;
                Clock::time_point start;
                unsigned initialProbeUpdates=0;
                for (UINT frame = 0; frame < warmup + count; ++frame)
                {
                    if (frame == warmup) { context.WaitForGpu(); start = Clock::now(); initialProbeUpdates=pipeline.GetDynamicProbeUpdates(); }
                    const auto frameBegin=Clock::now();
                    if(displayWindow)
                    {
                        displayWindow->PollEvents();
                        if(displayWindow->ShouldClose())
                        {
                            context.WaitForGpu();
                            throw std::runtime_error("Present validation closed before completion.");
                        }
                    }
                    if (mode == 2)
                    {
                        const float phase = static_cast<float>(frame) * .025f;
                        camera.LookAt({6.6f+std::sin(phase),3.5f,-10.5f+std::cos(phase)}, {0,2,1.2f});
                        if(featureGallery) gallery.LightAt(0).position.x=-3+std::sin(phase)*2;
                    }
                    if(featureGallery && std::chrono::duration<double>(Clock::now()-lastProbe).count()>=1.0/40)
                    {
                        pipeline.UpdateDynamicProbe(device,gallery,true); lastProbe=Clock::now();
                    }
                    pipeline.SetExposureDeltaTime(1.0f/60);
                    const auto begin = Clock::now();
                    context.RenderScene(displaySwap ? displaySwap->GetCurrentBackBuffer() : target.Get(), displaySwap ? displaySwap->GetCurrentRtv() : rtv, clear, pipeline, gallery,
                        camera.GetViewProjection(static_cast<float>(size[0])/size[1]), camera.GetPosition(), mode != 1);
                    if(displaySwap) displaySwap->Present();
                    const auto end = Clock::now();
                    if (frame >= warmup)
                    {
                        frameSamples.push_back(std::chrono::duration<double,std::milli>(end-frameBegin).count());
                        cpu.push_back(std::chrono::duration<double,std::milli>(end-begin).count());
                        record += context.GetLastCpuRecordMilliseconds()/count;
                        const auto& times = pipeline.GetGpuTimes();
                        gpuSamples.push_back(std::accumulate(times.begin(),times.end(),0.0));
                        for (size_t i = 0; i < gpu.size(); ++i) gpu[i] += times[i]/count;
                    }
                }
                context.WaitForGpu();
                const double wall = std::chrono::duration<double,std::milli>(Clock::now()-start).count()/count;
                const double mean = std::accumulate(cpu.begin(), cpu.end(), 0.0)/count;
                std::sort(cpu.begin(), cpu.end());
                std::sort(gpuSamples.begin(),gpuSamples.end());
                std::sort(frameSamples.begin(),frameSamples.end());
                DXGI_QUERY_VIDEO_MEMORY_INFO memory{}; Check(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory));
                PROCESS_MEMORY_COUNTERS_EX ram{}; ram.cb = sizeof(ram);
                if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&ram), sizeof(ram)))
                    throw std::runtime_error("Process memory query failed.");
                const double total = std::accumulate(gpu.begin(), gpu.end(), 0.0);
                csv << size[0] << ',' << size[1] << ',' << scenarios[mode] << ',' << count << ',' << wall << ',' << mean << ',' << cpu[count*95/100] << ',' << total << ',' << record << ',' << memory.CurrentUsage/1048576.0 << ',' << ram.PrivateUsage/1048576.0;
                for (double time : gpu) csv << ',' << time;
                const unsigned tail=count-count*99/100;
                const double slowMean=std::accumulate(gpuSamples.end()-tail,gpuSamples.end(),0.0)/tail;
                const double frameSlowMean=std::accumulate(frameSamples.end()-tail,frameSamples.end(),0.0)/tail;
                csv << ',' << gpuSamples[count*95/100] << ',' << gpuSamples[count*99/100] << ',' << slowMean << ',' << gpuSamples.back()
                    << ',' << frameSamples[count*99/100] << ',' << frameSlowMean << ',' << frameSamples.back()
                    << ',' << pipeline.GetDynamicProbeUpdates()-initialProbeUpdates << ',' << (pipeline.GetDynamicProbeUpdates()-initialProbeUpdates)*1000.0/(wall*count) << ',' << presentProfile << '\n'; csv.flush();
                std::cout << size[0] << 'x' << size[1] << ' ' << scenarios[mode] << " wall=" << wall << " GPU=" << total << " ms\n";
                if (!presentProfile && (mode == 0 || mode == 2 || mode == 4))
                    SaveBmp(output / (std::to_string(size[0])+"-"+scenarios[mode]+".bmp"), size[0], size[1], Pixels(device, context, target.Get()));
            }
            if (validate || quality)
            {
                Scene material;
                auto exhibit = gallery.GetObjects().back();
                exhibit.reflectionProbe = -1;
                exhibit.transform.position = {0,0,0};
                exhibit.transform.scale = {1,1,1};
                exhibit.material.emissiveColor = {0,0,0};
                material.Add(exhibit);
                for (UINT frame = 0; frame < 48; ++frame)
                {
                    const bool galleryMode = (frame/8)%2 == 0;
                    pipeline.SetLocalReflectionEnabled(galleryMode);
                    pipeline.SetSceneLighting(galleryMode ? .25f : 1.0f, galleryMode ? 0.0f : 1.0f);
                    pipeline.SetSsaoEnabled(frame%3 != 0);
                    pipeline.SetPrecomputedSsaoKernel(true);
                    Camera camera;
                    if (galleryMode) camera.LookAt({4,2.4f,-.5f}, {4,1.45f,4});
                    context.RenderScene(target.Get(), rtv, clear, pipeline, galleryMode ? gallery : material,
                        camera.GetViewProjection(static_cast<float>(size[0])/size[1]), camera.GetPosition(), true);
                }
                context.WaitForGpu();
                pipeline.SetLocalReflectionEnabled(true); pipeline.SetSceneLighting(.25f,0); pipeline.SetSsaoEnabled(true);
                pipeline.SetSsrEnabled(true);
                for (UINT distance = 0; distance < 2; ++distance)
                {
                    Camera camera;
                    camera.LookAt(distance == 0 ? DirectX::XMFLOAT3{4,1.7f,1.8f} : DirectX::XMFLOAT3{4,2,-4}, {4,1.45f,4});
                    pipeline.ResetTaaHistory();
                    for (UINT frame = 0; frame < 24; ++frame)
                        context.RenderScene(target.Get(), rtv, clear, pipeline, gallery,
                            camera.GetViewProjection(static_cast<float>(size[0])/size[1]), camera.GetPosition(), true);
                    SaveBmp(output / (std::to_string(size[0])+(distance == 0 ? "-silver-near.bmp" : "-silver-far.bmp")),
                        size[0], size[1], Pixels(device, context, target.Get()));
                    if (quality && distance == 0)
                    {
                        pipeline.SetTaaEnabled(false);
                        context.RenderScene(target.Get(),rtv,clear,pipeline,gallery,
                            camera.GetViewProjection(static_cast<float>(size[0])/size[1]),camera.GetPosition());
                        SaveBmp(output/(std::to_string(size[0])+"-silver-aa-off.bmp"),size[0],size[1],Pixels(device,context,target.Get()));
                        pipeline.SetTaaEnabled(true);
                    }
                }
            }
        }
        context.WaitForGpu();
        if (messages)
            for (UINT64 i = 0; i < messages->GetNumStoredMessages(); ++i)
            {
                SIZE_T bytes = 0; messages->GetMessage(i, nullptr, &bytes);
                std::vector<unsigned char> storage(bytes); auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
                Check(messages->GetMessage(i, message, &bytes));
                if (message->Severity <= D3D12_MESSAGE_SEVERITY_ERROR) throw std::runtime_error(message->pDescription);
            }
        if (!csv) throw std::runtime_error("Timing CSV write failed.");
        std::cout << "Gallery benchmark/captures completed without D3D12 errors. Validation=" << validate << '\n';
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        if(messages) for(UINT64 i=0;i<messages->GetNumStoredMessages();++i)
        {
            SIZE_T bytes=0;
            if(FAILED(messages->GetMessage(i,nullptr,&bytes))) continue;
            std::vector<unsigned char> storage(bytes);
            auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            if(SUCCEEDED(messages->GetMessage(i,message,&bytes)) && message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)
                std::cerr << message->pDescription << '\n';
        }
        return 1;
    }
}
