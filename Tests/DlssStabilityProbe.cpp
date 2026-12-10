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
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <DirectXPackedVector.h>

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
static std::vector<unsigned char> Read(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* target,D3D12_RESOURCE_STATES initialState=D3D12_RESOURCE_STATE_COMMON,double* hdrMean=nullptr,std::vector<float>* motion=nullptr){
    context.WaitForGpu();const auto desc=target->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;
    Check(device.GetDevice()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
    Check(device.GetDevice()->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
    D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={target,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,initialState,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
    D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=target;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);Check(list->Close());ID3D12CommandList* lists[]={list.Get()};device.GetCommandQueue()->ExecuteCommandLists(1,lists);context.WaitForGpu();
    void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};Check(readback->Map(0,&range,&data));
    const UINT width=UINT(desc.Width),height=desc.Height;std::vector<unsigned char> pixels(size_t(width)*height*4);
    if(motion){if(desc.Format!=DXGI_FORMAT_R16G16_FLOAT)throw std::runtime_error("Expected RG16 motion vectors");motion->resize(size_t(width)*height*2);for(UINT y=0;y<height;++y){auto* row=reinterpret_cast<const uint16_t*>(static_cast<unsigned char*>(data)+footprint.Offset+size_t(y)*footprint.Footprint.RowPitch);for(UINT x=0;x<width*2;++x)(*motion)[size_t(y)*width*2+x]=DirectX::PackedVector::XMConvertHalfToFloat(row[x]);}}
    double sum=0;float peak=0;size_t invalid=0;
    for(UINT y=0;y<height;++y){auto* row=static_cast<unsigned char*>(data)+footprint.Offset+size_t(y)*footprint.Footprint.RowPitch;
        if(desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT){auto* half=reinterpret_cast<const uint16_t*>(row);
            for(UINT x=0;x<width;++x){float rgb[3];for(UINT c=0;c<3;++c){const float value=DirectX::PackedVector::XMConvertHalfToFloat(half[x*4+c]);rgb[c]=value;invalid+=!std::isfinite(value);peak=std::max(peak,value);const float v=std::max(0.f,std::isfinite(value)?value:0.f);pixels[(size_t(y)*width+x)*4+c]=static_cast<unsigned char>(255*v/(1+v));}sum+=.2126*rgb[0]+.7152*rgb[1]+.0722*rgb[2];pixels[(size_t(y)*width+x)*4+3]=255;}
        }else std::memcpy(pixels.data()+size_t(y)*width*4,row,size_t(width)*4);
    }
    if(desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT){if(hdrMean)*hdrMean=sum/(double(width)*height);std::cout<<"HDR mean="<<sum/(double(width)*height)<<" peak="<<peak<<" invalid="<<invalid<<std::endl;}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return pixels;
}
static void SaveBmp(const std::filesystem::path& path,const std::vector<unsigned char>& rgba,UINT width,UINT height){
    std::vector<unsigned char> bgra(rgba.size());for(size_t i=0;i<rgba.size();i+=4){bgra[i]=rgba[i+2];bgra[i+1]=rgba[i+1];bgra[i+2]=rgba[i];bgra[i+3]=255;}
    BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);file.bfSize=file.bfOffBits+DWORD(bgra.size());
    BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=LONG(width);info.biHeight=-LONG(height);info.biPlanes=1;info.biBitCount=32;
    std::ofstream stream(path,std::ios::binary);stream.write(reinterpret_cast<char*>(&file),sizeof(file));stream.write(reinterpret_cast<char*>(&info),sizeof(info));stream.write(reinterpret_cast<const char*>(bgra.data()),std::streamsize(bgra.size()));
}

int main(int argc,char** argv){try{
    if(argc<3){std::cerr<<"usage: DlssStabilityProbe <output-folder> <config> [frames] [exposureEV] [4k]\n configs: native-denoise native-nrd dlss dlss-rr showcase-gi showcase-pt default-ultra default-no-gi default-floor default-floor-no-di default-floor-no-gi default-floor-no-rr\n";return 2;}
    const std::filesystem::path output=argv[1];const std::string config=argv[2];const unsigned warmup=argc>3?unsigned(std::stoul(argv[3])):120;
    const float exposure=argc>4?std::stof(argv[4]):0.f;const bool uhd=argc>5&&std::string(argv[5])=="4k";
    std::filesystem::create_directories(output);const UINT width=uhd?3840:1920,height=uhd?2160:1080;
    D3D12Device device(true);if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;
    D3D12CommandContext context(device);Scene scene=CreateGalleryScene(device,context);if(config.rfind("default-",0)!=0)scene=CreateRasterFeatureScene(device,context,scene);
    D3D12RtRenderer renderer(device);renderer.Prepare(device,context,scene);
    Window window(width,height,L"Engine999 stability probe");auto handle=window.GetNativeHandle();RequestForeground(handle);
    D3D12SwapChain swap(device,handle);swap.SetVsync(false);auto target=Target(device,width,height);renderer.Resize(width,height);
    // Mirror the shipped Engine.rb defaults (bloom/fog/accumulation on).
    renderer.SetBloom(true,.09f);renderer.SetFog(true,.0008f,6.f);renderer.SetAccumulationEnabled(true);renderer.SetExposureEV(exposure);
    if(config=="default-ultra"||config=="default-no-gi"||config=="default-floor"||config=="default-floor-raw"||config=="default-floor-no-gi-history"||config=="default-floor-moving"||config=="default-floor-raw-moving"||config=="default-floor-fast-moving"||config=="default-floor-fast-raw-moving"||config=="default-floor-dlaa-moving"||config=="default-floor-no-di"||config=="default-floor-no-gi"||config=="default-floor-no-rr"||config=="default-floor-no-rr-moving"){
        if(!device.Dlss()||!device.Dlss()->SuperResolutionSupported()||
           (config.find("-no-rr")==std::string::npos&&!device.Dlss()->RayReconstructionSupported()))return 77;
        renderer.SetPathOptions(true,3,config.find("-raw")==std::string::npos);renderer.SetReStirEnabled(device,context,config!="default-floor-no-di");
        renderer.SetReStirGiEnabled(context,config!="default-no-gi"&&config!="default-floor-no-gi");renderer.SetNrdEnabled(context,true);
        if(config=="default-floor-no-gi-history")renderer.SetGiPtTemporalEnabled(false);
        renderer.SetTextureFilter(1);renderer.SetAdvancedGlass(true,0);
        renderer.SetDlssOptions(device,context,config=="default-floor-dlaa-moving"?1:2,0,1,config.find("-no-rr")==std::string::npos);
    }
    else if(config=="custom"){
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
        if(config=="default-floor-no-gi-history")renderer.SetGiPtTemporalEnabled(false);
        renderer.SetTextureFilter(1);renderer.SetAdvancedGlass(true,0);renderer.SetBloom(true,.12f);
        renderer.SetDlssOptions(device,context,2,0,1,true);
    }
    else if(config=="native-nrd")renderer.SetNrdEnabled(context,true);
    else if(config=="dlss")renderer.SetDlssOptions(device,context,2,0,1,false);
    else if(config=="dlss-rr"){renderer.SetReStirEnabled(device,context,true);renderer.SetDlssOptions(device,context,2,0,1,true);}
    else if(config!="native-denoise")throw std::invalid_argument("unknown config");
    // Diagnostics: E999_PROBE_DI=0 / E999_PROBE_GI=0 override the default-* ReSTIR switches.
    if(config.rfind("default-",0)==0){if(const char* v=std::getenv("E999_PROBE_DI"))renderer.SetReStirEnabled(device,context,std::atoi(v)!=0);if(const char* v=std::getenv("E999_PROBE_GI"))renderer.SetReStirGiEnabled(context,std::atoi(v)!=0);}
    Camera camera;SetGalleryCamera(camera);
    if(config.rfind("default-floor",0)==0)camera.LookAt({6.6f,3.5f,-10.5f},{4,0,-6});
    // E999_PROBE_CAMERA="ex ey ez tx ty tz" replaces the camera (artifact hunting at a reported view).
    float view[6]{};bool hasView=false;
    if(const char* text=std::getenv("E999_PROBE_CAMERA")){std::istringstream in(text);for(auto& x:view)in>>x;if(in){camera.LookAt({view[0],view[1],view[2]},{view[3],view[4],view[5]});hasView=true;}}
    // E999_PROBE_STRAFE=<metres per second> (with E999_PROBE_CAMERA): the camera slides sideways and back
    // (1 m sweep, 60 fps), the slow close-up walk where lit floor detail is reported to wrinkle.
    const float strafe=hasView&&std::getenv("E999_PROBE_STRAFE")?std::stof(std::getenv("E999_PROBE_STRAFE")):0.f;
    unsigned serial=0;bool frozen=false;
    auto frame=[&](ID3D12Resource* destination,bool present){window.PollEvents();
        if(strafe>0&&!frozen){const float fx=view[3]-view[0],fz=view[5]-view[2],length=std::sqrt(fx*fx+fz*fz),sx=-fz/length,sz=fx/length;const float period=2/strafe*60,phase=std::fmod(float(serial),period)/period,s=phase<.5f?phase*2:2-phase*2;
            const float o=s-.5f;camera.LookAt({view[0]+sx*o,view[1],view[2]+sz*o},{view[3]+sx*o,view[4],view[5]+sz*o});}
        if(config.find("moving")!=std::string::npos){const bool fast=config.find("fast")!=std::string::npos;camera.Rotate((fast?.8f:.15f)*std::cos(float(serial)*.03f),(fast?.2f:.05f)*std::sin(float(serial)*.03f));}if(device.Dlss())device.Dlss()->Begin(serial++);context.RenderRt(destination,renderer,scene,camera.GetViewProjection(float(width)/height),camera.GetPosition(),present);if(device.Dlss())device.Dlss()->Present(false);swap.Present();if(device.Dlss())device.Dlss()->Present(true);};
    double referenceHdr=0;
    for(unsigned i=0;i<warmup;++i){
        frame(swap.GetCurrentBackBuffer(),true);
        if(i==31||i==255||i==1023||(i+1)%4096==0||i+1==warmup){
            frame(target.Get(),false);const auto pixels=Read(device,context,target.Get());double mean=0;
            for(size_t p=0;p<pixels.size();p+=4)mean+=.2126*pixels[p]+.7152*pixels[p+1]+.0722*pixels[p+2];
            SaveBmp(output/(config+"-frame-"+std::to_string(i+1)+".bmp"),pixels,width,height);
            std::cout<<config<<" frame="<<i+1<<" meanLuma="<<mean/(double(width)*height)<<std::endl;
            if(config.rfind("default-",0)==0){
                double meanHdr=0;std::cout<<"raw ";auto raw=Read(device,context,renderer.RadianceImage(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,&meanHdr);
                SaveBmp(output/(config+"-raw-"+std::to_string(i+1)+".bmp"),raw,renderer.InputWidth(),renderer.InputHeight());
                std::cout<<"resolved ";Read(device,context,renderer.ResolvedImage(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                if(i==255)referenceHdr=meanHdr;
                if(config.rfind("default-floor",0)==0&&i>=4095&&(!std::isfinite(meanHdr)||meanHdr>std::max(referenceHdr*2,referenceHdr+.05)))throw std::runtime_error("Static floor HDR energy grew beyond its converged reference");
            }
        }
    }
    context.WaitForGpu();double gpuSum=0;const auto start=std::chrono::steady_clock::now();for(unsigned i=0;i<60;++i){frame(swap.GetCurrentBackBuffer(),true);gpuSum+=renderer.GetGpuMilliseconds();}context.WaitForGpu();
    const double fps=60/std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    // Consecutive displayed frames after convergence.
    std::vector<std::vector<unsigned char>> frames,rawFrames;std::vector<std::vector<float>> motionFrames;
    for(unsigned i=0;i<9;++i){frame(target.Get(),false);frames.push_back(Read(device,context,target.Get()));
        if(config.rfind("default-floor",0)==0){std::cout<<"measurement raw ";rawFrames.push_back(Read(device,context,renderer.RadianceImage(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE));motionFrames.emplace_back();Read(device,context,renderer.MotionImage(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,nullptr,&motionFrames.back());}
    }
    double delta=0;size_t sparkles=0,samples=0;double luminance=0;
    for(size_t f=1;f<frames.size();++f)for(size_t i=0;i<frames[f].size();i+=4){int d=0;for(int c=0;c<3;++c)d=std::max(d,std::abs(int(frames[f][i+c])-int(frames[f-1][i+c])));delta+=d;sparkles+=d>48;++samples;}
    for(size_t i=0;i<frames.back().size();i+=4)luminance+=.2126*frames.back()[i]+.7152*frames.back()[i+1]+.0722*frames.back()[i+2];
    SaveBmp(output/(config+".bmp"),frames.back(),width,height);
    // Where the instability is: max per-pixel change across the window, x4.
    std::vector<unsigned char> heat(frames.back().size(),0);
    for(size_t f=1;f<frames.size();++f)for(size_t i=0;i<heat.size();i+=4){int d=0;for(int c=0;c<3;++c)d=std::max(d,std::abs(int(frames[f][i+c])-int(frames[f-1][i+c])));heat[i]=heat[i+1]=heat[i+2]=unsigned char(std::max<int>(heat[i],std::min(255,d*4)));heat[i+3]=255;}
    SaveBmp(output/(config+"-delta.bmp"),heat,width,height);
    std::cout<<config<<" input="<<renderer.InputWidth()<<"x"<<renderer.InputHeight()<<" meanDelta="<<delta/samples<<" sparklePerMillion="<<1e6*double(sparkles)/samples<<" meanLuma="<<luminance/(double(width)*height)<<" fps="<<fps<<" gpuMs="<<gpuSum/60<<std::endl;
    // SR must retain NRD while stationary: no native progressive average replaces it.
    // Switching NRD off at frame 16 measured 0.59 here; sustained NRD measures 0.22.
    if(config=="default-floor-no-rr"&&warmup>=1024&&delta/samples>.4)
        throw std::runtime_error("Stationary SR denoising regressed after temporal convergence");
    if(!rawFrames.empty()){
        double rawDelta=0;size_t rawSamples=0;
        for(size_t f=1;f<rawFrames.size();++f)for(size_t p=0;p<rawFrames[f].size();p+=4){
            int difference=0;for(size_t c=0;c<3;++c)difference=std::max(difference,std::abs(int(rawFrames[f][p+c])-int(rawFrames[f-1][p+c])));
            rawDelta+=difference;++rawSamples;
        }
        std::cout<<"rawMeanDelta="<<rawDelta/rawSamples<<std::endl;
        // The old 50% fresh-sample substitution measured 4.63 at this fixed view;
        // permuted full reuse measures 3.34, retaining the intended variance reduction.
        if(config=="default-floor"&&warmup>=1024&&rawDelta/rawSamples>4.1)
            throw std::runtime_error("RR reservoir reuse lost its input variance reduction");
    }
    if(!motionFrames.empty()){
        auto lum=[&](size_t f,int x,int y){const size_t p=(size_t(y)*width+x)*4;return .2126f*frames[f][p]+.7152f*frames[f][p+1]+.0722f*frames[f][p+2];};std::vector<float> errors;
        for(size_t f=1;f<frames.size();++f)for(UINT y=height/3;y+2<height;++y)for(UINT x=2;x+2<width;++x){
            const UINT ix=std::min(renderer.InputWidth()-1,x*renderer.InputWidth()/width),iy=std::min(renderer.InputHeight()-1,y*renderer.InputHeight()/height);const size_t m=(size_t(iy)*renderer.InputWidth()+ix)*2;
            const float px=float(x)+motionFrames[f][m]*width,py=float(y)+motionFrames[f][m+1]*height;if(px<1||py<1||px>=width-2||py>=height-2)continue;const int bx=int(std::floor(px)),by=int(std::floor(py));const float fx=px-bx,fy=py-by;
            const float a=lum(f-1,bx,by),b=lum(f-1,bx+1,by),c=lum(f-1,bx,by+1),d=lum(f-1,bx+1,by+1);
            if(std::max({a,b,c,d})-std::min({a,b,c,d})>3||std::abs(lum(f,int(x)-1,y)-lum(f,int(x)+1,y))>3||std::abs(lum(f,x,int(y)-1)-lum(f,x,int(y)+1))>3)continue;
            const float previous=(a*(1-fx)+b*fx)*(1-fy)+(c*(1-fx)+d*fx)*fy;errors.push_back(std::abs(lum(f,x,y)-previous));
        }
        if(errors.empty())throw std::runtime_error("No flat floor samples for motion compensated noise measurement");double sum=0;for(float v:errors)sum+=v;std::sort(errors.begin(),errors.end());std::cout<<"floorReprojectedMean="<<sum/errors.size()<<" floorReprojectedP95="<<errors[size_t(errors.size()*.95)]<<" samples="<<errors.size()<<std::endl;
        // E999_PROBE_MVSCAN=1: reprojection error on edges (gradient > 8) with the motion vectors scaled by
        // 0.8..1.2 and offset by +-0.5 output pixels; correct vectors give the minimum at scale 1, offset 0.
        if(std::getenv("E999_PROBE_MVSCAN"))for(float scale:{.8f,.9f,1.f,1.1f,1.2f})for(float offset:{-.5f,0.f,.5f})for(int axis=0;axis<(offset==0?1:2);++axis){double edge=0;size_t count=0;
         for(size_t f=1;f<frames.size();++f)for(UINT y=4;y+4<height;y+=2)for(UINT x=4;x+4<width;x+=2){
          if(std::max(std::abs(lum(f,int(x)-1,y)-lum(f,int(x)+1,y)),std::abs(lum(f,x,int(y)-1)-lum(f,x,int(y)+1)))<8)continue;
          const UINT ix=std::min(renderer.InputWidth()-1,x*renderer.InputWidth()/width),iy=std::min(renderer.InputHeight()-1,y*renderer.InputHeight()/height);const size_t m=(size_t(iy)*renderer.InputWidth()+ix)*2;
          const float px=float(x)+motionFrames[f][m]*width*scale+(axis==0?offset:0),py=float(y)+motionFrames[f][m+1]*height*scale+(axis==1?offset:0);if(px<1||py<1||px>=width-2||py>=height-2)continue;const int bx=int(std::floor(px)),by=int(std::floor(py));const float fx=px-bx,fy=py-by;
          const float previous=(lum(f-1,bx,by)*(1-fx)+lum(f-1,bx+1,by)*fx)*(1-fy)+(lum(f-1,bx,by+1)*(1-fx)+lum(f-1,bx+1,by+1)*fx)*fy;edge+=std::abs(lum(f,x,y)-previous);++count;}
         std::cout<<"mvscan scale="<<scale<<" offset"<<(axis?"Y":"X")<<"="<<offset<<" edgeError="<<edge/std::max<size_t>(count,1)<<std::endl;}
    }
    // Strafe: the last moving frame against the image after stopping there (240 frames): brightness ratio
    // and mean absolute luminance error over the lower two thirds (the floor). Saves both and the error x8.
    if(strafe>0){frozen=true;const auto& moving=frames.back();for(unsigned i=0;i<240;++i)frame(swap.GetCurrentBackBuffer(),true);frame(target.Get(),false);const auto still=Read(device,context,target.Get());
        double a=0,b=0,e=0;size_t n=0;std::vector<unsigned char> map(still.size(),0);
        for(UINT y=height/3;y<height;++y)for(UINT x=0;x<width;++x){const size_t p=(size_t(y)*width+x)*4;const double lm=.2126*moving[p]+.7152*moving[p+1]+.0722*moving[p+2],ls=.2126*still[p]+.7152*still[p+1]+.0722*still[p+2];a+=lm;b+=ls;e+=std::abs(lm-ls);++n;map[p]=map[p+1]=map[p+2]=unsigned char(std::min(255.,std::abs(lm-ls)*8));}
        SaveBmp(output/(config+"-stopped.bmp"),still,width,height);SaveBmp(output/(config+"-stop-error.bmp"),map,width,height);
        std::cout<<"strafe movingBrightness="<<a/std::max(1.,b)<<" stopError="<<e/std::max<size_t>(n,1)<<std::endl;}
    context.WaitForGpu();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
