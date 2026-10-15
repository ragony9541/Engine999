// Texture streaming (A-5): requests never block the render thread, Pump honours its budget,
// ModelLoader leaves streamed slots empty but loads alpha-tested albedo synchronously,
// Apply fills arrivals, failures name the file and Clear drops stale work.
#include "Engine/assets/E999File.h"
#include "Engine/assets/ModelLoader.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/resources/TextureStreamer.h"
#include <DirectXTex.h>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Clock=std::chrono::steady_clock;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static double Ms(Clock::time_point start){return std::chrono::duration<double,std::milli>(Clock::now()-start).count();}
static void WritePng(const std::filesystem::path& file,unsigned seed,UINT size){
    DirectX::ScratchImage image;Need(SUCCEEDED(image.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM,size,size,1,1)),"image");auto* p=image.GetImage(0,0,0);
    for(UINT y=0;y<size;++y)for(UINT x=0;x<size;++x){auto* t=p->pixels+y*p->rowPitch+x*4;t[0]=uint8_t(x*seed);t[1]=uint8_t(y+seed*7);t[2]=uint8_t((x^y)+seed);t[3]=uint8_t(128+(x&127));}
    Need(SUCCEEDED(DirectX::SaveToWICFile(*p,DirectX::WIC_FLAGS_FORCE_RGB,DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG),file.c_str())),"png write");
}
int main(){try{
    std::cout.setf(std::ios::unitbuf);Need(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)),"COM");
    wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto folder=std::filesystem::path(temp)/(L"e999-stream-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(folder);std::filesystem::create_directories(folder);
    struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{folder};
    const unsigned count=24;for(unsigned i=0;i<count;++i)WritePng(folder/("t"+std::to_string(i)+".png"),i+1,1024);
    D3D12Device device;D3D12CommandContext context(device);
    // 1) Baseline: synchronous loads block the caller for the whole decode + mip chain.
    auto start=Clock::now();for(unsigned i=0;i<4;++i)Texture::LoadFromFile(device,context,folder/("t"+std::to_string(i)+".png"),TextureColorSpace::SRGB);const double syncPerTexture=Ms(start)/4;
    // 2) Requests return immediately; Pump uploads within its budget.
    TextureStreamer streamer;start=Clock::now();for(unsigned i=0;i<count;++i)streamer.Request({folder/("t"+std::to_string(i)+".png"),TextureColorSpace::SRGB,0});const double requestMs=Ms(start);
    Need(streamer.Pending()==count,"Requests were not queued");
    double worstPump=0;unsigned arrived=0;auto streamStart=Clock::now();
    while(arrived<count){auto pump=Clock::now();arrived+=streamer.Pump(device,context,2.0);worstPump=std::max(worstPump,Ms(pump));Need(Ms(streamStart)<120000,"Streaming did not finish");}
    std::cout<<"sync load "<<syncPerTexture<<" ms/texture; "<<count<<" requests "<<requestMs<<" ms; worst Pump "<<worstPump<<" ms; streamed in "<<Ms(streamStart)<<" ms\n";
    Need(requestMs<20,"Requesting textures blocked the render thread");
    // A Pump call stops after the budget; one texture upload can overrun it, decoding never does.
    Need(worstPump<syncPerTexture,"Pump performed decode work on the render thread");
    Need(streamer.Resident()==count&&streamer.Pending()==0,"Streamed set incomplete");
    Material material;material.textureRequests[0]={folder/"t0.png",TextureColorSpace::SRGB,0};Need(streamer.Apply(material)&&material.albedoTexture==streamer.Find(material.textureRequests[0]),"Apply did not fill the slot");
    // 3) ModelLoader: streamed slots start empty; alpha-tested albedo is loaded at once.
    ModelAsset asset;AssetMesh mesh;mesh.name="quad";for(auto p:std::vector<std::array<float,3>>{{-1,0,-1},{1,0,-1},{1,0,1},{-1,0,1}}){AssetVertex v;v.position=p;v.uv={(p[0]+1)/2,(p[2]+1)/2};mesh.vertices.push_back(v);}mesh.indices={0,2,1,0,3,2};asset.meshes.push_back(mesh);
    AssetMaterial streamed;streamed.name="streamed";streamed.albedoTexture="fresh0.png";streamed.normalTexture="fresh1.png";AssetMaterial masked;masked.name="masked";masked.albedoTexture="fresh2.png";masked.alphaMasked=true;masked.alphaCutoff=.5f;asset.materials={streamed,masked};
    AssetObject a;a.name="a";a.material=0;AssetObject b;b.name="b";b.material=1;asset.objects={a,b};
    for(unsigned i=0;i<3;++i)WritePng(folder/("fresh"+std::to_string(i)+".png"),40+i,256);E999File::Save(folder/"model.E999",asset);
    TextureStreamer modelStreamer;auto scene=ModelLoader::Load(device,context,folder/"model.E999",&modelStreamer);
    auto first=scene.GetObjects()[0].material,second=scene.GetObjects()[1].material;
    Need(!first.albedoTexture&&!first.normalTexture&&first.textureRequests[0].path==folder/"fresh0.png"&&first.textureRequests[1].colorSpace==TextureColorSpace::Linear,"Streamed model slots were filled synchronously");
    Need(second.albedoTexture&&second.textureRequests[0].alphaCutoff==.5f,"Alpha-tested albedo was not loaded synchronously");
    modelStreamer.Flush(device,context);Need(modelStreamer.Apply(first)&&first.albedoTexture&&first.normalTexture&&first.normalTexture->GetViewFormat()!=first.albedoTexture->GetViewFormat(),"Model textures did not arrive with their colour spaces");
    // 4) A missing file fails on Pump with its path; Clear drops queued and resident work.
    modelStreamer.Request({folder/"missing.png",TextureColorSpace::SRGB,0});bool failed=false;
    try{modelStreamer.Flush(device,context);}catch(const std::runtime_error& e){failed=std::string(e.what()).find("missing.png")!=std::string::npos;}Need(failed,"Missing streamed texture did not report its path");
    for(unsigned i=0;i<count;++i)modelStreamer.Request({folder/("t"+std::to_string(i)+".png"),TextureColorSpace::Linear,0});modelStreamer.Clear();modelStreamer.Flush(device,context);
    Need(modelStreamer.Resident()==0&&modelStreamer.Pending()==0,"Clear kept stale textures");
    context.WaitForGpu();std::cout<<"Texture streaming request/pump budget, model slots, alpha sync path, failure path and clear passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
