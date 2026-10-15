// BC7 texture cooking (A-3): quality, memory, staleness, background cooking, OMM alpha
// decode, RT sampling and the non-multiple-of-4 fallback.
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/resources/TextureCooking.h"
#include "Engine/world/Scene.h"
#include <DirectXTex.h>
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(what);}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
// Procedural RGBA image with gradients, hard edges and an alpha ramp.
static ScratchImage WritePng(const std::filesystem::path& file,UINT width,UINT height){
    ScratchImage image;Check(image.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM,width,height,1,1),"image");auto* p=image.GetImage(0,0,0);
    for(UINT y=0;y<height;++y)for(UINT x=0;x<width;++x){auto* t=p->pixels+y*p->rowPitch+x*4;float u=float(x)/width,v=float(y)/height;
        t[0]=uint8_t(255*(.5f+.5f*std::sin(u*25)));t[1]=uint8_t(255*v);t[2]=((x/32+y/32)&1)?220:30;t[3]=uint8_t(255*u);}
    Check(SaveToWICFile(*p,WIC_FLAGS_FORCE_RGB,GetWICCodec(WIC_CODEC_PNG),file.c_str()),"png write");return image;
}
static double Psnr(const Image& a,const Image& b){double error=0;for(size_t y=0;y<a.height;++y)for(size_t x=0;x<a.width*4;++x){double d=double(a.pixels[y*a.rowPitch+x])-b.pixels[y*b.rowPitch+x];error+=d*d;}error/=double(a.width)*a.height*4;return 10*std::log10(255.0*255.0/std::max(error,1e-9));}
static float CenterRed(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"readback");
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped),"map");double sum=0;unsigned count=0;
    for(UINT y=desc.Height/4;y<desc.Height*3/4;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);for(UINT x=UINT(desc.Width)/4;x<desc.Width*3/4;++x){sum+=PackedVector::XMConvertHalfToFloat(row[x*4]);++count;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return float(sum/count);
}
int main(){try{
    std::cout.setf(std::ios::unitbuf);Check(CoInitializeEx(nullptr,COINIT_MULTITHREADED),"COM");
    wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto folder=std::filesystem::path(temp)/(L"e999-cook-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(folder);std::filesystem::create_directories(folder);
    struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{folder};
    const auto source=folder/L"albedo.png";const auto generated=WritePng(source,512,512);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"debug");debug->EnableDebugLayer();
    D3D12Device device;D3D12CommandContext context(device);ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)),"info queue");
    // 1) Uncooked load is RGBA8; cooking writes the companion.
    auto plain=Texture::LoadFromFile(device,context,source,TextureColorSpace::SRGB);Need(!plain->IsBlockCompressed(),"Uncooked texture was compressed");
    auto start=std::chrono::steady_clock::now();Need(texturecook::Cook(source,TextureColorSpace::SRGB,0),"512x512 texture was not cooked");
    const double cookSeconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    const auto companion=texturecook::CompanionPath(source,TextureColorSpace::SRGB,0);Need(companion.filename()==L"albedo.png.srgb.bc7.dds"&&texturecook::IsFresh(source,companion),"Companion missing or stale");
    // 2) Cooked load: BC7 sRGB, same mip chain, about 1/4 of the memory.
    auto cooked=Texture::LoadFromFile(device,context,source,TextureColorSpace::SRGB);
    Need(cooked->IsBlockCompressed()&&cooked->GetViewFormat()==DXGI_FORMAT_BC7_UNORM_SRGB&&cooked->GetMipCount()==plain->GetMipCount(),"Cooked texture format/mips");
    auto plainDesc=plain->GetResource()->GetDesc(),cookedDesc=cooked->GetResource()->GetDesc();
    const double ratio=double(device.GetDevice()->GetResourceAllocationInfo(0,1,&cookedDesc).SizeInBytes)/double(device.GetDevice()->GetResourceAllocationInfo(0,1,&plainDesc).SizeInBytes);
    // 3) Quality: decode the companion's top level against the source.
    TexMetadata meta{};ScratchImage dds,decoded;Check(LoadFromDDSFile(companion.c_str(),DDS_FLAGS_NONE,&meta,dds),"dds load");Check(Decompress(*dds.GetImage(0,0,0),DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,decoded),"decode");
    // Compare with the generated bytes; re-reading the PNG through WIC applies gamma conversion.
    const double psnr=Psnr(*decoded.GetImage(0,0,0),*generated.GetImage(0,0,0));
    std::cout<<"BC7 cook "<<cookSeconds<<" s, PSNR "<<psnr<<" dB, memory ratio "<<ratio<<'\n';
    Need(psnr>38,"BC7 quality below 38 dB");Need(ratio<.3,"BC7 texture does not save memory");
    // 4) OMM alpha decode matches the uncompressed alpha.
    auto alphaPlain=plain->ReadBaseAlpha(device,context),alphaCooked=cooked->ReadBaseAlpha(device,context);double alphaError=0;for(size_t i=0;i<alphaPlain.size();++i)alphaError+=std::abs(alphaPlain[i]-alphaCooked[i]);alphaError/=alphaPlain.size();
    Need(alphaPlain.size()==alphaCooked.size()&&alphaError<2.f/255,"BC7 alpha readback differs");
    // 5) A newer source invalidates the companion.
    std::filesystem::last_write_time(source,std::filesystem::last_write_time(companion)+std::chrono::seconds(2));
    Need(!texturecook::IsFresh(source,companion)&&!Texture::LoadFromFile(device,context,source,TextureColorSpace::SRGB)->IsBlockCompressed(),"Stale companion was used");
    // 6) Background cooking (editor): stale load queues a cook; the next load is compressed.
    std::this_thread::sleep_for(std::chrono::milliseconds(2500)); // the touched source time must be in the past
    texturecook::EnableBackgroundCooking(true);Texture::LoadFromFile(device,context,source,TextureColorSpace::SRGB);Need(texturecook::WaitForBackgroundCooks()==0,"Background cook failed");
    Need(Texture::LoadFromFile(device,context,source,TextureColorSpace::SRGB)->IsBlockCompressed(),"Background cook did not refresh the companion");
    auto linear=Texture::LoadFromFile(device,context,source,TextureColorSpace::Linear);Need(texturecook::WaitForBackgroundCooks()==0&&Texture::LoadFromFile(device,context,source,TextureColorSpace::Linear)->GetViewFormat()==DXGI_FORMAT_BC7_UNORM,"Linear companion");
    // 7) Sizes that are not multiples of 4 stay RGBA8.
    const auto odd=folder/L"odd.png";WritePng(odd,30,18);Need(!texturecook::Cook(odd,TextureColorSpace::SRGB,0)&&!Texture::LoadFromFile(device,context,odd,TextureColorSpace::SRGB)->IsBlockCompressed(),"Non-multiple-of-4 texture was compressed");
    texturecook::EnableBackgroundCooking(false);
    // 8) RT renders the cooked texture like the source.
    if(device.GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1){
        auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
        D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(false,1,false);
        XMFLOAT3 eye{0,0,-3};XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorZero(),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(.7f,1,.1f,100));
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)),"target");
        auto render=[&](std::shared_ptr<const Texture> texture){Scene scene;SceneObject o;o.mesh=cube;o.material.albedoTexture=texture;o.material.roughness=.7f;scene.Add(o);Light l;l.position={0,0,-2.5f};l.range=20;l.intensity=20;scene.AddLight(l);
            renderer.Prepare(device,context,scene);float sum=0;for(unsigned i=0;i<32;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);sum+=CenterRed(device,context,renderer);}return sum/32;};
        const float a=render(plain),b=render(cooked),difference=std::abs(a-b)/std::max(a,1e-6f);
        std::cout<<"RT centre red source="<<a<<" BC7="<<b<<" relative="<<difference<<'\n';Need(a>.001f&&difference<.03f,"RT BC7 sampling differs from the source texture");
    }
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size),"message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"BC7 cooking, loading, staleness, background cook, alpha decode, odd-size fallback and RT sampling passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
