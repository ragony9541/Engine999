#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include "Engine/renderer/resources/Texture.h"
#include <iostream>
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
static double Energy(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);auto buffer=Readback(device.GetDevice(),bytes);
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=buffer.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(buffer->Map(0,&read,&mapped));double sum=0;
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);
        for(UINT x=0;x<desc.Width;++x)for(UINT c=0;c<3;++c){float f=PackedVector::XMConvertHalfToFloat(row[x*4+c]);Need(std::isfinite(f)&&f>=0,"Nonfinite/negative cache radiance");sum+=f;}}
    D3D12_RANGE none{0,0};buffer->Unmap(0,&none);return sum/(double(desc.Width)*desc.Height*3);
}

int main(int argc,char** argv){try{
 bool quick=false,ctfOnly=false,skinCombinations=false;for(int i=1;i<argc;++i){quick|=std::string(argv[i])=="--quick";ctfOnly|=std::string(argv[i])=="--ctf-only";skinCombinations|=std::string(argv[i])=="--skin-combinations";}std::cout.setf(std::ios::unitbuf);ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
 D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
 auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
 Scene room;SceneObject object;object.mesh=cube;object.material.baseColor={.7f,.3f,.15f,1};object.material.roughness=.4f;room.Add(object);Light light;light.position={1,1,-2};light.range=30;light.intensity=20;light.castsShadow=true;room.AddLight(light);
 D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(true);renderer.SetPathOptions(true,4,false);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 XMFLOAT3 eye{0,0,-2};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.1f,300));auto render=[&]{context.RenderRt(target.Get(),renderer,room,vp,eye,false);};auto measure=[&]{for(unsigned i=0;i<32;++i)render();return Energy(device,context,renderer);};
 double energies[4]{};for(unsigned type=0;type<4;++type){context.WaitForGpu();room.ObjectAt(0).material.characterType=type;room.ObjectAt(0).material.scatter=.8f;room.ObjectAt(0).material.wetness=.9f;renderer.Prepare(device,context,room);energies[type]=measure();Need(energies[type]>.001,"Character renderer produced no radiance");if(type)Need(std::abs(energies[type]-energies[0])>.001,"Character material did not change actual shading");}
 room.ObjectAt(0).material.characterType=1;renderer.SetSkinRandomWalk(false);double diffusion=measure();renderer.SetSkinRandomWalk(true,.1f,0,128);double randomWalk=measure();Need(randomWalk>.001&&std::isfinite(randomWalk),"Skin random walk produced invalid radiance");Need(std::abs(randomWalk-diffusion)>.001,"Skin random walk did not change actual transport");renderer.SetSkinRandomWalk(true,.1f,.6f,256);double forwardSkin=measure();Need(forwardSkin>.001&&std::isfinite(forwardSkin),"Skin anisotropic transport failed");renderer.SetSkinRandomWalk(false);double restoredSkin=measure();Need(std::abs(restoredSkin-diffusion)/std::max(diffusion,.001)<.2,"Skin OFF did not restore diffusion");bool skinRejected=false;try{renderer.SetSkinRandomWalk(true,0);}catch(const std::invalid_argument&){skinRejected=true;}Need(skinRejected,"Invalid skin mean free path accepted");std::cout<<"Skin diffusion="<<diffusion<<" randomWalk="<<randomWalk<<" forward="<<forwardSkin<<" restored="<<restoredSkin<<'\n';
 if(skinCombinations){
  renderer.SetSkinRandomWalk(true,.35f,0,128);double wideWalk=measure();Need(std::isfinite(wideWalk)&&std::abs(wideWalk-randomWalk)>.001,"Skin mean free path did not affect transport");
  renderer.SetNrdEnabled(context,true);double skinNrd=measure();Need(std::isfinite(skinNrd)&&skinNrd>.001&&renderer.NrdDispatchCount()>0,"Skin NRD reconstruction failed");
  renderer.SetNrcEnabled(context,true,32,.1f,1);double skinNrc=measure();Need(std::isfinite(skinNrc)&&renderer.NrcFrames()>0,"Skin NRC reference fallback failed");renderer.SetNrcEnabled(context,false);
  renderer.SetSerEnabled(context,true);double skinSer=measure();Need(std::isfinite(skinSer)&&skinSer>.001&&renderer.SerDispatches()>0,"Skin SER path failed");
  renderer.SetNrcEnabled(context,true,32,.1f,1);double skinNrcSer=measure();Need(std::isfinite(skinNrcSer)&&renderer.NrcFrames()>0,"Skin NRC/SER combination failed");renderer.SetNrcEnabled(context,false);
  renderer.SetSharcEnabled(context,true,32);double skinSharc=measure();Need(std::isfinite(skinSharc)&&renderer.SharcDispatchCount()>0,"Skin SHaRC reference fallback failed");renderer.SetSharcEnabled(context,false);
  renderer.SetSerEnabled(context,false);renderer.SetNrdEnabled(context,false);renderer.SetSkinRandomWalk(false);
  std::cout<<"Skin combinations mfp="<<wideWalk<<" NRD="<<skinNrd<<" NRC="<<skinNrc<<" SER="<<skinSer<<" NRC/SER="<<skinNrcSer<<" SHaRC="<<skinSharc<<'\n';
 }
 room.ObjectAt(0).material.characterType=0;double liveGeneric=measure();room.ObjectAt(0).material.characterType=3;double liveHair=measure();Need(std::abs(liveGeneric-liveHair)>.01,"Runtime character material changes were not applied without Prepare");
 // Toon (kind 4): noise-free cel shading (one frame equals the accumulated image) and an outline that darkens the sky around the cube.
 room.ObjectAt(0).material.characterType=4;room.ObjectAt(0).material.outline=0;double toon=measure();renderer.SetAccumulationEnabled(false);render();render();double toonFrame=Energy(device,context,renderer);renderer.SetAccumulationEnabled(true);
 Need(toon>.001&&std::abs(toon-liveGeneric)>.001,"RT toon did not change shading");Need(std::abs(toonFrame-toon)/toon<.03,"RT toon shading is noisy");
 room.ObjectAt(0).material.outline=.05f;double outlined=measure();Need(outlined<toon*.995,"RT toon outline did not darken the silhouette");room.ObjectAt(0).material.outline=0;room.ObjectAt(0).material.characterType=0;
 std::cout<<"RT toon="<<toon<<" single frame="<<toonFrame<<" outlined="<<outlined<<'\n';
 // Toon face shadow map (height slot): a white map (threshold 1) lights the face from any side, a black one (threshold 0) only from straight ahead.
 {context.WaitForGpu();auto& face=room.ObjectAt(0).material;face.characterType=4;face.toonFace=true;face.toonFaceSdf=true;
  auto flat=[&](std::uint8_t v){return std::make_shared<Texture>(device,context,4,4,std::vector<std::uint8_t>(64,v),TextureColorSpace::Linear);};
  face.heightTexture=flat(255);renderer.Prepare(device,context,room);const double faceLit=measure();context.WaitForGpu();face.heightTexture=flat(0);renderer.Prepare(device,context,room);const double faceShadowed=measure();
  std::cout<<"RT toon face map lit="<<faceLit<<" shadowed="<<faceShadowed<<'\n';Need(faceLit>.001&&faceShadowed<faceLit*.9,"RT toon face shadow map did not shade the face");
  context.WaitForGpu();face.heightTexture=nullptr;face.toonFace=face.toonFaceSdf=false;face.characterType=0;renderer.Prepare(device,context,room);}
 renderer.SetCharacterEnabled(false);double fallback=measure();Need(std::abs(fallback-energies[0])/energies[0]<.15,"Character OFF did not restore generic material");renderer.SetCharacterEnabled(true);
 context.WaitForGpu();room.ObjectAt(0).material.characterType=0;room.ObjectAt(0).material.albedoTexture=Texture::CreateCheckerboard(device,context);renderer.Prepare(device,context,room);double hardware=measure();for(unsigned mode=1;mode<=3;++mode){renderer.SetTextureFilter(mode);double energy=measure();Need(energy>0&&std::abs(energy-hardware)/hardware<.4,"RTXTF filter energy diverged");}
 context.WaitForGpu();std::vector<unsigned char> ctfPixels(16*16*4,255);for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){ctfPixels[(y*16+x)*4]=static_cast<unsigned char>(x*17);ctfPixels[(y*16+x)*4+1]=static_cast<unsigned char>(y*17);}room.ObjectAt(0).material.albedoTexture=std::make_shared<Texture>(device,context,16,16,ctfPixels,TextureColorSpace::Linear);renderer.Prepare(device,context,room);renderer.SetTextureFilter(0);hardware=measure();renderer.SetTextureFilter(1);renderer.SetCtfEnabled(true);double collaborative=measure();Need(collaborative>0&&std::abs(collaborative-hardware)/hardware<.15,"CTF material render energy diverged");renderer.SetCtfEnabled(false);double scalar=measure();Need(std::abs(collaborative-scalar)/hardware<.15,"CTF toggle changed material transport energy");std::cout<<"CTF rendered material hardware="<<hardware<<" scalar="<<scalar<<" collaborative="<<collaborative<<'\n';
 renderer.SetNrdEnabled(context,true);renderer.SetTextureFilter(3);measure();Need(renderer.NrdDispatchCount()>0,"NRD material filtering did not execute");renderer.SetNrdEnabled(context,false);renderer.SetTextureFilter(0);context.WaitForGpu();if(!ctfOnly){room.ObjectAt(0).material.albedoTexture.reset();room.ObjectAt(0).material.characterType=3;renderer.Prepare(device,context,room);renderer.SetReStirPtEnabled(context,true);measure();Need(renderer.ReStirPtDispatchCount()>0,"PT/character combination did not execute");}
 bool rejected=false;try{renderer.SetTextureFilter(4);}catch(const std::invalid_argument&){rejected=true;}Need(rejected,"Invalid texture filter accepted");context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"RT character generic/skin/eye/hair energy="<<energies[0]<<"/"<<energies[1]<<"/"<<energies[2]<<"/"<<energies[3]<<"; RTXCR shading, hardware fallback, RTXTF linear/cubic/Gaussian, "<<(ctfOnly?"NRD combination and ":"NRD/PT combination and ")<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

