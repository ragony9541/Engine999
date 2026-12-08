#include "Texture.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/D3D11/D3D11Device.h"
#include "Engine/renderer/D3D12/D3D12NtcTexture.h"
#include "Engine/renderer/D3D12/D3D12UploadQueue.h"
#include "TextureCooking.h"
#include <DirectXTex.h>
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace e999
{
    // CPU-side texture payload. Decode fills either the cooked BC7 image or the RGBA mip chain.
    struct TextureData
    {
        std::filesystem::path path;
        TextureColorSpace colorSpace = TextureColorSpace::SRGB;
        float alphaCutoff = 0.0f;
        DirectX::ScratchImage cooked;
        std::vector<ImageData> levels;
    };

    std::vector<float> Texture::ReadBaseAlpha(const D3D12Device& device,D3D12CommandContext& context,float multiplier)const{
        context.WaitForGpu();const auto desc=m_Resource->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;
        device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;if(FAILED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))))throw std::runtime_error("OMM alpha readback allocation failed.");
        const auto state=m_Promotable?D3D12_RESOURCE_STATE_COMMON:m_ComputeReadable?D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={m_Resource.Get(),0,state,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&barrier);
            D3D12_TEXTURE_COPY_LOCATION source{};source.pResource=m_Resource.Get();source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;D3D12_TEXTURE_COPY_LOCATION destination{};destination.pResource=readback.Get();destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;destination.PlacedFootprint=footprint;list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);});
        void* data=nullptr;D3D12_RANGE range{0,SIZE_T(bytes)};if(FAILED(readback->Map(0,&range,&data)))throw std::runtime_error("OMM alpha readback map failed.");std::vector<float> result(SIZE_T(desc.Width)*desc.Height);
        const unsigned char* texels=static_cast<const unsigned char*>(data)+footprint.Offset;SIZE_T pitch=footprint.Footprint.RowPitch;DirectX::ScratchImage decoded;
        if(IsBlockCompressed()){
            DirectX::Image block{SIZE_T(desc.Width),desc.Height,m_ViewFormat,pitch,pitch*((desc.Height+3)/4),const_cast<uint8_t*>(texels)};
            if(FAILED(DirectX::Decompress(block,DXGI_FORMAT_R8G8B8A8_UNORM,decoded))){D3D12_RANGE none{0,0};readback->Unmap(0,&none);throw std::runtime_error("OMM alpha BC7 decode failed.");}
            texels=decoded.GetImage(0,0,0)->pixels;pitch=decoded.GetImage(0,0,0)->rowPitch;}
        for(UINT y=0;y<desc.Height;++y){auto* row=texels+SIZE_T(y)*pitch;for(UINT x=0;x<desc.Width;++x)result[SIZE_T(y)*desc.Width+x]=row[x*4+3]*(multiplier/255.f);}
        D3D12_RANGE none{0,0};readback->Unmap(0,&none);return result;
    }
    void Texture::EnableComputeRead(D3D12CommandContext& context) const
    {
        // Copy-queue textures stay in COMMON and are promoted implicitly on use.
        if(!m_ComputeReadable) { if(!m_Promotable)context.MakeComputeReadable(m_Resource.Get()); m_ComputeReadable=true; }
    }
    void Texture::Submit(D3D12CommandContext& context,D3D12UploadQueue* queue,Microsoft::WRL::ComPtr<ID3D12Resource> upload,const std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& footprints)
    {
        if(queue){queue->CopyTexture(m_Resource.Get(),std::move(upload),footprints);m_Promotable=true;}
        else context.UploadTexture(m_Resource.Get(),upload.Get(),footprints);
    }
    Texture::Texture(const GraphicsDevice& device, GraphicsContext& context,
        UINT width, UINT height, const std::vector<std::uint8_t>& rgba, TextureColorSpace colorSpace, float alphaCutoff)
    {
        if (width == 0 || height == 0 || width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION
            || height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION
            || rgba.size() != static_cast<std::size_t>(width) * height * 4)
            throw std::invalid_argument("Invalid RGBA texture dimensions or data.");
        if (device.Backend() != context.Backend()) throw std::invalid_argument("Texture device and context use different graphics APIs.");
        if (device.Backend() == GraphicsBackend::D3D11)
        {
            TextureData data;
            data.colorSpace = colorSpace;
            data.alphaCutoff = alphaCutoff;
            data.levels = ImageData{ width, height, rgba }.GenerateMipChain(colorSpace, alphaCutoff);
            CreateD3D11(device, data);
            return;
        }
        UploadRgba(D3D12Device::From(device), D3D12CommandContext::From(context), ImageData{ width, height, rgba }.GenerateMipChain(colorSpace, alphaCutoff), colorSpace);
    }

    void Texture::CreateD3D11(const GraphicsDevice& device, const TextureData& data)
    {
        auto* gpu = D3D11Device::From(device).GetDevice();
        m_Backend = GraphicsBackend::D3D11;
        D3D11_TEXTURE2D_DESC desc{};
        std::vector<D3D11_SUBRESOURCE_DATA> initial;
        if (data.cooked.GetImageCount())
        {
            const auto& meta = data.cooked.GetMetadata();
            m_MipCount = UINT(meta.mipLevels); m_ViewFormat = meta.format;
            desc.Width = UINT(meta.width); desc.Height = UINT(meta.height);
            for (size_t mip = 0; mip < meta.mipLevels; ++mip)
            {
                const auto* image = data.cooked.GetImage(mip, 0, 0);
                initial.push_back({image->pixels, UINT(image->rowPitch), UINT(image->slicePitch)});
            }
        }
        else
        {
            if (data.levels.empty() || data.levels[0].width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || data.levels[0].height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
                throw std::invalid_argument("Invalid RGBA texture mip chain.");
            m_MipCount = UINT(data.levels.size());
            m_ViewFormat = data.colorSpace == TextureColorSpace::SRGB ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.Width = data.levels[0].width; desc.Height = data.levels[0].height;
            for (const auto& level : data.levels)
                initial.push_back({level.pixels.data(), level.width * 4, level.width * level.height * 4});
        }
        desc.MipLevels = m_MipCount;
        desc.ArraySize = 1;
        desc.Format = m_ViewFormat;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(gpu->CreateTexture2D(&desc, initial.data(), m_D3D11Texture.GetAddressOf()))) throw std::runtime_error("D3D11 texture creation failed.");
        if (FAILED(gpu->CreateShaderResourceView(m_D3D11Texture.Get(), nullptr, m_D3D11View.GetAddressOf()))) throw std::runtime_error("D3D11 texture view creation failed.");
    }

    void Texture::UploadRgba(const D3D12Device& device, D3D12CommandContext& context, const std::vector<ImageData>& levels, TextureColorSpace colorSpace, D3D12UploadQueue* queue)
    {
        if (levels.empty() || levels[0].width > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || levels[0].height > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)
            throw std::invalid_argument("Invalid RGBA texture mip chain.");
        m_MipCount = static_cast<UINT>(levels.size());
        m_ViewFormat = colorSpace == TextureColorSpace::SRGB
            ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = levels[0].width;
        desc.Height = levels[0].height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = static_cast<UINT16>(m_MipCount);
        desc.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
        desc.SampleDesc.Count = 1;
        if (FAILED(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
            &desc, queue ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_Resource.GetAddressOf()))))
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
        Submit(context, queue, std::move(upload), footprints);
    }

    void Texture::UploadCooked(const D3D12Device& device,D3D12CommandContext& context,const TextureData& data,D3D12UploadQueue* queue)
    {
        const auto& meta=data.cooked.GetMetadata();m_MipCount=UINT(meta.mipLevels);m_ViewFormat=meta.format;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=meta.width;desc.Height=UINT(meta.height);desc.DepthOrArraySize=1;desc.MipLevels=UINT16(meta.mipLevels);desc.Format=DXGI_FORMAT_BC7_TYPELESS;desc.SampleDesc.Count=1;
        if(FAILED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,queue?D3D12_RESOURCE_STATE_COMMON:D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(m_Resource.GetAddressOf()))))throw std::runtime_error("Cooked texture creation failed.");
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(meta.mipLevels);std::vector<UINT> rows(meta.mipLevels);std::vector<UINT64> rowBytes(meta.mipLevels);UINT64 uploadBytes=0;
        device.GetDevice()->GetCopyableFootprints(&desc,0,UINT(meta.mipLevels),0,footprints.data(),rows.data(),rowBytes.data(),&uploadBytes);
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC uploadDesc{};uploadDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;uploadDesc.Width=uploadBytes;uploadDesc.Height=1;uploadDesc.DepthOrArraySize=uploadDesc.MipLevels=1;uploadDesc.SampleDesc.Count=1;uploadDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> upload;if(FAILED(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&uploadDesc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(upload.GetAddressOf()))))throw std::runtime_error("Cooked texture upload buffer creation failed.");
        void* mapped=nullptr;const D3D12_RANGE readRange{0,0};if(FAILED(upload->Map(0,&readRange,&mapped)))throw std::runtime_error("Cooked texture upload map failed.");
        for(size_t mip=0;mip<meta.mipLevels;++mip){const auto* source=data.cooked.GetImage(mip,0,0);auto* destination=static_cast<std::uint8_t*>(mapped)+footprints[mip].Offset;
            // Block rows: each row holds one row of 4x4 blocks.
            for(UINT row=0;row<rows[mip];++row)std::memcpy(destination+SIZE_T(row)*footprints[mip].Footprint.RowPitch,source->pixels+SIZE_T(row)*source->rowPitch,SIZE_T(std::min<UINT64>(rowBytes[mip],source->rowPitch)));}
        const D3D12_RANGE writtenRange{0,SIZE_T(uploadBytes)};upload->Unmap(0,&writtenRange);
        Submit(context,queue,std::move(upload),footprints);
    }

    std::shared_ptr<TextureData> Texture::Decode(const std::filesystem::path& path,TextureColorSpace colorSpace,float alphaCutoff)
    {
        auto data=std::make_shared<TextureData>();data->path=path;data->colorSpace=colorSpace;data->alphaCutoff=alphaCutoff;
        const auto companion=texturecook::CompanionPath(path,colorSpace,alphaCutoff);
        if(texturecook::IsFresh(path,companion)){
            DirectX::TexMetadata meta{};const auto expected=colorSpace==TextureColorSpace::SRGB?DXGI_FORMAT_BC7_UNORM_SRGB:DXGI_FORMAT_BC7_UNORM;
            if(SUCCEEDED(DirectX::LoadFromDDSFile(companion.c_str(),DirectX::DDS_FLAGS_NONE,&meta,data->cooked))&&meta.format==expected&&meta.dimension==DirectX::TEX_DIMENSION_TEXTURE2D&&meta.arraySize==1&&meta.depth==1&&texturecook::CanCompress(UINT(meta.width),UINT(meta.height)))return data;
            data->cooked.Release();
        }
        const auto image=ImageData::Load(path);data->levels=image.GenerateMipChain(colorSpace,alphaCutoff);
        if(texturecook::CanCompress(image.width,image.height))texturecook::QueueCook(path,colorSpace,alphaCutoff);
        return data;
    }

    unsigned Texture::DropTopMips(TextureData& data,unsigned count,unsigned minimum)
    {
        auto companion=data.path;companion+=L".ntc";if(!count||std::filesystem::is_regular_file(companion))return 0;
        if(data.cooked.GetImageCount()){
            const auto meta=data.cooked.GetMetadata();unsigned drop=0;
            while(drop<count&&drop+1<meta.mipLevels){const size_t w=std::max<size_t>(1,meta.width>>(drop+1)),h=std::max<size_t>(1,meta.height>>(drop+1));if(std::min(w,h)<minimum||w%4||h%4)break;++drop;}
            if(!drop)return 0;DirectX::ScratchImage smaller;
            if(FAILED(smaller.Initialize2D(meta.format,std::max<size_t>(1,meta.width>>drop),std::max<size_t>(1,meta.height>>drop),1,meta.mipLevels-drop)))return 0;
            for(size_t mip=0;mip<meta.mipLevels-drop;++mip){const auto* source=data.cooked.GetImage(mip+drop,0,0);const auto* target=smaller.GetImage(mip,0,0);if(!source||!target||source->slicePitch!=target->slicePitch)return 0;std::memcpy(target->pixels,source->pixels,source->slicePitch);}
            data.cooked=std::move(smaller);return drop;}
        unsigned drop=0;while(drop<count&&drop+1<data.levels.size()&&std::min(data.levels[drop+1].width,data.levels[drop+1].height)>=minimum)++drop;
        data.levels.erase(data.levels.begin(),data.levels.begin()+drop);return drop;
    }
    std::shared_ptr<Texture> Texture::Create(const GraphicsDevice& graphicsDevice,GraphicsContext& graphicsContext,const TextureData& data,D3D12UploadQueue* queue)
    {
        std::shared_ptr<Texture> texture(new Texture());
        if(graphicsDevice.Backend()!=graphicsContext.Backend())throw std::invalid_argument("Texture device and context use different graphics APIs.");
        // D3D11: the source image or its BC7 companion (NTC companions are D3D12-only).
        if(graphicsDevice.Backend()==GraphicsBackend::D3D11){if(queue)throw std::invalid_argument("D3D11 textures have no copy queue.");texture->CreateD3D11(graphicsDevice,data);return texture;}
        const auto& device=D3D12Device::From(graphicsDevice);auto& context=D3D12CommandContext::From(graphicsContext);
        if(data.cooked.GetImageCount())texture->UploadCooked(device,context,data,queue);else texture->UploadRgba(device,context,data.levels,data.colorSpace,queue);
        const auto size=texture->m_Resource->GetDesc();
        auto companion=data.path;companion+=L".ntc";
        if(std::filesystem::is_regular_file(companion)){
            wchar_t executable[32768]{};if(!GetModuleFileNameW(nullptr,executable,32768))throw std::runtime_error("NTC runtime path unavailable.");
            auto asset=NtcAsset::Load(companion,std::filesystem::path(executable).parent_path()/L"libntc.dll");
            if(asset.width!=size.Width||asset.height!=size.Height||asset.textures.size()!=1)throw std::runtime_error("NTC companion requires matching PNG dimensions and one texture channel group.");
            if(asset.textures[0].rgbColorSpace!=(data.colorSpace==TextureColorSpace::SRGB?1u:0u))throw std::runtime_error("NTC companion color space differs from its original material texture.");
            texture->m_Ntc=std::make_shared<D3D12NtcTexture>(device,context,asset);
        }
        return texture;
    }

    std::shared_ptr<Texture> Texture::LoadFromFile(const GraphicsDevice& device,
        GraphicsContext& context, const std::filesystem::path& path, TextureColorSpace colorSpace, float alphaCutoff)
    {
        return Create(device,context,*Decode(path,colorSpace,alphaCutoff));
    }

    std::shared_ptr<Texture> Texture::CreateCheckerboard(
        const GraphicsDevice& device, GraphicsContext& context)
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
