// Material graph in a scene (B-5): a cube node that references the starter brick graph gets the
// baked albedo / normal / roughness / height textures (roughness factor 1) and both Raster and RT draw the brick pattern (much more contrast than the same
// cube without the graph). Editing the file and bumping assets re-bakes.
#include "Engine/assets/MaterialGraph.h"
#include "Engine/authoring/AuthoredScene.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/Camera.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <windows.h>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Material graph scene test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
// Green channel of a readback (RGBA8 or RGBA16F) over the central square.
static std::vector<float> Green(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* image,D3D12_RESOURCE_STATES state){
 context.WaitForGpu();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,state,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));std::vector<float> values;const bool half=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
 for(UINT y=UINT(desc.Height*3/8);y<desc.Height*5/8;++y){auto* row=static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch;for(UINT x=UINT(desc.Width*3/8);x<desc.Width*5/8;++x)values.push_back(half?PackedVector::XMConvertHalfToFloat(reinterpret_cast<const PackedVector::HALF*>(row)[x*4+1]):row[x*4+1]/255.f);}
 D3D12_RANGE none{0,0};readback->Unmap(0,&none);return values;
}
static float Contrast(const std::vector<float>& v){double mean=0;for(float x:v)mean+=x;mean/=v.size();double var=0;for(float x:v)var+=(x-mean)*(x-mean);return float(std::sqrt(var/v.size())/std::max(mean,1e-4));}
int main(){try{
 std::cout.setf(std::ios::unitbuf);
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
 D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
 wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);const auto root=std::filesystem::path(executable).parent_path()/"tests"/"material-graph-scene";std::filesystem::create_directories(root/"Assets"/"Materials");
 const auto file=root/"Assets"/"Materials"/"Bricks.e999matgraph";auto graph=MaterialGraph::Starter();graph.size=256;graph.Save(file);
 auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
 AuthoringSession session;session.assetRoot=root;session.defaultLights=true;AuthoringObject node;node.id=1;node.primitive=0;node.position={0,0,0};node.color={1,1,1};node.roughness=.35f;node.materialGraph="Assets/Materials/Bricks.e999matgraph";session.objects.push_back(node);
 AuthoredScene authored;authored.SetTextureStreaming(false);Need(authored.Update(device,context,session,cube,cube),"Scene did not build");
 auto material=[&]()->const Material&{for(auto& o:authored.Get().GetObjects())if(o.mesh==cube)return o.material;throw std::runtime_error("Cube missing");};
 Need(material().albedoTexture&&material().normalTexture&&material().roughnessTexture&&material().heightTexture&&!material().metallicTexture&&material().roughness==1,"Graph slots / roughness factor not applied");
 // Raster and RT images of the graph cube versus a plain cube.
 const UINT size=128;D3D12Pipeline pipeline(device,size,size);pipeline.SetTaaEnabled(false);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=size;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
 Camera camera;camera.LookAt({0,0,-1.6f},{0,0,0});const float clear[4]={0,0,0,1};
 auto raster=[&](const Scene& scene){for(int frame=0;frame<4;++frame)context.RenderScene(target.Get(),rtv,clear,pipeline,const_cast<Scene&>(scene),camera.GetViewProjection(1),camera.GetPosition());return Contrast(Green(device,context,target.Get(),D3D12_RESOURCE_STATE_COMMON));};
 const float rasterGraph=raster(authored.Get());
 float rtGraph=-1,rtPlain=-1;const bool rt=device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1;std::unique_ptr<D3D12RtRenderer> owned;
 auto traced=[&](const Scene& scene){if(!owned){owned=std::make_unique<D3D12RtRenderer>(device);owned->Resize(size,size);owned->SetAccumulationEnabled(true);owned->SetPathOptions(true,2,false);}auto* renderer=owned.get();const auto m=camera.GetViewProjection(1);auto eye=camera.GetPosition();
  renderer->Prepare(device,context,const_cast<Scene&>(scene));for(int i=0;i<32;++i)context.RenderRt(target.Get(),*renderer,const_cast<Scene&>(scene),m,eye,false);return Contrast(Green(device,context,renderer->RadianceImage(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS));};
 if(rt)rtGraph=traced(authored.Get());
 session.objects[0].materialGraph.clear();session.Changed(true);Need(authored.Update(device,context,session,cube,cube),"Scene did not rebuild without the graph");Need(!material().albedoTexture&&material().roughness==.35f,"Graph textures stayed after removal");
 const float rasterPlain=raster(authored.Get());if(rt)rtPlain=traced(authored.Get());
 std::cout<<"contrast raster graph "<<rasterGraph<<" plain "<<rasterPlain<<"; RT graph "<<rtGraph<<" plain "<<rtPlain<<'\n';
 Need(rasterGraph>rasterPlain*2+.05f,"Raster did not draw the graph pattern");if(rt)Need(rtGraph>rtPlain*2+.05f,"RT did not draw the graph pattern");
 // Editing the graph file + bumping assets re-bakes.
 session.objects[0].materialGraph="Assets/Materials/Bricks.e999matgraph";session.Changed(true);authored.Update(device,context,session,cube,cube);const auto first=material().albedoTexture;
 graph.Node(6)->values["color"]="0.1,0.5,0.1,1";Sleep(20);graph.Save(file);++session.assets;session.Changed(true);authored.Update(device,context,session,cube,cube);Need(material().albedoTexture&&material().albedoTexture!=first,"Saved graph did not re-bake");
 context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"Material graph scene: slots, Raster + RT pattern, removal and re-bake passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
