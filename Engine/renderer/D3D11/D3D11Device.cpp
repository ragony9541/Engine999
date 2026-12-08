#include "D3D11Device.h"
#include "Engine/core/Log.h"

#include <iterator>
#include <stdexcept>
#include <string>

namespace e999
{
    const D3D11Device& D3D11Device::From(const GraphicsDevice& device)
    {
        if (device.Backend() != GraphicsBackend::D3D11) throw std::invalid_argument("A D3D11 renderer was given a device of another graphics API.");
        return static_cast<const D3D11Device&>(device);
    }

    D3D11Device::D3D11Device(bool debugLayer)
    {
        if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(m_Factory.GetAddressOf())))) throw std::runtime_error("DXGI factory creation failed.");
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        // Same order as D3D12Device: high-performance GPU first, software adapters skipped.
        for (UINT index = 0;; ++index)
        {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            const HRESULT result = m_Factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(adapter.GetAddressOf()));
            if (result == DXGI_ERROR_NOT_FOUND) break;
            if (FAILED(result)) throw std::runtime_error("GPU enumeration failed.");
            DXGI_ADAPTER_DESC1 description{};
            if (FAILED(adapter->GetDesc1(&description))) throw std::runtime_error("GPU description query failed.");
            if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
            if (debugLayer) flags |= D3D11_CREATE_DEVICE_DEBUG;
            HRESULT created = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels, UINT(std::size(levels)),
                D3D11_SDK_VERSION, m_Device.ReleaseAndGetAddressOf(), &m_FeatureLevel, m_Context.ReleaseAndGetAddressOf());
            if (FAILED(created) && debugLayer) // SDK layers not installed
                created = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags & ~UINT(D3D11_CREATE_DEVICE_DEBUG), levels, UINT(std::size(levels)),
                    D3D11_SDK_VERSION, m_Device.ReleaseAndGetAddressOf(), &m_FeatureLevel, m_Context.ReleaseAndGetAddressOf());
            if (FAILED(created)) continue;
            m_Adapter = adapter;
            char name[512]{};
            if (WideCharToMultiByte(CP_UTF8, 0, description.Description, -1, name, sizeof(name), nullptr, nullptr) > 0) m_AdapterInfo.name = name;
            m_AdapterInfo.vendorId = description.VendorId; m_AdapterInfo.deviceId = description.DeviceId;
            m_AdapterInfo.dedicatedBytes = description.DedicatedVideoMemory; m_AdapterInfo.sharedBytes = description.SharedSystemMemory;
            m_AdapterInfo.luid = (std::uint64_t(std::uint32_t(description.AdapterLuid.HighPart)) << 32) | description.AdapterLuid.LowPart;
            D3D11_FEATURE_DATA_D3D11_OPTIONS2 options2{};
            if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &options2, sizeof(options2)))) m_AdapterInfo.uma = options2.UnifiedMemoryArchitecture != FALSE;
            Log::Info(("Selected GPU: " + m_AdapterInfo.name).c_str());
            Log::Info(("Dedicated video memory: " + std::to_string(description.DedicatedVideoMemory / (1024ULL * 1024ULL * 1024ULL)) + " GiB").c_str());
            Log::Info(m_FeatureLevel >= D3D_FEATURE_LEVEL_11_1 ? "D3D11 device created (feature level 11_1)." : "D3D11 device created (feature level 11_0).");
            return;
        }
        throw std::runtime_error("No compatible D3D11 GPU found (feature level 11_0 or newer).");
    }

    GraphicsDevice::VideoMemory D3D11Device::QueryVideoMemory() const
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (!m_Adapter || FAILED(m_Adapter.As(&adapter)) || FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) return {};
        return {info.CurrentUsage, info.Budget};
    }
}
