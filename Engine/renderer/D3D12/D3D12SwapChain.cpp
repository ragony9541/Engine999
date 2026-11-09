#include "D3D12SwapChain.h"
#include "D3D12Dlss.h"

#include "Engine/core/Log.h"

#include <stdexcept>

namespace e999
{
    void D3D12SwapChain::Resize(const D3D12Device& device, UINT width, UINT height)
    {
        if(device.Dlss())device.Dlss()->DisableGeneration();
        if (!width || !height) throw std::invalid_argument("Invalid swap chain size.");
        for (auto& buffer : m_BackBuffers) buffer.Reset();
        if (FAILED(m_SwapChain->ResizeBuffers(BufferCount, width, height, Format(), m_SwapChainFlags)))
            throw std::runtime_error("Swap chain resize failed.");
        CreateViews(device);
    }
    void D3D12SwapChain::CreateViews(const D3D12Device& device)
    {
        auto handle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_RENDER_TARGET_VIEW_DESC view{};
        view.Format = m_Hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        for (auto& buffer : m_BackBuffers)
        {
            if (FAILED(m_SwapChain->GetBuffer(static_cast<UINT>(&buffer - m_BackBuffers),
                IID_PPV_ARGS(buffer.GetAddressOf()))))
                throw std::runtime_error("Resized back buffer retrieval failed.");
            device.GetDevice()->CreateRenderTargetView(buffer.Get(), &view, handle);
            handle.ptr += m_RtvDescriptorSize;
        }
    }
    void D3D12SwapChain::SetHdr(const D3D12Device& device, bool enabled)
    {
        if (enabled == m_Hdr) return;
        if (device.Dlss()) device.Dlss()->DisableGeneration();
        for (auto& buffer : m_BackBuffers) buffer.Reset();
        m_Hdr = enabled;
        // Explicit size: the Streamline (DLSS frame generation) swap chain proxy recreates its buffers with the
        // literal 0 x 0 instead of keeping the window size, which removed the device on the first HDR switch.
        DXGI_SWAP_CHAIN_DESC1 current{}; m_SwapChain->GetDesc1(&current);
        if (FAILED(m_SwapChain->ResizeBuffers(BufferCount, current.Width, current.Height, Format(), m_SwapChainFlags)))
            throw std::runtime_error("Swap chain HDR format change failed.");
        const auto space = enabled ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        UINT support = 0;
        if (FAILED(m_SwapChain->CheckColorSpaceSupport(space, &support)) || !(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) || FAILED(m_SwapChain->SetColorSpace1(space)))
        {
            if (enabled) { m_Hdr = false; m_SwapChain->ResizeBuffers(BufferCount, current.Width, current.Height, Format(), m_SwapChainFlags); CreateViews(device); throw std::runtime_error("The display does not accept scRGB HDR output."); }
        }
        CreateViews(device);
    }
    bool D3D12SwapChain::DisplayHdr(float* peakNits) const
    {
        Microsoft::WRL::ComPtr<IDXGIOutput> output; Microsoft::WRL::ComPtr<IDXGIOutput6> output6;
        if (FAILED(m_SwapChain->GetContainingOutput(&output)) || FAILED(output.As(&output6))) return false;
        DXGI_OUTPUT_DESC1 desc{}; if (FAILED(output6->GetDesc1(&desc))) return false;
        if (peakNits) *peakNits = desc.MaxLuminance;
        return desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    }
    ID3D12Resource* D3D12SwapChain::GetCurrentBackBuffer() const
    {
        const UINT index = m_SwapChain->GetCurrentBackBufferIndex();
        return m_BackBuffers[index].Get();
    }

    D3D12_CPU_DESCRIPTOR_HANDLE D3D12SwapChain::GetCurrentRtv() const
    {
        const UINT index = m_SwapChain->GetCurrentBackBufferIndex();
        auto handle = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(index) * m_RtvDescriptorSize;
        return handle;
    }

    void D3D12SwapChain::Present()
    {
        const UINT flags = !m_Vsync && m_SwapChainFlags ? DXGI_PRESENT_ALLOW_TEARING : 0;
        if (FAILED(m_SwapChain->Present(m_Vsync ? 1 : 0, flags)))
        {
            throw std::runtime_error("Swap chain presentation failed.");
        }
    }

    D3D12SwapChain::D3D12SwapChain(
        const D3D12Device& device,
        HWND windowHandle,bool nativePresentation
    )
    {
        RECT clientRect{};

        if (!GetClientRect(windowHandle, &clientRect))
        {
            throw std::runtime_error("Window size query failed.");
        }

        const LONG width = clientRect.right - clientRect.left;
        const LONG height = clientRect.bottom - clientRect.top;

        if (width <= 0 || height <= 0)
        {
            throw std::runtime_error("Invalid swap chain size.");
        }

        DXGI_SWAP_CHAIN_DESC1 description{};

        description.Width = static_cast<UINT>(width);
        description.Height = static_cast<UINT>(height);

        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.SampleDesc.Quality = 0;

        description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount = BufferCount;

        description.Scaling = DXGI_SCALING_STRETCH;
        description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        BOOL tearing = FALSE;
        if (SUCCEEDED(device.GetFactory()->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,&tearing,sizeof(tearing))) && tearing)
            m_SwapChainFlags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        description.Flags = m_SwapChainFlags;

        Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain;

        Microsoft::WRL::ComPtr<IDXGIFactory6> nativeFactory;Microsoft::WRL::ComPtr<IUnknown> nativeQueue;
        IDXGIFactory6* factory=device.GetFactory();IUnknown* queue=device.GetCommandQueue();
        if(nativePresentation){if(FAILED(CreateDXGIFactory2(0,IID_PPV_ARGS(&nativeFactory))))throw std::runtime_error("Native preview factory unavailable");factory=nativeFactory.Get();nativeQueue=device.Dlss()?device.Dlss()->NativeInterface(device.GetCommandQueue()):Microsoft::WRL::ComPtr<IUnknown>(device.GetCommandQueue());queue=nativeQueue.Get();}
        HRESULT result = factory->CreateSwapChainForHwnd(
            queue,
            windowHandle,
            &description,
            nullptr,
            nullptr,
            swapChain.GetAddressOf()
        );

        if (FAILED(result))
        {
            throw std::runtime_error("Swap chain creation failed.");
        }

        result = swapChain.As(&m_SwapChain);

        if (FAILED(result))
        {
            throw std::runtime_error(
                "IDXGISwapChain3 interface unavailable."
            );
        }

        result = device.GetFactory()->MakeWindowAssociation(
            windowHandle,
            DXGI_MWA_NO_ALT_ENTER
        );

        if (FAILED(result))
        {
            throw std::runtime_error("Window association failed.");
        }

        for (UINT i = 0; i < BufferCount; ++i)
        {
            result = m_SwapChain->GetBuffer(
                i,
                IID_PPV_ARGS(m_BackBuffers[i].GetAddressOf())
            );

            if (FAILED(result))
            {
                throw std::runtime_error("Back buffer retrieval failed.");
            }
        }
        D3D12_DESCRIPTOR_HEAP_DESC heapDescription{};
        heapDescription.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDescription.NumDescriptors = BufferCount;
        heapDescription.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        heapDescription.NodeMask = 0;

        result = device.GetDevice()->CreateDescriptorHeap(
            &heapDescription,
            IID_PPV_ARGS(m_RtvHeap.GetAddressOf())
        );

        if (FAILED(result))
        {
            throw std::runtime_error("RTV descriptor heap creation failed.");
        }

        m_RtvDescriptorSize =
            device.GetDevice()->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_RTV
            );

        D3D12_RENDER_TARGET_VIEW_DESC rtvDescription{};
        rtvDescription.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        rtvDescription.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle =
            m_RtvHeap->GetCPUDescriptorHandleForHeapStart();

        for (UINT i = 0; i < BufferCount; ++i)
        {
            device.GetDevice()->CreateRenderTargetView(
                m_BackBuffers[i].Get(),
                &rtvDescription,
                rtvHandle
            );

            rtvHandle.ptr += m_RtvDescriptorSize;
        }

        Log::Info("D3D12 RTVs created. Count: 3");

        Log::Info("D3D12 swap chain created. Back buffers: 3");
    }
}

