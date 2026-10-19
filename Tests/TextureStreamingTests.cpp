// Texture streaming (A-5): requests never block the render thread, Pump honours its budget,
// ModelLoader leaves streamed slots empty but loads alpha-tested albedo synchronously,
// Apply fills arrivals, failures name the file and Clear drops stale work.
#include "Engine/assets/E999File.h"
#include "Engine/assets/ModelLoader.h"
#include "Engine/authoring/AuthoredScene.h"
#include "Engine/renderer/resources/Mesh.h"
#include <thread>
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include <d3d12sdklayers.h>
#include <cmath>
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
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;Need(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"debug layer");debug->EnableDebugLayer();
    D3D12Device device;D3D12CommandContext context(device);Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;Need(SUCCEEDED(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages))),"info queue");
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
    // Copy-queue textures stay in COMMON: alpha readback and compute/RT reads must still work.
    auto alpha=material.albedoTexture->ReadBaseAlpha(device,context);Need(alpha.size()==1024u*1024u&&std::abs(alpha[5]-(128+5)/255.f)<.01f,"Streamed texture alpha readback");
    material.albedoTexture->EnableComputeRead(context);
    if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){
        auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
        Scene scene;SceneObject object;object.mesh=cube;object.material=material;scene.Add(object);Light light;light.position={0,0,-2.5f};light.range=20;light.intensity=20;scene.AddLight(light);
        D3D12RtRenderer renderer(device);renderer.Resize(32,32);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(false,1,false);
        DirectX::XMFLOAT3 eye{0,0,-3};DirectX::XMFLOAT4X4 vp;DirectX::XMStoreFloat4x4(&vp,DirectX::XMMatrixLookAtLH(DirectX::XMLoadFloat3(&eye),DirectX::XMVectorZero(),DirectX::XMVectorSet(0,1,0,0))*DirectX::XMMatrixPerspectiveFovLH(.7f,1,.1f,100));
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=32;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        Microsoft::WRL::ComPtr<ID3D12Resource> target;Need(SUCCEEDED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target))),"target");
        renderer.Prepare(device,context,scene);for(unsigned i=0;i<4;++i)context.RenderRt(target.Get(),renderer,scene,vp,eye,false);context.WaitForGpu();
    }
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
    // 5) A model added after the first scene build is read on a worker: the scene keeps rendering
    //    without it (no hitch), then the next Update after the read adds its meshes.
    {std::filesystem::create_directories(folder/"Assets");E999File::Save(folder/"Assets/model.E999",asset);for(unsigned i=0;i<3;++i)std::filesystem::copy_file(folder/("fresh"+std::to_string(i)+".png"),folder/"Assets"/("fresh"+std::to_string(i)+".png"));
     auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
     AuthoringSession session;session.assetRoot=folder;AuthoringObject box;box.id=1;session.objects.push_back(box);AuthoredScene authored;
     authored.Update(device,context,session,cube,cube);Need(authored.Get().GetObjects().size()==1,"First authored build failed");
     AuthoringObject model;model.id=2;model.primitive=2;model.model="Assets/model.E999";session.objects.push_back(model);++session.structure;++session.revision;
     const auto begin=std::chrono::steady_clock::now();authored.Update(device,context,session,cube,cube);const double addMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
     Need(authored.Get().GetObjects().size()==1&&authored.PendingModels()==1,"New model was loaded synchronously");
     for(int i=0;i<2000&&authored.PendingModels();++i){std::this_thread::sleep_for(std::chrono::milliseconds(5));authored.Update(device,context,session,cube,cube);}
     authored.Update(device,context,session,cube,cube);Need(authored.PendingModels()==0&&authored.Get().GetObjects().size()==3,"Asynchronously read model did not join the scene");
     std::cout<<"async model: add frame "<<addMs<<" ms, joined with "<<authored.Get().GetObjects().size()<<" objects\n";}
    // Video-memory pressure: near the budget a 1024 texture arrives at 512 (one fewer mip), far below it in full.
    {const auto memory=device.QueryVideoMemory();Need(memory.budget>0&&memory.usage>0&&memory.usage<memory.budget,"Video memory budget query failed");
     const TextureRequest request{folder/"t5.png",TextureColorSpace::SRGB,0};
     for(const float pressure:{.5f,.9f,.99f}){TextureStreamer pressured(1);pressured.SetPressureOverride(pressure);pressured.Request(request);pressured.Flush(device,context);auto texture=pressured.Find(request);Need(bool(texture),"Pressured texture missing");
      const auto width=texture->GetResource()->GetDesc().Width;const UINT64 expected=pressure>.95f?512:pressure>.85f?512:1024;Need(width==expected&&pressured.Reduced()==(pressure>.85f?1u:0u),"Video-memory pressure did not reduce the texture as expected");}
     std::cout<<"video memory "<<(memory.usage>>20)<<" / "<<(memory.budget>>20)<<" MiB; pressure 0.9 / 0.99 streamed 1024 -> 512\n";
     // Sustained pressure re-streams a resident texture one mip smaller; relief brings it back.
     TextureStreamer adaptive(1);adaptive.SetPressureOverride(.5f);const TextureRequest big{folder/"t6.png",TextureColorSpace::SRGB,0};adaptive.Request(big);adaptive.Flush(device,context);
     Material material;material.textureRequests[0]=big;Need(adaptive.Apply(material)&&material.albedoTexture->GetResource()->GetDesc().Width==1024,"Adaptive texture did not arrive at full size");
     auto settle=[&](float pressure){adaptive.SetPressureOverride(pressure);for(int i=0;i<40;++i)adaptive.Pump(device,context,1e9);adaptive.Flush(device,context);for(int i=0;i<8;++i)adaptive.Pump(device,context,1e9);};
     settle(.99f);Need(adaptive.Downgrades()==1&&adaptive.Reduced()==1&&adaptive.Apply(material)&&material.albedoTexture->GetResource()->GetDesc().Width==512,"Sustained pressure did not downgrade the resident texture");
     settle(.5f);Need(adaptive.Upgrades()==1&&adaptive.Reduced()==0&&adaptive.Apply(material)&&material.albedoTexture->GetResource()->GetDesc().Width==1024,"Relief did not restore the texture");
     std::cout<<"resident texture 1024 -> 512 under sustained pressure, back to 1024 after relief\n";}
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());messages->GetMessage(i,message,&size);if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Texture streaming request/pump budget, model slots, alpha sync path, failure path and clear passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
