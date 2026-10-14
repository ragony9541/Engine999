#include "D3D12NtcTexture.h"
#include "D3D12CommandContext.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
namespace e999 {
namespace {
void Check(HRESULT result){if(FAILED(result))throw std::runtime_error("NTC GPU resource operation failed.");}
void Need(bool valid,const char* message){if(!valid)throw std::invalid_argument(message);}
Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(ID3D12Device* device,UINT64 bytes,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=type;D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;desc.Height=1;
    desc.DepthOrArraySize=1;desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Microsoft::WRL::ComPtr<ID3D12Resource> buffer;Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&buffer)));return buffer;
}
}
D3D12NtcTexture::D3D12NtcTexture(const D3D12Device& device,D3D12CommandContext& context,const NtcAsset& asset){
    Need(asset.width>0&&asset.width<=16384&&asset.height>0&&asset.height<=16384&&asset.mips>0&&asset.mips<=15,"Invalid NTC texture dimensions.");
    Need(asset.latentWidth>0&&asset.latentWidth<=16384&&asset.latentHeight>0&&asset.latentHeight<=16384&&asset.latentLayers>0&&asset.latentLayers<=32&&asset.latentMips>0&&asset.latentMips<=15,"Invalid NTC latent dimensions.");
    Need(asset.latents.size()==std::size_t(asset.latentLayers)*asset.latentMips&&!asset.weights.empty()&&asset.weights.size()<=1024*1024,"Invalid NTC inference resources.");
    context.WaitForGpu();auto* gpu=device.GetDevice();
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=asset.latentWidth;desc.Height=asset.latentHeight;desc.DepthOrArraySize=UINT16(asset.latentLayers);desc.MipLevels=UINT16(asset.latentMips);desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_B4G4R4A4_UNORM;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    Check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&m_Latents)));
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(asset.latents.size());UINT64 textureBytes=0;
    gpu->GetCopyableFootprints(&desc,0,UINT(footprints.size()),0,footprints.data(),nullptr,nullptr,&textureBytes);
    Need(textureBytes>0&&textureBytes<=512ull*1024*1024,"NTC GPU staging exceeds the supported budget.");
    // Check every footprint before mapping, so validation failures cannot leave
    // the upload resource mapped or expose partial GPU contents.
    for(unsigned layer=0;layer<asset.latentLayers;++layer)for(unsigned mip=0;mip<asset.latentMips;++mip){
        const auto& image=asset.latents[layer*asset.latentMips+mip];const auto& layout=footprints[layer*asset.latentMips+mip];
        Need(image.layer==layer&&image.mip==mip&&image.width==std::max(1u,asset.latentWidth>>mip)&&image.height==std::max(1u,asset.latentHeight>>mip),"Invalid NTC latent subresource order.");
        std::size_t rowBytes=std::size_t(image.width)*2;
        Need(image.rowPitch>=rowBytes&&image.rowPitch<=256ull*1024*1024/image.height&&image.bytes.size()>=image.rowPitch*image.height&&layout.Footprint.RowPitch>=rowBytes,"Invalid NTC latent row data.");
    }
    auto upload=Buffer(gpu,textureBytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);void* mapped=nullptr;D3D12_RANGE none{0,0};Check(upload->Map(0,&none,&mapped));std::memset(mapped,0,SIZE_T(textureBytes));
    for(std::size_t index=0;index<asset.latents.size();++index){const auto& image=asset.latents[index];const auto& layout=footprints[index];
        for(unsigned row=0;row<image.height;++row)std::memcpy(static_cast<std::uint8_t*>(mapped)+layout.Offset+std::size_t(row)*layout.Footprint.RowPitch,image.bytes.data()+std::size_t(row)*image.rowPitch,std::size_t(image.width)*2);
    }
    upload->Unmap(0,nullptr);context.UploadTexture(m_Latents.Get(),upload.Get(),footprints);context.MakeComputeReadable(m_Latents.Get());
    m_Weights=Buffer(gpu,asset.weights.size(),D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
    auto weightUpload=Buffer(gpu,asset.weights.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);Check(weightUpload->Map(0,&none,&mapped));std::memcpy(mapped,asset.weights.data(),asset.weights.size());weightUpload->Unmap(0,nullptr);
    context.UploadBuffer(m_Weights.Get(),weightUpload.Get(),asset.weights.size(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    m_Constants=Buffer(gpu,(asset.constants.size()+255)&~UINT64(255),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);Check(m_Constants->Map(0,&none,&mapped));std::memset(mapped,0,SIZE_T(m_Constants->GetDesc().Width));std::memcpy(mapped,asset.constants.data(),asset.constants.size());m_Constants->Unmap(0,nullptr);
    m_Width=asset.width;m_Height=asset.height;m_Mips=asset.mips;m_Channels=asset.textures;
}
}
