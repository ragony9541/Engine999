#pragma once
// D3D11 display resampling (V4 D3D11 plan 3e): the same Display.hlsl compute scaler and editor overlay as
// D3D12DisplayScaler. The raster pipeline draws into Source() (sRGB view); Present scales, composes the editor
// overlay and copies the result into the back buffer.
#include "D3D11Device.h"
#include "Engine/core/ViewportOverlay.h"

namespace e999
{
    class D3D11DisplayScaler
    {
    public:
        explicit D3D11DisplayScaler(const D3D11Device& device);
        void Resize(UINT renderWidth, UINT renderHeight, UINT displayWidth, UINT displayHeight);
        void ResizeDisplay(UINT width, UINT height);
        // The scene target of the render size (R8G8B8A8_UNORM_SRGB, FP16 in HDR).
        ID3D11RenderTargetView* Source() const { return m_SourceRtv.Get(); }
        void SetOverlay(ViewportOverlay image) { m_Overlay = std::move(image); }
        void SetHdr(bool enabled, float paperScale);
        bool IsHdr() const { return m_Hdr; }
        // Scales Source() into back (display size) on the immediate context.
        void Present(ID3D11Texture2D* back);
        bool preserveAspect = true;

    private:
        template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
        const D3D11Device& m_Device;
        ComPtr<ID3D11ComputeShader> m_Scale;
        ComPtr<ID3D11VertexShader> m_OverlayVs;
        ComPtr<ID3D11PixelShader> m_OverlayPs;
        ComPtr<ID3D11InputLayout> m_OverlayLayout;
        ComPtr<ID3D11BlendState> m_Blend;
        ComPtr<ID3D11RasterizerState> m_Raster;
        ComPtr<ID3D11DepthStencilState> m_Depth;
        ComPtr<ID3D11SamplerState> m_Sampler;
        ComPtr<ID3D11Buffer> m_Constants;
        ComPtr<ID3D11Texture2D> m_SourceTexture, m_Scaled, m_OverlayTexture;
        ComPtr<ID3D11RenderTargetView> m_SourceRtv, m_ScaledRtv;
        ComPtr<ID3D11ShaderResourceView> m_SourceView, m_OverlayView;
        ComPtr<ID3D11UnorderedAccessView> m_ScaledUav;
        ComPtr<ID3D11Buffer> m_OverlayVertices;
        UINT m_RenderWidth = 0, m_RenderHeight = 0, m_DisplayWidth = 0, m_DisplayHeight = 0;
        UINT m_OverlayWidth = 0, m_OverlayHeight = 0;
        size_t m_VertexCapacity = 0;
        std::shared_ptr<const std::vector<std::uint8_t>> m_OverlayPixels;
        std::shared_ptr<const std::vector<ViewportOverlayVertex>> m_OverlayVertexData;
        bool m_Hdr = false;
        float m_PaperScale = 2.5f;
        ViewportOverlay m_Overlay;
        void UploadOverlay();
    };
}
