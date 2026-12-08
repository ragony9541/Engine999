#pragma once

#include "Engine/renderer/D3D12/D3D12Device.h"
#include <d3d11.h>
#include <memory>
#include <utility>
#include <vector>

namespace e999
{
    struct HdrImage;
    // Sky / HDRI image based lighting: GGX radiance cube, irradiance cube and BRDF LUT. Filtering runs on the
    // CPU; the cubes are uploaded for the device's backend (D3D12 resources or D3D11 shader resource views).
    class EnvironmentMap
    {
    public:
        explicit EnvironmentMap(const GraphicsDevice& device);
        void BuildLocalReflection(const GraphicsDevice& device, const HdrImage& image);
        void SetLocalEnabled(bool enabled) { m_UseLocal = enabled && (m_LocalRadiance != nullptr || m_D3D11LocalRadiance != nullptr); }
        bool IsLocalEnabled() const { return m_UseLocal; }
        void SetLocalCubemap(Microsoft::WRL::ComPtr<ID3D12Resource> resource)
        { m_LocalRadiance = std::move(resource); m_UseLocal = m_LocalRadiance != nullptr; }
        // D3D11: a GPU-filtered radiance cube (dynamic reflection probe).
        void SetD3D11LocalCubemap(Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view)
        { m_D3D11LocalRadiance = std::move(view); m_UseLocal = m_D3D11LocalRadiance != nullptr; }
        bool HasHdri() const { return m_HdriRadiance != nullptr || m_D3D11HdriRadiance != nullptr; }
        bool IsHdriEnabled() const { return m_UseHdri; }
        void SetHdriEnabled(bool enabled) { m_HdriWanted = enabled; m_UseHdri = enabled && HasHdri(); }
        // Replaces the HDRI panorama (nullptr = built-in Studio.hdr): a project HDRI or the raster
        // physical sky. CPU filtering (~0.1 s); the GPU must not be using the previous cubes.
        void SetImage(const GraphicsDevice& device, const HdrImage* image);
        void CreateViews(ID3D12Device* device, D3D12_CPU_DESCRIPTOR_HANDLE handle, UINT stride) const;
        // D3D11: the radiance cube, irradiance cube and BRDF LUT views for t5..t7 (current choice of
        // local / HDRI / procedural sky).
        void GetD3D11Views(ID3D11ShaderResourceView* views[3]) const;

    private:
        struct Uploaded { Microsoft::WRL::ComPtr<ID3D12Resource> d3d12; Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> d3d11; };
        static Uploaded Upload(const GraphicsDevice& device, UINT size, UINT faces, UINT mipCount, const std::vector<std::vector<float>>& data);
        void BuildHdri(const GraphicsDevice& device, const HdrImage& image);
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_D3D11LocalRadiance, m_D3D11HdriRadiance, m_D3D11HdriIrradiance;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_D3D11Radiance, m_D3D11Irradiance, m_D3D11Brdf;
        std::shared_ptr<HdrImage> m_Default;
        bool m_UseHdri = false, m_UseLocal = false, m_HdriWanted = true;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_LocalRadiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_HdriRadiance, m_HdriIrradiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Radiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Irradiance;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Brdf;
    };
}
