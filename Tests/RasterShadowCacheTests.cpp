// Raster shadow / culling optimisations: spatial triangle order keeps every triangle and gives compact
// clusters, cluster frustum tests, depth-only sun shadows still darken the floor under a blocker,
// cascades are reused while camera and casters are still and re-rendered when a caster moves
// (debug layer on).
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Raster shadow cache test D3D12 operation failed");}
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
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    // A 20x20 m floor of 160x160 quads (51200 triangles) in scrambled triangle order.
    constexpr unsigned side=160;std::vector<MeshVertex> vertices;std::vector<std::uint32_t> indices;
    for(unsigned z=0;z<=side;++z)for(unsigned x=0;x<=side;++x){MeshVertex v{};v.position[0]=float(x)/side*20-10;v.position[2]=float(z)/side*20-10;v.normal[1]=1;v.color[0]=v.color[1]=v.color[2]=v.color[3]=1;v.uv[0]=float(x)/side;v.uv[1]=float(z)/side;vertices.push_back(v);}
    std::vector<std::array<std::uint32_t,3>> triangles;
    for(unsigned z=0;z<side;++z)for(unsigned x=0;x<side;++x){const unsigned a=z*(side+1)+x,b=a+1,c=a+side+1,d=c+1;triangles.push_back({a,c,b});triangles.push_back({b,c,d});}
    for(size_t i=0;i<triangles.size();++i)std::swap(triangles[i],triangles[(i*7919)%triangles.size()]);
    for(const auto& t:triangles)indices.insert(indices.end(),t.begin(),t.end());
    auto ordered=indices;SpatialTriangleOrder(vertices,ordered);
    {auto key=[](std::vector<std::uint32_t> v){std::vector<std::array<std::uint32_t,3>> t;for(size_t i=0;i<v.size();i+=3)t.push_back({v[i],v[i+1],v[i+2]});std::sort(t.begin(),t.end());return t;};
     Need(key(indices)==key(ordered),"Spatial order changed the triangle set");}
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
    D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto floor=std::make_shared<Mesh>(device,context,vertices,ordered);const auto& clusters=floor->GetClusters();
    Need(clusters.size()==(triangles.size()+Mesh::ClusterTriangles-1)/Mesh::ClusterTriangles,"Large mesh has no clusters");
    // Mean cluster footprint: scrambled order covers the whole 400 m2 floor per cluster.
    auto footprint=[](const Mesh& mesh){double sum=0;for(const auto& c:mesh.GetClusters())sum+=double(c.maximum.x-c.minimum.x)*(c.maximum.z-c.minimum.z);return sum/mesh.GetClusters().size();};
    const Mesh scrambled(device,context,vertices,indices);const double widest=footprint(*floor),unordered=footprint(scrambled);
    Need(widest<unordered*.6,"Spatially ordered clusters are not compact ("+std::to_string(widest)+" vs "+std::to_string(unordered)+" m2)");
    {using namespace DirectX;Camera corner;corner.LookAt({-9,1,-9},{-8,0,-8});const XMFLOAT4X4 cornerClip=corner.GetViewProjection(1);const auto clip=XMLoadFloat4x4(&cornerClip);unsigned seen=0;for(const auto& c:clusters)seen+=floor->IsClusterVisible(c,clip,0)?1:0;
     std::cout<<"clusters "<<clusters.size()<<", mean footprint "<<widest<<" m2 (scrambled "<<unordered<<"), visible from a corner "<<seen<<'\n';Need(seen>0&&seen<clusters.size(),"Cluster frustum test does not cull");}
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    Scene scene;{SceneObject o;o.mesh=floor;o.material.baseColor={.8f,.8f,.8f,1};o.material.roughness=1;scene.Add(o);}
    {SceneObject o;o.mesh=cube;o.transform.position={0,1.5f,0};o.transform.scale={2,.2f,2};o.material.baseColor={.8f,.8f,.8f,1};o.material.roughness=1;scene.Add(o);}
    const UINT size=128;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=size;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;device.GetDevice()->CreateRenderTargetView(target.Get(),&view,rtv);
    D3D12Pipeline pipeline(device,size,size);pipeline.SetTaaEnabled(true);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);pipeline.SetAutoExposureEnabled(false);pipeline.SetSsaoEnabled(true);pipeline.SetGtaoEnabled(true);pipeline.SetSsrEnabled(true);
    pipeline.SetSceneLighting(.05f,1);pipeline.SetSun({0,1,0},{1,1,1});pipeline.SetExposureEV(0);
    Camera camera;camera.LookAt({0,6,-4},{0,0,0});const float clear[4]={0,0,0,1};
    auto render=[&](int frames){for(int f=0;f<frames;++f)context.RenderScene(target.Get(),rtv,clear,pipeline,scene,camera.GetViewProjection(1),camera.GetPosition());context.WaitForGpu();};
    render(1);const auto first=pipeline.GetCascadeRenders();Need(first==4,"First frame did not render the four sun cascades");
    render(8);Need(pipeline.GetCascadeRenders()==first,"Still camera and casters re-rendered cached cascades");
    // Floor under the blocker is shadowed; open floor is lit.
    const auto pixels=Pixels(device,context,target.Get());
    if(const char* dump=std::getenv("E999_TEST_DUMP")){FILE* file=std::fopen(dump,"wb");if(file){std::fprintf(file,"P6 %u %u 255\n",size,size);for(size_t i=0;i<pixels.size();i+=4)std::fwrite(&pixels[i],1,3,file);std::fclose(file);}}
    const DirectX::XMFLOAT4X4 cameraClip=camera.GetViewProjection(1);
    auto luminance=[&](DirectX::XMFLOAT3 world){using namespace DirectX;XMFLOAT4 p;XMStoreFloat4(&p,XMVector4Transform(XMVectorSet(world.x,world.y,world.z,1),XMLoadFloat4x4(&cameraClip)));
        const int x=int((p.x/p.w*.5f+.5f)*size),y=int((-p.y/p.w*.5f+.5f)*size);double sum=0;int n=0;
        for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx){const int px=std::clamp(x+dx,0,int(size)-1),py=std::clamp(y+dy,0,int(size)-1);const auto* c=&pixels[(size_t(py)*size+px)*4];sum+=.2126*c[0]+.7152*c[1]+.0722*c[2];++n;}return sum/n;};
    // Sun straight down: the floor shadow in front of the blocker (z -1..0) is visible from this camera.
    const double shadowed=luminance({0,0,-.6f}),lit=luminance({3.5f,0,-.6f});std::cout<<"floor under blocker "<<shadowed<<", open floor "<<lit<<'\n';
    Need(lit>shadowed*1.6&&lit-shadowed>25,"Depth-only sun shadow does not darken the floor under the blocker");
    // A moved caster invalidates the cascades that see it.
    scene.ObjectAt(1).transform.position.x=1;render(1);Need(pipeline.GetCascadeRenders()>first,"Moving a caster did not re-render cascades");
    const auto moved=pipeline.GetCascadeRenders();render(2);Need(pipeline.GetCascadeRenders()==moved,"Cascades not reused after the move");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Raster shadows: spatial clusters, cluster culling, depth-only sun shadow, cascade cache reuse and invalidation passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
