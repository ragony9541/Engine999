#include "Texture.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D12/D3D12NtcTexture.h"
#include <cstring>
#include <stdexcept>

namespace e999
{
    std::vector<float> Texture::ReadBaseAlpha(const D3D12Device& device,D3D12CommandContext& context,float multiplier)const{
        context.WaitForGpu();const auto desc=m_Resource->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;
        device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;if(FAILED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))))throw std::runtime_error("OMM alpha readback allocation failed.");
        const auto state=m_ComputeReadable?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={m_Resource.Get(),0,state,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);
            D3D12_TEXTURE_COPY_LOCATION source{};source.pResource=m_Resource.Get();source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;D3D12_TEXTURE_COPY_LOCATION destination{};destination.pResource=readback.Get();destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;destination.PlacedFootprint=footprint;list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);});
        void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};if(FAILED(readback->Map(0,&range,&data)))throw std::runtime_error("OMM alpha readback map failed.");std::vector<float> result(SIZE_T(desc.Width)*desc.Height);
        for(UINT y=0;y<desc.Height;++y){auto* row=static_cast<const unsigned char*>(data)+footprint.Offset+SIZE_T(y)*footprint.Footprint.RowPitch;for(UINT x=0;x<desc.Width;++x)result[SIZE_T(y)*desc.Width+x]=row[x*4+3]*(multiplier/255.f);}
        D3D12_RANGE none{0,0};readback->Unmap(0,&none);return result;
    }
    void Texture::EnableComputeRead(D3D12CommandContext& context) const
    {
        if(!m_ComputeReadable) { context.MakeComputeReadable(m_Resource.Get()); m_ComputeReadable=true; }
    }
    Texture::Texture(const D3D12Device& device, D3D12CommandContext& context,
        UINT width, UINT height, const std::vector<std::uint8_t>& rgba, TextureColorSpace colorSpace, float alphaCutoff)
    {
        if (width == 0 || height == 0 || width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION
            || height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION
            || rgba.size() != static_cast<std::size_t>(width) * height * 4)
            throw std::invalid_argument("Invalid RGBA texture dimensions or data.");

        const auto levels = ImageData{ width, height, rgba }.GenerateMipChain(colorSpace, alphaCutoff);
        m_MipCount = static_cast<UINT>(levels.size());
        m_ViewFormat = colorSpace == TextureColorSpace::SRGB
            ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = static_cast<UINT16>(m_MipCount);
        desc.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
        desc.SampleDesc.Count = 1;
        if (FAILED(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
            &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_Resource.GetAddressOf()))))
            throw std::runtime_error("Texture creation failed.");

        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(m_MipCount);
        UINT64 uploadBytes = 0;
        device.GetDevice()->GetCopyableFootprints(&desc, 0, m_MipCount, 0, footprints.data(), nullptr, nullptr, &uploadBytes);
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC uploadDesc{};
        uploadDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        uploadDesc.Width = uploadBytes;
        uploadDesc.Height = 1;
        uploadDesc.DepthOrArraySize = uploadDesc.MipLevels = 1;
        uploadDesc.SampleDesc.Count = 1;
        uploadDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> upload;
        if (FAILED(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
            &uploadDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(upload.GetAddressOf()))))
            throw std::runtime_error("Texture upload buffer creation failed.");
        void* mapped = nullptr;
        const D3D12_RANGE readRange{ 0, 0 };
        if (FAILED(upload->Map(0, &readRange, &mapped)))
            throw std::runtime_error("Texture upload map failed.");
        for (UINT mip = 0; mip < m_MipCount; ++mip)
        {
            const auto& footprint = footprints[mip];
            auto* destination = static_cast<std::uint8_t*>(mapped) + footprint.Offset;
            const std::size_t rowBytes = static_cast<std::size_t>(levels[mip].width) * 4;
            for (UINT y = 0; y < levels[mip].height; ++y)
                std::memcpy(destination + static_cast<std::size_t>(y) * footprint.Footprint.RowPitch,
                    levels[mip].pixels.data() + static_cast<std::size_t>(y) * rowBytes, rowBytes);
        }
        const D3D12_RANGE writtenRange{ 0, static_cast<SIZE_T>(uploadBytes) };
        upload->Unmap(0, &writtenRange);
        context.UploadTexture(m_Resource.Get(), upload.Get(), footprints);
    }

    std::shared_ptr<Texture> Texture::LoadFromFile(const D3D12Device& device,
        D3D12CommandContext& context, const std::filesystem::path& path, TextureColorSpace colorSpace, float alphaCutoff)
    {
        const auto image = ImageData::Load(path);
        auto texture=std::make_shared<Texture>(device, context, image.width, image.height, image.pixels, colorSpace, alphaCutoff);
        auto companion=path;companion+=L".ntc";
        if(std::filesystem::is_regular_file(companion)){
            wchar_t executable[32768]{};if(!GetModuleFileNameW(nullptr,executable,32768))throw std::runtime_error("NTC runtime path unavailable.");
            auto asset=NtcAsset::Load(companion,std::filesystem::path(executable).parent_path()/L"libntc.dll");
            if(asset.width!=image.width||asset.height!=image.height||asset.textures.size()!=1)throw std::runtime_error("NTC companion requires matching PNG dimensions and one texture channel group.");
            if(asset.textures[0].rgbColorSpace!=(colorSpace==TextureColorSpace::SRGB?1u:0u))throw std::runtime_error("NTC companion color space differs from its original material texture.");
            texture->m_Ntc=std::make_shared<D3D12NtcTexture>(device,context,asset);
        }
        return texture;
    }

    std::shared_ptr<Texture> Texture::CreateCheckerboard(
        const D3D12Device& device, D3D12CommandContext& context)
    {
        constexpr UINT size = 64;
        std::vector<std::uint8_t> pixels(size * size * 4);
        for (UINT y = 0; y < size; ++y)
        {
            for (UINT x = 0; x < size; ++x)
            {
                const std::uint8_t shade = ((x / 8 + y / 8) % 2 == 0) ? 235 : 55;
                const auto offset = (y * size + x) * 4;
                pixels[offset] = pixels[offset + 1] = pixels[offset + 2] = shade;
                pixels[offset + 3] = 255;
            }
        }
        return std::make_shared<Texture>(device, context, size, size, pixels);
    }
}


