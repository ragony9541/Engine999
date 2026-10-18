// Experimental RTX Neural Shading in the path tracer: on a device from the Agility 1.721.3-preview
// runtime (debug layer), a lit sphere is rendered with the analytic BRDF and with the learned
// Disney BRDF (PureRtNeural). Checks that the neural variant runs, that its image is finite and
// lit, and that its brightness stays close to the analytic Disney-like BRDF (both model the same
// physical response). Skips (77) when the preview runtime or Developer Mode is unavailable.
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"
#include <d3d12sdklayers.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Neural shading test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
constexpr UINT Size=128;
static std::vector<float> Read(const D3D12Device& device,D3D12CommandContext& context,ID3D12Resource* image){
 context.WaitForGpu();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
 context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
  D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
 void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));std::vector<float> rgb(size_t(Size)*Size*3);
 for(UINT y=0;y<Size;++y){auto* row=static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch;for(UINT x=0;x<Size;++x)for(int c=0;c<3;++c)rgb[(size_t(y)*Size+x)*3+c]=row[x*4+c]/255.f;}
 D3D12_RANGE none{0,0};readback->Unmap(0,&none);return rgb;
}
static std::shared_ptr<Mesh> Sphere(D3D12Device& device,D3D12CommandContext& context){
 const unsigned segments=48,rings=24;std::vector<MeshVertex> v;std::vector<std::uint32_t> i;
 for(unsigned r=0;r<=rings;++r)for(unsigned s=0;s<=segments;++s){const float theta=3.14159265f*r/rings,phi=2*3.14159265f*s/segments;MeshVertex m{};
  const float x=std::sin(theta)*std::cos(phi),y=std::cos(theta),z=std::sin(theta)*std::sin(phi);m.position[0]=.5f*x;m.position[1]=.5f*y;m.position[2]=.5f*z;m.normal[0]=x;m.normal[1]=y;m.normal[2]=z;for(float& c:m.color)c=1;m.uv[0]=float(s)/segments;m.uv[1]=float(r)/rings;v.push_back(m);}
 for(unsigned r=0;r<rings;++r)for(unsigned s=0;s<segments;++s){const std::uint32_t a=r*(segments+1)+s,b=a+1,c=a+segments+1,d=c+1;i.insert(i.end(),{a,b,c,b,d,c});}
 return std::make_shared<Mesh>(device,context,v,i);
}
int main(){try{
 std::cout.setf(std::ios::unitbuf);
 D3D12Device device(false,true,true);
 if(!device.NeuralPreview()){std::cout<<"RTX Neural Shading skipped: "<<device.NeuralMessage()<<'\n';return 77;}
 Need(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1,"DXR 1.1 required");
 ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
 Scene scene;{SceneObject o;o.mesh=Sphere(device,context);o.material.baseColor={.7f,.45f,.3f,1};o.material.roughness=.45f;o.material.metallic=0;scene.Add(o);}
 {Light l;l.position={-1.2f,1.2f,-1.5f};l.range=20;l.intensity=12;l.castsShadow=false;scene.AddLight(l);}
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=Size;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
 ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 Camera camera;camera.LookAt({0,0,-1.8f},{0,0,0});
 D3D12RtRenderer renderer(device);renderer.Resize(Size,Size);renderer.SetPathOptions(false,1,false);renderer.Prepare(device,context,scene);
 auto image=[&](bool neural){renderer.SetNeuralShading(context,neural);renderer.SetAccumulationEnabled(false);renderer.SetAccumulationEnabled(true);
  for(int f=0;f<32;++f)context.RenderRt(target.Get(),renderer,scene,camera.GetViewProjection(1),camera.GetPosition(),false);return Read(device,context,target.Get());};
 const auto analytic=image(false),learned=image(true);
 Need(renderer.NeuralDispatchCount()>0,"PureRtNeural did not run");
 double a=0,b=0,difference=0;unsigned lit=0,invalid=0;
 for(size_t p=0;p<size_t(Size)*Size;++p){double la=0,lb=0;for(int c=0;c<3;++c){la+=analytic[p*3+c];lb+=learned[p*3+c];if(!std::isfinite(learned[p*3+c]))++invalid;}a+=la;b+=lb;difference+=std::fabs(la-lb);lit+=lb>.15;}
 const double ratio=b/std::max(a,1e-6),relative=difference/std::max(a,1e-6);
 std::cout<<"analytic mean "<<a/(Size*Size*3)<<", learned mean "<<b/(Size*Size*3)<<", brightness ratio "<<ratio<<", mean absolute difference "<<relative*100<<"%, lit pixels "<<lit<<'\n';
 Need(invalid==0,"Learned BRDF produced non-finite pixels");
 Need(lit>500,"Learned BRDF image is dark");
 Need(ratio>.6&&ratio<1.6,"Learned BRDF brightness is far from the analytic BRDF");
 renderer.SetNeuralShading(context,false);context.WaitForGpu();
 for(UINT64 k=0;k<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++k){SIZE_T bytes=0;messages->GetMessage(k,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(k,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"RTX Neural Shading (learned Disney BRDF, cooperative vectors, Agility 1.721.3-preview, debug layer) passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
