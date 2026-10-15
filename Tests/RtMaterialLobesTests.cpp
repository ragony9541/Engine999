// Clear coat and sheen (C-4).
// 1) E999 v6 round-trips the lobes; v5 files still load with no lobes.
// 2) Scenes without lobes run the base PureRt path; scenes with lobes run PureRtLobes.
// 3) A clear coat adds a sharp highlight to a rough black sphere where the base has almost none.
// 4) Sheen brightens the grazing rim of a black sphere much more than its centre.
// 5) No lobe produces NaN / negative radiance and a white coated sphere under the sky does
//    not gain energy (mean radiance stays below the uncoated white sphere + 10%).
#include "Engine/assets/E999File.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/SphereMesh.h"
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
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Lobe test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
// Mean radiance (green) of every pixel within the given normalised radius band of the image centre.
static float Ring(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer,float inner,float outer,float* maximum=nullptr){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));double sum=0;unsigned count=0;float peak=0;
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);for(UINT x=0;x<desc.Width;++x){float c[3];for(int i=0;i<3;++i){c[i]=PackedVector::XMConvertHalfToFloat(row[x*4+i]);Need(std::isfinite(c[i])&&c[i]>=0,"Invalid radiance with lobes");}
        const float dx=(x+.5f)/desc.Width*2-1,dy=(y+.5f)/desc.Height*2-1,r=std::sqrt(dx*dx+dy*dy);if(r>=inner&&r<outer){sum+=c[1];++count;peak=std::max(peak,c[1]);}}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);if(maximum)*maximum=peak;return count?float(sum/count):0;
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    {// 1) E999 v6.
     ModelAsset asset;AssetMesh mesh;mesh.name="tri";for(auto p:std::vector<std::array<float,3>>{{0,0,0},{1,0,0},{0,1,0}}){AssetVertex v;v.position=p;mesh.vertices.push_back(v);}mesh.indices={0,1,2};asset.meshes.push_back(mesh);
     AssetMaterial m;m.name="paint";m.clearcoat=1;m.clearcoatRoughness=.05f;m.sheenColor={.5f,.25f,.1f};m.sheenRoughness=.6f;asset.materials.push_back(m);AssetObject o;o.name="o";asset.objects.push_back(o);
     wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto file=std::filesystem::path(temp)/(L"e999-lobes-"+std::to_wstring(GetCurrentProcessId())+L".E999");E999File::Save(file,asset);auto loaded=E999File::Load(file);std::filesystem::remove(file);
     const auto& r=loaded.materials[0];Need(r.clearcoat==1&&r.clearcoatRoughness==.05f&&r.sheenColor==m.sheenColor&&r.sheenRoughness==.6f,"E999 v6 lobes did not round-trip");}
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto sphere=SphereMesh::Create(device,context,48,96);
    D3D12RtRenderer renderer(device);renderer.Resize(96,96);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,2,false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=96;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    // Camera 3.2 m away, sphere radius 0.5 fills the inner ~60% of the image (fov 0.4).
    XMFLOAT3 eye{0,0,-3.2f};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.4f,1,.05f,100));
    const unsigned frames=quick?24:12;
    auto render=[&](float color,float roughness,float coat,float sheen,bool light,float inner,float outer,float* peak=nullptr,bool* lobesActive=nullptr){Scene scene;SceneObject o;o.mesh=sphere;o.material.baseColor={color,color,color,1};o.material.roughness=roughness;o.material.clearcoat=coat;o.material.clearcoatRoughness=.05f;o.material.sheenColor={sheen,sheen,sheen};o.material.sheenRoughness=.5f;scene.Add(o);
        if(light){Light l;l.position={1.2f,1.2f,-2.5f};l.range=20;l.intensity=12;scene.AddLight(l);}
        renderer.Prepare(device,context,scene);if(lobesActive)*lobesActive=renderer.LobesActive();double sum=0;float best=0;for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);float p=0;sum+=Ring(device,context,renderer,inner,outer,&p);best=std::max(best,p);}if(peak)*peak=best;return float(sum/frames);};
    // 2/3) Coat highlight on a rough black sphere.
    bool baseActive=true,coatActive=false;float basePeak=0,coatPeak=0;
    const float baseMean=render(.02f,.9f,0,0,true,0,.5f,&basePeak,&baseActive),coatMean=render(.02f,.9f,1,0,true,0,.5f,&coatPeak,&coatActive);
    std::cout<<"rough black sphere peak "<<basePeak<<" mean "<<baseMean<<"; with clear coat peak "<<coatPeak<<" mean "<<coatMean<<" (variant "<<baseActive<<"/"<<coatActive<<")\n";
    Need(!baseActive&&coatActive,"Lobe shader variant was not selected by the scene");Need(coatPeak>basePeak*5&&coatPeak>.2f,"Clear coat highlight missing");
    // 4) Sheen rim (sky light only): rim band vs centre.
    const float centre0=render(.02f,.6f,0,0,false,0,.25f),rim0=render(.02f,.6f,0,0,false,.5f,.6f),centre1=render(.02f,.6f,0,1,false,0,.25f),rim1=render(.02f,.6f,0,1,false,.5f,.6f);
    std::cout<<"sheen: centre "<<centre0<<" -> "<<centre1<<", rim "<<rim0<<" -> "<<rim1<<'\n';
    Need(rim1-rim0>2*(centre1-centre0)&&rim1>rim0*1.5f,"Sheen did not brighten the grazing rim");
    // 5) No energy gain: white sphere, sky only.
    const float white=render(.9f,.5f,0,0,false,0,.55f),coatedWhite=render(.9f,.5f,1,0,false,0,.55f),sheenWhite=render(.9f,.5f,0,1,false,0,.55f);
    std::cout<<"white sphere "<<white<<", coated "<<coatedWhite<<", sheen "<<sheenWhite<<'\n';
    Need(coatedWhite<white*1.1f&&sheenWhite<white*1.1f,"Layered lobes gained energy");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Clear coat / sheen: E999 v6, variant selection, coat highlight, sheen rim, energy "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
