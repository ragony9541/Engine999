#pragma once

#include "D3D12Device.h"

namespace e999
{
    class D3D12SwapChain
    {
    public:
        D3D12SwapChain(
            const D3D12Device& device,
            HWND windowHandle,bool nativePresentation=false
        );

        D3D12SwapChain(const D3D12SwapChain&) = delete;
        D3D12SwapChain& operator=(const D3D12SwapChain&) = delete;

        ID3D12Resource* GetCurrentBackBuffer() const;
        D3D12_CPU_DESCRIPTOR_HANDLE GetCurrentRtv() const;
        void Present();
        void SetVsync(bool enabled) { m_Vsync = enabled; }
        bool IsVsync() const { return m_Vsync; }
        // GPU must be idle before calling Resize.
        void Resize(const D3D12Device& device, UINT width, UINT height);
        // HDR (C-5): scRGB FP16 back buffers (linear Rec.709, 1.0 = 80 nits). GPU must be idle.
        // The RTV view is R16G16B16A16_FLOAT in HDR and R8G8B8A8_UNORM_SRGB otherwise.
        void SetHdr(const D3D12Device& device, bool enabled);
        bool IsHdr() const { return m_Hdr; }
        DXGI_FORMAT Format() const { return m_Hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM; }
        // True when Windows HDR is on for the monitor showing the window; peak is its max nits.
        bool DisplayHdr(float* peakNits = nullptr) const;

    private:
        static constexpr UINT BufferCount = 3;

        Microsoft::WRL::ComPtr<IDXGISwapChain3> m_SwapChain;

        Microsoft::WRL::ComPtr<ID3D12Resource>
            m_BackBuffers[BufferCount];

        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_RtvHeap;
        UINT m_RtvDescriptorSize = 0;
        bool m_Vsync = false;
        UINT m_SwapChainFlags = 0;
        bool m_Hdr = false;
        void CreateViews(const D3D12Device& device);
    };
}
