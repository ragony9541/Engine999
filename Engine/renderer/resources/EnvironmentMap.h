#pragma once

#include "Engine/renderer/D3D12/D3D12Device.h"
#include <memory>
#include <utility>

namespace e999
{
    struct HdrImage;
    class EnvironmentMap
    {
    public:
        explicit EnvironmentMap(const D3D12Device& device);
        void BuildLocalReflection(const D3D12Device& device, const HdrImage& image);
        void SetLocalEnabled(bool enabled) { m_UseLocal = enabled && m_LocalRadiance != nullptr; }
        bool IsLocalEnabled() const { return m_UseLocal; }
        void SetLocalCubemap(Microsoft::WRL::ComPtr<ID3D12Resource> resource)
        { m_LocalRadiance = std::move(resource); m_UseLocal = m_LocalRadiance != nullptr; }
        bool HasHdri() const { return m_HdriRadiance != nullptr; }
        bool IsHdriEnabled() const { return m_UseHdri; }
        void SetHdriEnabled(bool enabled) { m_HdriWanted = enabled; m_UseHdri = enabled && HasHdri(); }
        // Replaces the HDRI panorama (nullptr = built-in Studio.hdr): a project HDRI or the raster
        // physical sky. CPU filtering (~0.1 s); the GPU must not be using the previous cubes.
        void SetImage(const D3D12Device& device, const HdrImage* image);
        void CreateViews(ID3D12Device* device, D3D12_CPU_DESCRIPTOR_HANDLE handle, UINT stride) const;

    private:
        void BuildHdri(const D3D12Device& device, const HdrImage& image);
        std::shared_ptr<HdrImage> m_Default;
        bool m_UseHdri = false, m_UseLocal = false, m_HdriWanted = true;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_LocalRadiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_HdriRadiance, m_HdriIrradiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Radiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Irradiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Brdf;
    };
}
