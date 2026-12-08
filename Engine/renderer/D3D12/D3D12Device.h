#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include "Engine/renderer/GraphicsDevice.h"

namespace e999
{
    class D3D12Dlss;
    class D3D12Device : public GraphicsDevice
    {
    public:
        explicit D3D12Device(bool enableDlss=false);~D3D12Device() override;
        GraphicsBackend Backend() const override { return GraphicsBackend::D3D12; }
        // A renderer interface's device, which must be this backend's.
        static const D3D12Device& From(const GraphicsDevice& device);
        // Experimental RTX Neural Shading: the device comes from the bundled DirectX Agility 1.721.3-preview
        // runtime (bin/D3D12Preview) with experimental shader models (Windows Developer Mode required).
        // DLSS is not used on such a device. Falls back to the normal runtime; NeuralMessage says why.
        D3D12Device(bool enableDlss,bool neuralPreview,bool debugLayer=false);
        bool NeuralPreview()const{return m_NeuralPreview;}
        const std::string& NeuralMessage()const{return m_NeuralMessage;}
        D3D12Dlss* Dlss()const{return m_Dlss.get();}
        D3D12_RAYTRACING_TIER GetRaytracingTier() const { return m_RaytracingTier; }
        bool SupportsRaytracing() const { return m_RaytracingTier != D3D12_RAYTRACING_TIER_NOT_SUPPORTED; }

        D3D12Device(const D3D12Device&) = delete;
        D3D12Device& operator=(const D3D12Device&) = delete;

        IDXGIFactory6* GetFactory() const
        {
            return m_Factory.Get();
        }

        ID3D12CommandQueue* GetCommandQueue() const
        {
            return m_CommandQueue.Get();
        }

        ID3D12Device* GetDevice() const
        {
            return m_Device.Get();
        }
        // Local (dedicated) video memory this process uses and the OS budget for it, in bytes;
        // {0, 0} when the adapter cannot report it.
        struct VideoMemory { std::uint64_t usage = 0, budget = 0; };
        VideoMemory QueryVideoMemory() const;
        // Facts about the GPU the device was created on (read after selection; never used to choose it).
        // uma: integrated graphics sharing system memory.
        struct AdapterInfo { unsigned vendorId = 0, deviceId = 0; std::uint64_t dedicatedBytes = 0, sharedBytes = 0; bool uma = false; std::string name; };
        const AdapterInfo& Adapter() const { return m_AdapterInfo; }

    private:
        AdapterInfo m_AdapterInfo;
        std::unique_ptr<D3D12Dlss> m_Dlss;bool m_NeuralPreview=false;std::string m_NeuralMessage;
        bool CreatePreviewDevice(bool debugLayer);void FinishDevice(const DXGI_ADAPTER_DESC1& description);
        D3D12_RAYTRACING_TIER m_RaytracingTier = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
        Microsoft::WRL::ComPtr<IDXGIFactory6> m_Factory;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> m_Adapter;
        Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_CommandQueue;
    };
}