#pragma once

#include "Engine/renderer/D3D12/D3D12Device.h"
#include "Engine/renderer/GraphicsContext.h"
#include <d3d11.h>
#include <cstdint>
#include "ImageData.h"
#include <memory>
#include <vector>

namespace e999
{
    class D3D12CommandContext;
    class D3D12NtcTexture;
    struct TextureData;
    class D3D12UploadQueue;

    class Texture
    {
    public:
        // device and context: the same backend (D3D12 or D3D11).
        Texture(const GraphicsDevice& device, GraphicsContext& context,
            UINT width, UINT height, const std::vector<std::uint8_t>& rgba, TextureColorSpace colorSpace = TextureColorSpace::SRGB, float alphaCutoff = 0.0f);
        static std::shared_ptr<Texture> LoadFromFile(const GraphicsDevice& device,
            GraphicsContext& context, const std::filesystem::path& path,
            TextureColorSpace colorSpace = TextureColorSpace::SRGB, float alphaCutoff = 0.0f);
        // Loads the source image, or its fresh BC7 companion (see TextureCooking.h).
        DXGI_FORMAT GetViewFormat() const { return m_ViewFormat; }
        bool IsBlockCompressed() const { return m_ViewFormat==DXGI_FORMAT_BC7_UNORM||m_ViewFormat==DXGI_FORMAT_BC7_UNORM_SRGB; }
        UINT GetMipCount() const { return m_MipCount; }
        static std::shared_ptr<Texture> CreateCheckerboard(
            const GraphicsDevice& device, GraphicsContext& context);
        ID3D12Resource* GetResource() const { return m_Resource.Get(); }
        GraphicsBackend Backend() const { return m_Backend; }
        // Top-level size in texels on either backend.
        std::uint64_t Width() const { if (m_Resource) return m_Resource->GetDesc().Width; D3D11_TEXTURE2D_DESC d{}; if (m_D3D11Texture) m_D3D11Texture->GetDesc(&d); return d.Width; }
        std::uint64_t Height() const { if (m_Resource) return m_Resource->GetDesc().Height; D3D11_TEXTURE2D_DESC d{}; if (m_D3D11Texture) m_D3D11Texture->GetDesc(&d); return d.Height; }
        // D3D11 textures: the shader view (format GetViewFormat()).
        ID3D11ShaderResourceView* GetD3D11View() const { return m_D3D11View.Get(); }
        const D3D12NtcTexture* Ntc()const{return m_Ntc.get();}
        void EnableComputeRead(D3D12CommandContext& context) const;
        // One-time OMM baking readback; normal raster/RT sampling is unchanged.
        std::vector<float> ReadBaseAlpha(const D3D12Device&,D3D12CommandContext&,float multiplier=1.f)const;

        // Two-phase load for streaming: Decode reads/decodes on any thread (cooked BC7 or
        // RGBA mip chain); Create uploads on the render thread. LoadFromFile = Create(Decode()).
        // With a copy queue the upload is asynchronous: bind only after its Submit fence completes.
        static std::shared_ptr<TextureData> Decode(const std::filesystem::path& path, TextureColorSpace colorSpace, float alphaCutoff);
        // queue: D3D12 only (D3D11 uploads with the texture's creation).
        static std::shared_ptr<Texture> Create(const GraphicsDevice& device, GraphicsContext& context, const TextureData& data, D3D12UploadQueue* queue = nullptr);
        // Removes up to count top mips while the new top stays >= minimum texels (and BC7 4x4 aligned);
        // textures with an .ntc companion keep their size. Returns how many levels were dropped.
        static unsigned DropTopMips(TextureData& data, unsigned count, unsigned minimum = 512);

    private:
        Texture()=default;
        void UploadRgba(const D3D12Device& device,D3D12CommandContext& context,const std::vector<ImageData>& levels,TextureColorSpace colorSpace,D3D12UploadQueue* queue=nullptr);
        void UploadCooked(const D3D12Device& device,D3D12CommandContext& context,const TextureData& data,D3D12UploadQueue* queue);
        void CreateD3D11(const GraphicsDevice& device, const TextureData& data);
        void Submit(D3D12CommandContext& context,D3D12UploadQueue* queue,Microsoft::WRL::ComPtr<ID3D12Resource> upload,const std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& footprints);
        bool m_Promotable=false; // uploaded on the copy queue: lives in COMMON, implicitly promoted
        mutable bool m_ComputeReadable=false;
        DXGI_FORMAT m_ViewFormat=DXGI_FORMAT_UNKNOWN;
        UINT m_MipCount=0;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Resource;
        std::shared_ptr<D3D12NtcTexture> m_Ntc;
        GraphicsBackend m_Backend = GraphicsBackend::D3D12;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> m_D3D11Texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_D3D11View;
    };
}


