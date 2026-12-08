#pragma once
// D3D11 presentation (V4 D3D11 plan 3e): flip-discard swap chain, the same formats and HDR rules as D3D12SwapChain.
#include "D3D11Device.h"

namespace e999
{
    class D3D11SwapChain
    {
    public:
        D3D11SwapChain(const D3D11Device& device, HWND windowHandle);
        D3D11SwapChain(const D3D11SwapChain&) = delete;
        D3D11SwapChain& operator=(const D3D11SwapChain&) = delete;

        // Flip model on D3D11: buffer 0 is always the one to draw.
        ID3D11Texture2D* GetBackBuffer() const { return m_BackBuffer.Get(); }
        // Plain view (R8G8B8A8_UNORM, or FP16 in HDR): the game UI and loading screen draw through it.
        ID3D11RenderTargetView* GetRtv() const { return m_Rtv.Get(); }
        UINT Width() const { return m_Width; }
        UINT Height() const { return m_Height; }
        void Present();
        void SetVsync(bool enabled) { m_Vsync = enabled; }
        bool IsVsync() const { return m_Vsync; }
        void Resize(UINT width, UINT height);
        // HDR: scRGB FP16 back buffers (linear Rec.709, 1.0 = 80 nits).
        void SetHdr(bool enabled);
        bool IsHdr() const { return m_Hdr; }
        DXGI_FORMAT Format() const { return m_Hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM; }
        // True when Windows HDR is on for the monitor showing the window; peak is its max nits.
        bool DisplayHdr(float* peakNits = nullptr) const;

    private:
        static constexpr UINT BufferCount = 3;
        const D3D11Device& m_Device;
        Microsoft::WRL::ComPtr<IDXGISwapChain3> m_SwapChain;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> m_BackBuffer;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_Rtv;
        UINT m_Width = 0, m_Height = 0, m_Flags = 0;
        bool m_Vsync = false, m_Hdr = false;
        void CreateViews();
    };
}
