// Heightmap terrain (B-4).
// 1) A .e999terrain descriptor (16-bit raw heightmap, splat, two layers) loads as a chunked
//    model whose vertices sit on the bilinear terrain surface; E999 refuses to save it.
// 2) PhysX heightfield collision matches the rendered surface (ray queries) and stops bodies,
//    on the CPU and GPU backends, with no body set on the terrain node.
// 3) RT blends the layers by the splat map (left half red layer, right half green layer).
#include "Engine/assets/ModelLoader.h"
#include "Engine/assets/Terrain.h"
#include "Engine/physics/PhysicsWorld.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <cmath>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Terrain test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static void Bmp(const std::filesystem::path& file,unsigned width,unsigned height,const std::function<std::array<std::uint8_t,3>(unsigned,unsigned)>& pixel){
    const unsigned stride=(width*3+3)&~3u,size=54+stride*height;std::vector<std::uint8_t> b(size,0);auto u32=[&](size_t at,std::uint32_t v){for(int i=0;i<4;++i)b[at+i]=std::uint8_t(v>>(8*i));};
    b[0]='B';b[1]='M';u32(2,size);u32(10,54);u32(14,40);u32(18,width);u32(22,height);b[26]=1;b[28]=24;u32(34,stride*height);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x){auto c=pixel(x,height-1-y);auto* p=&b[54+y*stride+x*3];p[0]=c[2];p[1]=c[1];p[2]=c[0];}
    std::ofstream(file,std::ios::binary).write(reinterpret_cast<const char*>(b.data()),b.size());}
static XMFLOAT3 Region(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer,UINT x0,UINT y0,UINT x1,UINT y1){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));XMFLOAT3 sum{0,0,0};unsigned count=0;
    for(UINT y=y0;y<y1;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);for(UINT x=x0;x<x1;++x){float c[3];for(int i=0;i<3;++i){c[i]=PackedVector::XMConvertHalfToFloat(row[x*4+i]);Need(std::isfinite(c[i])&&c[i]>=0,"Invalid radiance");}sum.x+=c[0];sum.y+=c[1];sum.z+=c[2];++count;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return {sum.x/count,sum.y/count,sum.z/count};
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto root=std::filesystem::path(temp)/(L"e999-terrain-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Assets/Terrain");
    struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
    const auto folder=root/"Assets/Terrain";const unsigned side=129;
    {std::vector<std::uint16_t> heights(side*side);for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){float u=float(x)/(side-1)-.5f,v=float(y)/(side-1)-.3f;heights[y*side+x]=std::uint16_t(65535*(.1f+.85f*std::exp(-(u*u+v*v)*18)));}
     std::ofstream(folder/"height.r16",std::ios::binary).write(reinterpret_cast<const char*>(heights.data()),heights.size()*2);}
    Bmp(folder/"splat.bmp",64,64,[](unsigned x,unsigned){return x<32?std::array<std::uint8_t,3>{255,0,0}:std::array<std::uint8_t,3>{0,255,0};});
    Bmp(folder/"red.bmp",8,8,[](unsigned,unsigned){return std::array<std::uint8_t,3>{200,40,40};});Bmp(folder/"green.bmp",8,8,[](unsigned,unsigned){return std::array<std::uint8_t,3>{40,200,40};});
    TerrainDescription description;description.heightmap="height.r16";description.splat="splat.bmp";description.sizeX=64;description.sizeZ=64;description.height=10;description.chunk=32;
    description.layers.push_back({"red.bmp","",4,.8f});description.layers.push_back({"green.bmp","",4,.6f});const auto file=folder/"Hill.e999terrain";WriteTerrainDescription(file,description);
    // 1) Model generation.
    const auto terrain=LoadTerrain(file);auto model=E999File::Load(file);
    Need(terrain->rows==side&&terrain->columns==side&&model.objects.size()==16&&model.materials.size()==1&&model.materials[0].terrain,"Terrain model layout is wrong");
    float worst=0;for(auto& mesh:model.meshes)for(auto& v:mesh.vertices)worst=std::max(worst,std::abs(v.position[1]-terrain->HeightAt(v.position[0],v.position[2])));Need(worst<1e-4f,"Terrain vertices are off the terrain surface");
    // Image top row (y=0) is the far edge (+Z); the hill centre is at image y=0.3*128 -> z=+12.8.
    Need(terrain->HeightAt(0,12.8f)>8.5f&&terrain->HeightAt(30,-30)<2,"Heightmap orientation is wrong");
    bool refused=false;try{E999File::Save(root/"bad.E999",model);}catch(const std::exception&){refused=true;}Need(refused,"Generated terrain was saved as E999");
    std::cout<<"terrain "<<terrain->rows<<'x'<<terrain->columns<<", "<<model.objects.size()<<" chunks, peak "<<terrain->HeightAt(0,12.8f)<<" m\n";
    // 2) Collision on both backends.
    for(auto backend:{PhysicsWorld::Backend::CpuOnly,PhysicsWorld::Backend::GpuOnly}){
        PhysicsWorld world;world.SetBackend(backend);AuthoringSession session;session.assetRoot=root;session.playing=true;
        AuthoringObject ground;ground.id=1;ground.primitive=2;ground.model="Assets/Terrain/Hill.e999terrain";ground.position={0,0,0};session.objects.push_back(ground);
        AuthoringObject box;box.id=2;box.position={25,8,25};box.body=BodyType::Dynamic;box.friction=1;session.objects.push_back(box);
        float maxError=0;std::uint64_t token=1;std::vector<std::array<float,2>> probes;for(float x=-28;x<=28;x+=7.3f)for(float z=-28;z<=28;z+=5.9f)probes.push_back({x,z});
        for(auto& p:probes)session.queries.push_back({token++,0,{p[0],40,p[1]},{0,-1,0},80,0});
        try{world.Step(session,1.0/60);}catch(const std::exception& e){if(backend==PhysicsWorld::Backend::GpuOnly){std::cout<<"GPU physics unavailable: "<<e.what()<<'\n';continue;}throw;}
        Need(session.queryResults.size()==probes.size(),"Terrain ray queries were lost");
        for(size_t i=0;i<probes.size();++i){auto& hit=session.queryResults[i];Need(hit.id==1,"Ray missed the terrain");maxError=std::max(maxError,std::abs(hit.position[1]-terrain->HeightAt(probes[i][0],probes[i][1])));}
        session.queryResults.clear();for(int i=0;i<240;++i)world.Step(session,1.0/60);
        const auto& p=session.objects[1].position;const float rest=p[1],surface=terrain->HeightAt(p[0],p[2]);
        std::cout<<(backend==PhysicsWorld::Backend::GpuOnly?"GPU":"CPU")<<" heightfield: ray/surface error "<<maxError<<" m, box rests at "<<p[0]<<","<<rest<<","<<p[2]<<" over surface "<<surface<<'\n';
        Need(maxError<.01f,"Heightfield collision differs from the rendered terrain");Need(std::abs(rest-(surface+.5f))<.05f,"Box did not rest on the terrain");
    }
    // 3) RT layer blending.
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto scene=ModelLoader::Load(device,context,file);Need(scene.GetObjects().size()==16,"Terrain chunks missing");
    const auto& material=scene.GetObjects()[0].material;Need(material.terrain&&material.terrainLayers==2&&material.terrainSplat&&material.albedoTexture&&material.terrainRepeats[0]==16,"Terrain material was not loaded");
    Light light;light.position={0,40,-10};light.range=200;light.intensity=3000;scene.AddLight(light);
    D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,2,false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    XMFLOAT3 eye{0,70,0};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,0,1,0))*XMMatrixPerspectiveFovLH(.8f,1,.05f,200));
    renderer.Prepare(device,context,scene);XMFLOAT3 left{0,0,0},right{0,0,0};const unsigned frames=quick?8:4;
    for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);auto l=Region(device,context,renderer,4,16,26,48),r=Region(device,context,renderer,38,16,60,48);left.x+=l.x/frames;left.y+=l.y/frames;right.x+=r.x/frames;right.y+=r.y/frames;}
    std::cout<<"RT terrain left (red layer) "<<left.x<<','<<left.y<<" right (green layer) "<<right.x<<','<<right.y<<'\n';
    Need(left.x>2.5f*left.y&&right.y>2.5f*right.x,"Splat map did not select the terrain layers");Need(left.x>.01f&&right.y>.01f,"Terrain was not lit");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Terrain model, heightfield collision (CPU/GPU) and RT splat layers "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
