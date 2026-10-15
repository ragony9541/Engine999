#pragma once

#include "Engine/renderer/D3D12/D3D12Device.h"
#include <cstdint>
#include "ImageData.h"
#include <memory>
#include <vector>

namespace e999
{
    class D3D12CommandContext;
    class D3D12NtcTexture;

    class Texture
    {
    public:
        Texture(const D3D12Device& device, D3D12CommandContext& context,
            UINT width, UINT height, const std::vector<std::uint8_t>& rgba, TextureColorSpace colorSpace = TextureColorSpace::SRGB, float alphaCutoff = 0.0f);
        static std::shared_ptr<Texture> LoadFromFile(const D3D12Device& device,
            D3D12CommandContext& context, const std::filesystem::path& path,
            TextureColorSpace colorSpace = TextureColorSpace::SRGB, float alphaCutoff = 0.0f);
        // Loads the source image, or its fresh BC7 companion (see TextureCooking.h).
        DXGI_FORMAT GetViewFormat() const { return m_ViewFormat; }
        bool IsBlockCompressed() const { return m_ViewFormat==DXGI_FORMAT_BC7_UNORM||m_ViewFormat==DXGI_FORMAT_BC7_UNORM_SRGB; }
        UINT GetMipCount() const { return m_MipCount; }
        static std::shared_ptr<Texture> CreateCheckerboard(
            const D3D12Device& device, D3D12CommandContext& context);
        ID3D12Resource* GetResource() const { return m_Resource.Get(); }
        const D3D12NtcTexture* Ntc()const{return m_Ntc.get();}
        void EnableComputeRead(D3D12CommandContext& context) const;
        // One-time OMM baking readback; normal raster/RT sampling is unchanged.
        std::vector<float> ReadBaseAlpha(const D3D12Device&,D3D12CommandContext&,float multiplier=1.f)const;

    private:
        Texture()=default;
        static std::shared_ptr<Texture> LoadCooked(const D3D12Device& device,D3D12CommandContext& context,const std::filesystem::path& companion,TextureColorSpace colorSpace);
        mutable bool m_ComputeReadable=false;
        DXGI_FORMAT m_ViewFormat=DXGI_FORMAT_UNKNOWN;
        UINT m_MipCount=0;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Resource;
        std::shared_ptr<D3D12NtcTexture> m_Ntc;
    };
}


