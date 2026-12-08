#include "D3D11SwapChain.h"
#include "Engine/core/Log.h"
#include <stdexcept>

namespace e999
{
    D3D11SwapChain::D3D11SwapChain(const D3D11Device& device, HWND windowHandle) : m_Device(device)
    {
        RECT client{};
        if (!GetClientRect(windowHandle, &client)) throw std::runtime_error("Window size query failed.");
        if (client.right <= client.left || client.bottom <= client.top) throw std::runtime_error("Invalid swap chain size.");
        m_Width = UINT(client.right - client.left);
        m_Height = UINT(client.bottom - client.top);

        DXGI_SWAP_CHAIN_DESC1 description{};
        description.Width = m_Width;
        description.Height = m_Height;
        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount = BufferCount;
        description.Scaling = DXGI_SCALING_STRETCH;
        description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        BOOL tearing = FALSE;
        if (SUCCEEDED(device.GetFactory()->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))) && tearing)
            m_Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        description.Flags = m_Flags;

        Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain;
        if (FAILED(device.GetFactory()->CreateSwapChainForHwnd(device.GetDevice(), windowHandle, &description, nullptr, nullptr, swapChain.GetAddressOf())))
            throw std::runtime_error("D3D11 swap chain creation failed.");
        if (FAILED(swapChain.As(&m_SwapChain))) throw std::runtime_error("IDXGISwapChain3 interface unavailable.");
        if (FAILED(device.GetFactory()->MakeWindowAssociation(windowHandle, DXGI_MWA_NO_ALT_ENTER))) throw std::runtime_error("Window association failed.");
        CreateViews();
        Log::Info("D3D11 swap chain created. Back buffers: 3");
    }

    void D3D11SwapChain::CreateViews()
    {
        m_Rtv.Reset();
        m_BackBuffer.Reset();
        if (FAILED(m_SwapChain->GetBuffer(0, IID_PPV_ARGS(m_BackBuffer.GetAddressOf())))) throw std::runtime_error("Back buffer retrieval failed.");
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        view.Format = Format();
        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        if (FAILED(m_Device.GetDevice()->CreateRenderTargetView(m_BackBuffer.Get(), &view, m_Rtv.GetAddressOf())))
            throw std::runtime_error("Back buffer view creation failed.");
        D3D11_TEXTURE2D_DESC desc{};
        m_BackBuffer->GetDesc(&desc);
        m_Width = desc.Width;
        m_Height = desc.Height;
    }

    void D3D11SwapChain::Resize(UINT width, UINT height)
    {
        if (!width || !height) throw std::invalid_argument("Invalid swap chain size.");
        m_Rtv.Reset();
        m_BackBuffer.Reset();
        // Every reference to the old buffers must be gone (the immediate context may still bind them).
        m_Device.GetContext()->OMSetRenderTargets(0, nullptr, nullptr);
        m_Device.GetContext()->ClearState();
        m_Device.GetContext()->Flush();
        if (FAILED(m_SwapChain->ResizeBuffers(BufferCount, width, height, Format(), m_Flags)))
            throw std::runtime_error("Swap chain resize failed.");
        CreateViews();
    }

    void D3D11SwapChain::SetHdr(bool enabled)
    {
        if (enabled == m_Hdr) return;
        m_Rtv.Reset();
        m_BackBuffer.Reset();
        m_Device.GetContext()->ClearState();
        m_Device.GetContext()->Flush();
        m_Hdr = enabled;
        DXGI_SWAP_CHAIN_DESC1 current{};
        m_SwapChain->GetDesc1(&current);
        if (FAILED(m_SwapChain->ResizeBuffers(BufferCount, current.Width, current.Height, Format(), m_Flags)))
            throw std::runtime_error("Swap chain HDR format change failed.");
        const auto space = enabled ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        UINT support = 0;
        if (FAILED(m_SwapChain->CheckColorSpaceSupport(space, &support)) || !(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) || FAILED(m_SwapChain->SetColorSpace1(space)))
        {
            if (enabled)
            {
                m_Hdr = false;
                m_SwapChain->ResizeBuffers(BufferCount, current.Width, current.Height, Format(), m_Flags);
                CreateViews();
                throw std::runtime_error("The display does not accept scRGB HDR output.");
            }
        }
        CreateViews();
    }

    bool D3D11SwapChain::DisplayHdr(float* peakNits) const
    {
        Microsoft::WRL::ComPtr<IDXGIOutput> output;
        Microsoft::WRL::ComPtr<IDXGIOutput6> output6;
        if (FAILED(m_SwapChain->GetContainingOutput(&output)) || FAILED(output.As(&output6))) return false;
        DXGI_OUTPUT_DESC1 desc{};
        if (FAILED(output6->GetDesc1(&desc))) return false;
        if (peakNits) *peakNits = desc.MaxLuminance;
        return desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    }

    void D3D11SwapChain::Present()
    {
        const UINT flags = !m_Vsync && m_Flags ? DXGI_PRESENT_ALLOW_TEARING : 0;
        if (FAILED(m_SwapChain->Present(m_Vsync ? 1 : 0, flags))) throw std::runtime_error("Swap chain presentation failed.");
    }
}
