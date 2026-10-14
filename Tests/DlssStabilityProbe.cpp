// Static-camera image stability probe for the RT output paths.
// Renders the gallery with a fixed camera, then measures frame-to-frame change
// of the displayed image. A correct temporal path converges: shaking (bad DLSS
// jitter) or fireflies show up as a high mean delta / sparkle rate.
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/core/BackgroundMode.h"
#include "Engine/renderer/D3D12/D3D12Dlss.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12SwapChain.h"
#include "Engine/renderer/scene/GalleryScene.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/core/Window.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <chrono>

using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Stability probe D3D12 call failed.");}
static ComPtr<ID3D12Resource> Target(const D3D12Device& device,UINT width,UINT height){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=height;
    desc.DepthOrArraySize=1;desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));return target;
}
// Returns tightly packed RGBA8.
static std::vector<unsigned char> Read(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* target){
    context.WaitForGpu();const auto desc=target->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
    Check(device.GetDevice()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
    Check(device.GetDevice()->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
    D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={target,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
    D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=target;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);Check(list->Close());ID3D12CommandList* lists[]={list.Get()};device.GetCommandQueue()->ExecuteCommandLists(1,lists);context.WaitForGpu();
    void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&data));
    const UINT width=UINT(desc.Width),height=desc.Height;std::vector<unsigned char> pixels(size_t(width)*height*4);
    for(UINT y=0;y<height;++y)std::memcpy(pixels.data()+size_t(y)*width*4,static_cast<unsigned char*>(data)+footprint.Offset+size_t(y)*footprint.Footprint.RowPitch,size_t(width)*4);
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return pixels;
}
static void SaveBmp(const std::filesystem::path& path,const std::vector<unsigned char>& rgba,UINT width,UINT height){
    std::vector<unsigned char> bgra(rgba.size());for(size_t i=0;i<rgba.size();i+=4){bgra[i]=rgba[i+2];bgra[i+1]=rgba[i+1];bgra[i+2]=rgba[i];bgra[i+3]=255;}
    BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);file.bfSize=file.bfOffBits+DWORD(bgra.size());
    BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=LONG(width);info.biHeight=-LONG(height);info.biPlanes=1;info.biBitCount=32;
    std::ofstream stream(path,std::ios::binary);stream.write(reinterpret_cast<char*>(&file),sizeof(file));stream.write(reinterpret_cast<char*>(&info),sizeof(info));stream.write(reinterpret_cast<const char*>(bgra.data()),std::streamsize(bgra.size()));
}

int main(int argc,char** argv){try{
    if(argc<3){std::cerr<<"usage: DlssStabilityProbe <output-folder> <config> [frames] [exposureEV] [4k]\n configs: native-denoise native-nrd dlss dlss-rr showcase-gi showcase-pt\n";return 2;}
    const std::filesystem::path output=argv[1];const std::string config=argv[2];const unsigned warmup=argc>3?unsigned(std::stoul(argv[3])):120;
    const float exposure=argc>4?std::stof(argv[4]):0.f;const bool uhd=argc>5&&std::string(argv[5])=="4k";
    std::filesystem::create_directories(output);const UINT width=uhd?3840:1920,height=uhd?2160:1080;
    D3D12Device device(true);if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;
    D3D12CommandContext context(device);Scene scene=CreateGalleryScene(device,context);scene=CreateRasterFeatureScene(device,context,scene);
    D3D12RtRenderer renderer(device);renderer.Prepare(device,context,scene);
    Window window(width,height,L"Engine999 stability probe");auto handle=window.GetNativeHandle();RequestForeground(handle);
    D3D12SwapChain swap(device,handle);swap.SetVsync(false);auto target=Target(device,width,height);renderer.Resize(width,height);
    // Mirror the shipped Engine.rb defaults (bloom/fog/accumulation on).
    renderer.SetBloom(true,.09f);renderer.SetFog(true,.0008f,6.f);renderer.SetAccumulationEnabled(true);renderer.SetExposureEV(exposure);
    if(config=="custom"){
        // DLSS Quality + RR base; argv[6] adds comma-separated features: di,regir,gi,pt,b4,tf,glass
        const std::string flags=argc>6?std::string(",")+argv[6]+",":",";auto has=[&](const char* f){return flags.find(std::string(",")+f+",")!=std::string::npos;};
        if(has("di"))renderer.SetReStirEnabled(device,context,true);if(has("regir"))renderer.SetReGirEnabled(context,true);
        renderer.SetPathOptions(true,has("b4")?4:3,true);if(has("pt"))renderer.SetReStirPtEnabled(context,true);if(has("gi"))renderer.SetReStirGiEnabled(context,true);
        if(has("tf"))renderer.SetTextureFilter(1);if(has("glass"))renderer.SetAdvancedGlass(true,0);
        renderer.SetDlssOptions(device,context,2,0,1,true);
    }
    else if(config.rfind("showcase",0)==0){
        // Candidate quality defaults: DLSS Quality + RR, ReSTIR DI/ReGIR, GI or PT reuse, RTXTF, advanced glass.
        renderer.SetReStirEnabled(device,context,true);renderer.SetReGirEnabled(context,true);renderer.SetPathOptions(true,4,true);
        if(config=="showcase-pt")renderer.SetReStirPtEnabled(context,true);else renderer.SetReStirGiEnabled(context,true);
        renderer.SetTextureFilter(1);renderer.SetAdvancedGlass(true,0);renderer.SetBloom(true,.12f);
        renderer.SetDlssOptions(device,context,2,0,1,true);
    }
    else if(config=="native-nrd")renderer.SetNrdEnabled(context,true);
    else if(config=="dlss")renderer.SetDlssOptions(device,context,2,0,1,false);
    else if(config=="dlss-rr"){renderer.SetReStirEnabled(device,context,true);renderer.SetDlssOptions(device,context,2,0,1,true);}
    else if(config!="native-denoise")throw std::invalid_argument("unknown config");
    Camera camera;SetGalleryCamera(camera);unsigned serial=0;
    auto frame=[&](ID3D12Resource* destination,bool present){window.PollEvents();if(device.Dlss())device.Dlss()->Begin(serial++);context.RenderRt(destination,renderer,scene,camera.GetViewProjection(float(width)/height),camera.GetPosition(),present);if(device.Dlss())device.Dlss()->Present(false);swap.Present();if(device.Dlss())device.Dlss()->Present(true);};
    for(unsigned i=0;i<warmup;++i)frame(swap.GetCurrentBackBuffer(),true);
    context.WaitForGpu();const auto start=std::chrono::steady_clock::now();for(unsigned i=0;i<60;++i)frame(swap.GetCurrentBackBuffer(),true);context.WaitForGpu();
    const double fps=60/std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    // Consecutive displayed frames after convergence.
    std::vector<std::vector<unsigned char>> frames;for(unsigned i=0;i<9;++i){frame(target.Get(),false);frames.push_back(Read(device,context,target.Get()));}
    double delta=0;size_t sparkles=0,samples=0;double luminance=0;
    for(size_t f=1;f<frames.size();++f)for(size_t i=0;i<frames[f].size();i+=4){int d=0;for(int c=0;c<3;++c)d=std::max(d,std::abs(int(frames[f][i+c])-int(frames[f-1][i+c])));delta+=d;sparkles+=d>48;++samples;}
    for(size_t i=0;i<frames.back().size();i+=4)luminance+=.2126*frames.back()[i]+.7152*frames.back()[i+1]+.0722*frames.back()[i+2];
    SaveBmp(output/(config+".bmp"),frames.back(),width,height);
    // Where the instability is: max per-pixel change across the window, x4.
    std::vector<unsigned char> heat(frames.back().size(),0);
    for(size_t f=1;f<frames.size();++f)for(size_t i=0;i<heat.size();i+=4){int d=0;for(int c=0;c<3;++c)d=std::max(d,std::abs(int(frames[f][i+c])-int(frames[f-1][i+c])));heat[i]=heat[i+1]=heat[i+2]=unsigned char(std::max<int>(heat[i],std::min(255,d*4)));heat[i+3]=255;}
    SaveBmp(output/(config+"-delta.bmp"),heat,width,height);
    std::cout<<config<<" input="<<renderer.InputWidth()<<"x"<<renderer.InputHeight()<<" meanDelta="<<delta/samples<<" sparklePerMillion="<<1e6*double(sparkles)/samples<<" meanLuma="<<luminance/(double(width)*height)<<" fps="<<fps<<std::endl;
    context.WaitForGpu();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
