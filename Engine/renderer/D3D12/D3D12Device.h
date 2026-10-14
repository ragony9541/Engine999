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

namespace e999
{
    class D3D12Dlss;
    class D3D12Device
    {
    public:
        explicit D3D12Device(bool enableDlss=false);~D3D12Device();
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

    private:
        std::unique_ptr<D3D12Dlss> m_Dlss;
        D3D12_RAYTRACING_TIER m_RaytracingTier = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
        Microsoft::WRL::ComPtr<IDXGIFactory6> m_Factory;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> m_Adapter;
        Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_CommandQueue;
    };
}