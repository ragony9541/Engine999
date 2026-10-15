// Particles (B-3): PhysX GPU PBD fluid/granular particles collide with the scene, expire,
// clear and recycle slots; the CPU fallback lands on the floor; RT renders live particles
// only (free particles are NaN, inactive in the rebuilt BLAS) under the debug layer.
#include "Engine/physics/PhysicsWorld.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/ParticleMesh.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Particle test D3D12 operation failed");}
static AuthoringSession Floor(){AuthoringSession s;s.playing=true;AuthoringObject floor;floor.id=1;floor.position={0,-.5f,0};floor.scale={20,1,20};floor.body=BodyType::Static;s.objects.push_back(floor);return s;}
static ParticleSystemSettings System(const char* name,bool fluid,float lifetime,unsigned capacity=4096){ParticleSystemSettings s;s.name=name;s.fluid=fluid;s.lifetime=lifetime;s.capacity=capacity;s.radius=.05f;return s;}
static void Run(PhysicsWorld& world,AuthoringSession& session,double seconds){for(double t=0;t<seconds;t+=1.0/60)world.Step(session,1.0/60);}
struct Stats{unsigned alive=0;float minY=1e9f,maxY=-1e9f,maxRadial=0;};
static Stats Measure(const ParticleCloud& cloud){Stats s;for(auto& p:cloud.positions){if(p.w<.5f)continue;++s.alive;s.minY=std::min(s.minY,p.y);s.maxY=std::max(s.maxY,p.y);s.maxRadial=std::max(s.maxRadial,std::sqrt(p.x*p.x+p.z*p.z));}Need(s.alive==cloud.alive,"Cloud alive count mismatch");return s;}
static float Energy(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));double sum=0;
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);for(UINT x=0;x<desc.Width;++x){float r=PackedVector::XMConvertHalfToFloat(row[x*4]);Need(std::isfinite(r)&&r>=0,"Invalid radiance with particles");sum+=r;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return float(sum/(double(desc.Width)*desc.Height));
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    // CPU fallback: ballistic particles land on the floor (ray-cast collisions).
    {PhysicsWorld world;world.SetBackend(PhysicsWorld::Backend::CpuOnly);auto session=Floor();session.particleSystems["dust"]=System("dust",false,60);session.particleEmits.push_back({"dust",{0,1,0},{0,0,0},500,.2f});Run(world,session,2.0);
     auto s=Measure(*session.particles.at("dust"));std::cout<<"CPU fallback: alive "<<s.alive<<" y "<<s.minY<<".."<<s.maxY<<'\n';Need(s.alive==500&&s.minY>-.02f&&s.maxY<.2f,"CPU particles did not land on the floor");}
    // GPU PBD.
    PhysicsWorld world;world.SetBackend(PhysicsWorld::Backend::GpuOnly);auto session=Floor();
    session.particleSystems["water"]=System("water",true,60);session.particleSystems["sparks"]=System("sparks",false,.5f,256);
    session.particleEmits.push_back({"water",{0,1,0},{0,0,0},1000,.2f});
    try{Run(world,session,1.0/60);}catch(const std::exception& e){std::cout<<"GPU physics unavailable: "<<e.what()<<'\n';return 77;}
    Need(world.UsesGpu(),"GPU backend did not use the GPU");Run(world,session,2.5);
    auto& water=*session.particles.at("water");auto s=Measure(water);
    std::cout<<"GPU PBD water: alive "<<s.alive<<" y "<<s.minY<<".."<<s.maxY<<" radial spread "<<s.maxRadial<<'\n';
    Need(s.alive==1000,"Fluid particles were lost");Need(s.minY>-.03f,"Fluid fell through the floor");Need(s.maxY<.6f,"Fluid did not fall");Need(s.maxRadial>.35f,"Fluid did not spread over the floor");
    // Lifetime, clear and slot recycling.
    session.particleEmits.push_back({"sparks",{0,2,0},{0,3,0},200,.5f});Run(world,session,.1);Need(Measure(*session.particles.at("sparks")).alive==200,"Sparks did not spawn");
    Run(world,session,.8);Need(Measure(*session.particles.at("sparks")).alive==0,"Expired sparks are still alive");
    session.particleEmits.push_back({"sparks",{0,2,0},{0,0,0},600,.5f});Run(world,session,.05);Need(Measure(*session.particles.at("sparks")).alive==256,"Ring buffer did not cap at capacity");
    session.particleClears.push_back("sparks");Run(world,session,.05);Need(Measure(*session.particles.at("sparks")).alive==0,"Clear left particles alive");
    // RT: live particles are drawn, free particles (NaN) are not.
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    auto cloud=std::make_shared<ParticleCloud>(water);cloud->settings.color={1,.5f,.1f};cloud->settings.emissive=8;
    Scene scene;{SceneObject floor;floor.mesh=cube;floor.material.baseColor={.05f,.05f,.05f,1};floor.transform.position={0,-.5f,0};floor.transform.scale={6,1,6};scene.Add(floor);}
    {SceneObject particles;particles.mesh=CreateParticleMesh(device,context,cloud->settings.capacity);particles.particles=cloud;particles.material.baseColor={1,.5f,.1f,1};particles.material.emissiveColor={8,4,.8f};particles.material.doubleSided=true;scene.Add(particles);}
    D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,2,false);
    XMFLOAT3 eye{0,1.2f,-2};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.9f,1,.05f,100));
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    renderer.Prepare(device,context,scene);float lit=0;for(unsigned i=0;i<8;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);lit+=Energy(device,context,renderer);}lit/=8;
    for(auto& p:cloud->positions)p.w=0;cloud->alive=0;++cloud->revision;float empty=0;for(unsigned i=0;i<8;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);empty+=Energy(device,context,renderer);}empty/=8;
    std::cout<<"RT mean radiance with 1000 glowing particles "<<lit<<", all free "<<empty<<'\n';Need(lit>empty*1.5f+.01f,"Live particles were not rendered");Need(empty<.05f,"Free particles were rendered");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"PhysX GPU PBD fluid/granular particles, lifetime/clear/recycling, CPU fallback and RT particle BLAS "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
