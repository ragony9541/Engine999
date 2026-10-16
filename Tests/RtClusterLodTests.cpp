// RT cluster LOD (C-8, RTX Mega Geometry). A 32768-triangle wavy terrain is drawn as two
// instances; with MegaGeometry each instance gets its own screen-error cut and BLAS. Near:
// full detail and the same image as full resolution (error 0). Far: a much smaller cut. Moving
// the camera re-cuts and rebuilds without Prepare, and the image stays valid.
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12MegaGeometry.h"
#include "Engine/renderer/resources/Mesh.h"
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
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Cluster LOD test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static float Mean(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer,unsigned* covered=nullptr){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));double sum=0;unsigned lit=0;
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);for(UINT x=0;x<desc.Width;++x){float g=PackedVector::XMConvertHalfToFloat(row[x*4+1]);Need(std::isfinite(g)&&g>=0,"Invalid radiance with cluster LOD");sum+=g;lit+=g>.15f;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);if(covered)*covered=lit;return float(sum/(double(desc.Width)*desc.Height));
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1||!D3D12MegaGeometry::Supported(device.GetDevice()))return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    // 129x129 vertices, 32768 triangles over 16 x 16 m.
    auto vertices=std::make_shared<std::vector<MeshVertex>>();auto indices=std::make_shared<std::vector<std::uint32_t>>();const unsigned side=129;
    for(unsigned z=0;z<side;++z)for(unsigned x=0;x<side;++x){MeshVertex v{};const float px=x*.125f-8,pz=z*.125f-8;v.position[0]=px;v.position[1]=.35f*std::sin(px*1.3f)*std::cos(pz*1.1f);v.position[2]=pz;for(int c=0;c<4;++c)v.color[c]=1;
        const float dx=.35f*1.3f*std::cos(px*1.3f)*std::cos(pz*1.1f),dz=-.35f*1.1f*std::sin(px*1.3f)*std::sin(pz*1.1f),l=std::sqrt(dx*dx+1+dz*dz);v.normal[0]=-dx/l;v.normal[1]=1/l;v.normal[2]=-dz/l;v.uv[0]=x/float(side-1);v.uv[1]=z/float(side-1);vertices->push_back(v);}
    for(unsigned z=0;z+1<side;++z)for(unsigned x=0;x+1<side;++x){std::uint32_t a=z*side+x,b=a+1,c=a+side,d=c+1;indices->insert(indices->end(),{a,c,d,a,d,b});}
    auto mesh=std::make_shared<Mesh>(device,context,*vertices,*indices);mesh->SetSourceData(vertices,indices);const UINT full=UINT(indices->size()/3);
    Scene scene;for(float z:{0.f,400.f}){SceneObject o;o.mesh=mesh;o.material.baseColor={.8f,.8f,.8f,1};o.material.roughness=.8f;o.transform.position={0,0,z};scene.Add(o);}
    Light light;light.position={0,6,-4};light.range=40;light.intensity=120;scene.AddLight(light);
    D3D12RtRenderer renderer(device);renderer.Resize(96,96);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,2,false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=96;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    auto view=[&](XMFLOAT3 eye,XMFLOAT3 at){XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMLoadFloat3(&at),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.9f,1,.05f,2000));return vp;};
    const unsigned frames=quick?6:3;auto render=[&](XMFLOAT3 eye,XMFLOAT3 at,unsigned* covered=nullptr){auto vp=view(eye,at);float sum=0;for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);sum+=Mean(device,context,renderer,covered);}return sum/frames;};
    // Full resolution reference (error 0), then LOD at 1 pixel from the same near view.
    renderer.SetMegaGeometryEnabled(context,true);renderer.SetMegaGeometryError(0);renderer.Prepare(device,context,scene);Need(renderer.LodInstances()==0,"Error 0 still built LOD instances");
    const XMFLOAT3 nearEye{0,3,-6},nearAt{0,0,0};const float reference=render(nearEye,nearAt);
    renderer.SetMegaGeometryError(1);renderer.Prepare(device,context,scene);unsigned covered=0;const float lod=render(nearEye,nearAt,&covered);const UINT nearTriangles=renderer.LodTriangles();
    std::cout<<"LOD instances "<<renderer.LodInstances()<<", selected triangles "<<nearTriangles<<" of "<<2*full<<", near image "<<lod<<" vs full "<<reference<<", lit pixels "<<covered<<'\n';
    Need(renderer.LodInstances()==2,"Cluster LOD instances were not created");Need(nearTriangles<full&&nearTriangles>256,"Screen-error cuts did not reduce the small render / far instance");
    Need(std::abs(lod-reference)<.03f*reference+.002f,"Near LOD image differs from full resolution");Need(covered>500,"Terrain was not visible with cluster LOD");
    // Move far away: both instances coarsen; rebuilds happen without Prepare.
    const auto rebuilds=renderer.LodRebuilds();const float farImage=render({0,60,-500},{0,0,0});const UINT farTriangles=renderer.LodTriangles();
    std::cout<<"far view selected triangles "<<farTriangles<<", rebuilds "<<renderer.LodRebuilds()-rebuilds<<", image "<<farImage<<'\n';
    Need(farTriangles<nearTriangles/4,"Far view did not coarsen the cuts");Need(renderer.LodRebuilds()>rebuilds,"Moving the camera did not rebuild LOD BLAS");Need(!renderer.NeedsPrepare(scene),"LOD change required Prepare");
    // Return near: detail comes back.
    render(nearEye,nearAt);Need(renderer.LodTriangles()>=nearTriangles*9/10,"Near detail did not come back");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"RT cluster LOD: per-instance cuts, near image parity, far coarsening, runtime rebuilds "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
