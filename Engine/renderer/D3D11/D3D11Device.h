#pragma once
// D3D11 backend device (V4): for GPUs without D3D12 feature level 12_0 (Kepler, Haswell / Broadwell graphics,
// GCN 1.0, TeraScale) and unstable D3D12 drivers. Feature level 11_0 or 11_1 (SM 5.0, CS 5.0); the adapter is
// chosen exactly as D3D12Device chooses it (high-performance GPU first, software adapters skipped).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include "Engine/renderer/GraphicsDevice.h"

namespace e999
{
    class D3D11Device : public GraphicsDevice
    {
    public:
        // debugLayer: D3D11_CREATE_DEVICE_DEBUG when the SDK layers are installed.
        explicit D3D11Device(bool debugLayer = false);
        D3D11Device(const D3D11Device&) = delete;
        D3D11Device& operator=(const D3D11Device&) = delete;
        GraphicsBackend Backend() const override { return GraphicsBackend::D3D11; }
        // A renderer interface's device, which must be this backend's.
        static const D3D11Device& From(const GraphicsDevice& device);

        IDXGIFactory6* GetFactory() const { return m_Factory.Get(); }
        ID3D11Device* GetDevice() const { return m_Device.Get(); }
        // The immediate context: D3D11 records and submits on one thread (the render thread).
        ID3D11DeviceContext* GetContext() const { return m_Context.Get(); }
        D3D_FEATURE_LEVEL GetFeatureLevel() const { return m_FeatureLevel; }
        struct AdapterInfo { unsigned vendorId = 0, deviceId = 0; std::uint64_t dedicatedBytes = 0, sharedBytes = 0; std::string name; };
        const AdapterInfo& Adapter() const { return m_AdapterInfo; }

    private:
        Microsoft::WRL::ComPtr<IDXGIFactory6> m_Factory;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> m_Adapter;
        Microsoft::WRL::ComPtr<ID3D11Device> m_Device;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_Context;
        D3D_FEATURE_LEVEL m_FeatureLevel = D3D_FEATURE_LEVEL_11_0;
        AdapterInfo m_AdapterInfo;
    };
}
