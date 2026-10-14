#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include "Engine/assets/ModelLoader.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include "Engine/renderer/resources/Texture.h"
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <cstring>
#include <cmath>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Material test D3D12 operation failed");}
static void Need(bool valid,const char* message){if(!valid)throw std::runtime_error(message);}
static ComPtr<ID3D12Resource> Readback(ID3D12Device* device,UINT64 bytes){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> result;Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&result)));return result;
}
static std::vector<float> Pixels(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);auto buffer=Readback(device.GetDevice(),bytes);
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=buffer.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(buffer->Map(0,&read,&mapped));std::vector<float> pixels;
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);
        for(UINT x=0;x<desc.Width;++x)for(UINT c=0;c<3;++c){float f=PackedVector::XMConvertHalfToFloat(row[x*4+c]);Need(std::isfinite(f)&&f>=0,"Nonfinite/negative cache radiance");pixels.push_back(f);}}
    D3D12_RANGE none{0,0};buffer->Unmap(0,&none);return pixels;
}


int main(int argc,char** argv){try{
 Need(argc>=2,"Pass the anatomical eye E999 model path");bool quick=argc>=3&&std::string(argv[2])=="--quick";std::cout.setf(std::ios::unitbuf);
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(!quick);D3D12Device device;D3D12CommandContext context(device);ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));
 Scene optical=ModelLoader::Load(device,context,std::filesystem::path(argv[1])),flat;Need(optical.GetObjects().size()==6,"Anatomical eye parts were not loaded");for(const auto& object:optical.GetObjects())if(!object.material.glass)flat.Add(object);
 Light light;light.position={-.025f,.025f,-.05f};light.range=1;light.intensity=.015f;light.castsShadow=true;optical.AddLight(light);flat.AddLight(light);auto cardMesh=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));SceneObject card;card.mesh=cardMesh;card.transform.position={-.024f,.023f,-.045f};card.transform.scale={.012f,.012f,.001f};card.material.emissiveColor={15,15,15};optical.Add(card);flat.Add(card);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=1;td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 XMFLOAT3 eye{0,0,-.055f};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorZero(),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.6f,1,.0005f,1));D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(true);renderer.SetPathOptions(true,8,false);renderer.SetAdvancedGlass(true,0);
 auto render=[&](Scene& scene){context.WaitForGpu();renderer.Prepare(device,context,scene);for(unsigned frame=0;frame<128;++frame)context.RenderRt(target.Get(),renderer,scene,vp,eye,false);return Pixels(device,context,renderer);};auto baseline=render(flat),anatomical=render(optical);double difference=0,mean=0;for(size_t i=0;i<anatomical.size();++i){difference+=std::abs(anatomical[i]-baseline[i]);mean+=anatomical[i];}difference/=anatomical.size();mean/=anatomical.size();std::cout<<"Eye precheck mean="<<mean<<" difference="<<difference<<'\n';std::ofstream eyeImage("out/build/nrc-probe/eye-fixture/optical.bin",std::ios::binary);eyeImage.write(reinterpret_cast<const char*>(anatomical.data()),anatomical.size()*sizeof(float));std::ofstream flatImage("out/build/nrc-probe/eye-fixture/flat.bin",std::ios::binary);flatImage.write(reinterpret_cast<const char*>(baseline.data()),baseline.size()*sizeof(float));Need(mean>.001,"Anatomical eye produced no visible radiance");Need(difference>.005,"Corneal/aqueous refraction and reflection did not change the iris/pupil image");
 double pupil=0,iris=0;for(unsigned y=30;y<34;++y)for(unsigned x=30;x<34;++x)for(unsigned c=0;c<3;++c)pupil+=anatomical[(y*64+x)*3+c];for(unsigned y=28;y<36;++y)for(unsigned x=38;x<43;++x)for(unsigned c=0;c<3;++c)iris+=anatomical[(y*64+x)*3+c];pupil/=48;iris/=120;Need(pupil<iris,"Open pupil is not darker than the illuminated iris");
 context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;messages->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"Anatomical eye actual RT mean="<<mean<<" optical image difference="<<difference<<" pupil="<<pupil<<" iris="<<iris<<"; closed medium transitions/open pupil and "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}



