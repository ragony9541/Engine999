// D3D11 reflection probes (V4 D3D11 plan step 3d-4), the D3D11 side of D3D12ReflectionProbe.cpp:
// - CaptureReflectionProbe: six 256 x 256 faces rendered by a capture pipeline (linear HDR, no post), read back and
//   filtered on the CPU (EnvironmentMap::BuildLocalReflection).
// - Dynamic probe: one face per call while asynchronous (all six otherwise) into a staging cube, then ProbeFilterPS
//   GGX-filters 9 mips into the cube that is not published; the scene or the object's probe switches to it.
#include "D3D11Pipeline.h"
#include "Engine/renderer/resources/HdrImage.h"
#include "Engine/world/Scene.h"

#include <DirectXPackedVector.h>
#include <algorithm>
#include <memory>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>

namespace e999
{
    namespace
    {
        constexpr UINT ProbeSize = 256, ProbeMips = 9;
        void Check(HRESULT result, const char* message)
        {
            if (FAILED(result)) throw std::runtime_error(std::string(message) + " (D3D11)");
        }
        bool InsideBounds(const DirectX::XMFLOAT3& p, const DirectX::XMFLOAT3& lo, const DirectX::XMFLOAT3& hi)
        {
            const auto axis = [](float v, float a, float b) { return std::isfinite(v) && std::isfinite(a) && std::isfinite(b) && a < v && v < b; };
            return axis(p.x, lo.x, hi.x) && axis(p.y, lo.y, hi.y) && axis(p.z, lo.z, hi.z);
        }
        // The objects a probe sees: scene probes skip objects hidden from probes, object probes skip their own objects.
        Scene ProbeScene(const Scene& scene, int probeIndex)
        {
            Scene room;
            for (const auto& object : scene.GetObjects())
                if (probeIndex < 0 ? object.visibleInReflectionProbe : object.reflectionProbe != probeIndex) room.Add(object);
            for (const auto& light : scene.GetLights()) room.AddLight(light);
            for (const auto& decal : scene.GetDecals()) room.AddDecal(decal);
            return room;
        }
        Microsoft::WRL::ComPtr<ID3D11Texture2D> HdrTexture(ID3D11Device* device, UINT slices, UINT mips, UINT bind, UINT misc)
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = desc.Height = ProbeSize;
            desc.MipLevels = mips;
            desc.ArraySize = slices;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1;
            desc.BindFlags = bind;
            desc.MiscFlags = misc;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            Check(device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf()), "Reflection probe texture creation failed.");
            return texture;
        }
    }

    struct D3D11Pipeline::DynamicProbe
    {
        DirectX::XMFLOAT3 position{}, minimum{}, maximum{};
        int index = -1;
        UINT face = 0, published = 0;
        Scene snapshot;
        std::unique_ptr<D3D11Pipeline> capture;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> target, staging, cubes[2];
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> targetRtv;
        std::vector<Microsoft::WRL::ComPtr<ID3D11RenderTargetView>> cubeRtvs[2]; // face * mips + mip
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> stagingSrv, cubeSrvs[2];
        Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    };

    const EnvironmentMap* D3D11Pipeline::EnvironmentOf(const SceneObject& object) const
    {
        if (m_Environment.IsLocalEnabled() && object.reflectionProbe >= 0 && static_cast<std::size_t>(object.reflectionProbe) < m_ObjectProbes.size()
            && m_ObjectProbes[object.reflectionProbe])
            return m_ObjectProbes[object.reflectionProbe].get();
        return &m_Environment;
    }

    void D3D11Pipeline::CaptureReflectionProbe(const GraphicsDevice& graphicsDevice, const Scene& scene, const DirectX::XMFLOAT3& position,
        const DirectX::XMFLOAT3& minimum, const DirectX::XMFLOAT3& maximum, int probeIndex)
    {
        using namespace DirectX;
        const auto& device = D3D11Device::From(graphicsDevice);
        if (!InsideBounds(position, minimum, maximum)) throw std::invalid_argument("Reflection probe must be inside finite bounds.");
        if (probeIndex < -1 || probeIndex > 63) throw std::invalid_argument("Reflection probe index is out of range.");
        const Scene room = ProbeScene(scene, probeIndex);
        D3D11Pipeline capture(device, ProbeSize, ProbeSize, &m_Environment);
        capture.m_ProbeCapture = true;
        capture.SetLocalReflectionEnabled(false);
        capture.SetSceneLighting(m_EnvironmentIntensity, m_SunIntensity);
        capture.SetTaaEnabled(false); capture.SetSsrEnabled(false); capture.SetSsaoEnabled(false);
        capture.SetFogEnabled(false); capture.SetAutoExposureEnabled(false); capture.SetBloomEnabled(false);
        const auto target = HdrTexture(m_Device, 1, 1, D3D11_BIND_RENDER_TARGET, 0);
        ComPtr<ID3D11RenderTargetView> rtv;
        Check(m_Device->CreateRenderTargetView(target.Get(), nullptr, rtv.GetAddressOf()), "Reflection probe target view creation failed.");
        D3D11_TEXTURE2D_DESC desc{};
        target->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> readback;
        Check(m_Device->CreateTexture2D(&desc, nullptr, readback.GetAddressOf()), "Reflection probe readback creation failed.");
        std::array<std::vector<float>, 6> faces;
        for (unsigned face = 0; face < 6; ++face)
        {
            XMFLOAT4X4 viewProjection;
            XMStoreFloat4x4(&viewProjection, ProbeFaceView(position, face) * XMMatrixPerspectiveFovLH(XM_PIDIV2, 1, .1f, 100));
            capture.DrawScene(rtv.Get(), room, viewProjection, position);
            m_Context->CopyResource(readback.Get(), target.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            Check(m_Context->Map(readback.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Reflection probe readback failed.");
            faces[face].resize(std::size_t(ProbeSize) * ProbeSize * 3);
            for (UINT y = 0; y < ProbeSize; ++y)
            {
                const auto* row = reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch);
                for (UINT x = 0; x < ProbeSize; ++x)
                    for (UINT c = 0; c < 3; ++c) faces[face][(y * ProbeSize + x) * 3 + c] = PackedVector::XMConvertHalfToFloat(row[x * 4 + c]);
            }
            m_Context->Unmap(readback.Get(), 0);
        }
        HdrImage panorama;
        CubeFacesToPanorama(faces, ProbeSize, panorama);
        if (probeIndex < 0)
        {
            m_Environment.BuildLocalReflection(device, panorama);
            m_ProbePosition = position; m_ProbeMinimum = minimum; m_ProbeMaximum = maximum;
        }
        else
        {
            auto probe = std::make_shared<EnvironmentMap>(m_Environment);
            probe->BuildLocalReflection(device, panorama);
            if (m_ObjectProbes.size() <= static_cast<std::size_t>(probeIndex)) m_ObjectProbes.resize(probeIndex + 1);
            m_ObjectProbes[probeIndex] = std::move(probe);
        }
        ResetTaaHistory();
    }

    void D3D11Pipeline::ConfigureDynamicProbe(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum,
        const DirectX::XMFLOAT3& maximum, int probeIndex)
    {
        if (probeIndex < -1 || probeIndex > 63 || !InsideBounds(position, minimum, maximum))
            throw std::invalid_argument("Invalid dynamic reflection probe bounds/index.");
        auto probe = std::make_shared<DynamicProbe>();
        probe->position = position; probe->minimum = minimum; probe->maximum = maximum; probe->index = probeIndex;
        m_DynamicProbe = std::move(probe);
        m_DynamicProbeUpdates = 0;
    }

    void D3D11Pipeline::UpdateDynamicProbe(const GraphicsDevice& graphicsDevice, const Scene& scene, bool asynchronous)
    {
        using namespace DirectX;
        if (!m_DynamicProbeEnabled || !m_DynamicProbe) return;
        const auto& device = D3D11Device::From(graphicsDevice);
        auto& probe = *m_DynamicProbe;
        if (!probe.capture)
        {
            probe.capture = std::make_unique<D3D11Pipeline>(device, ProbeSize, ProbeSize, &m_Environment);
            auto& capture = *probe.capture;
            capture.m_ProbeCapture = true;
            capture.SetLocalReflectionEnabled(false);
            capture.SetTaaEnabled(false); capture.SetSsrEnabled(false); capture.SetSsaoEnabled(false);
            capture.SetFogEnabled(false); capture.SetAutoExposureEnabled(false); capture.SetBloomEnabled(false);
            probe.target = HdrTexture(m_Device, 1, 1, D3D11_BIND_RENDER_TARGET, 0);
            Check(m_Device->CreateRenderTargetView(probe.target.Get(), nullptr, probe.targetRtv.GetAddressOf()), "Probe target view creation failed.");
            probe.staging = HdrTexture(m_Device, 6, 1, D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_TEXTURECUBE);
            Check(m_Device->CreateShaderResourceView(probe.staging.Get(), nullptr, probe.stagingSrv.GetAddressOf()), "Probe staging view creation failed.");
            for (unsigned c = 0; c < 2; ++c)
            {
                probe.cubes[c] = HdrTexture(m_Device, 6, ProbeMips, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_TEXTURECUBE);
                Check(m_Device->CreateShaderResourceView(probe.cubes[c].Get(), nullptr, probe.cubeSrvs[c].GetAddressOf()), "Probe cube view creation failed.");
                probe.cubeRtvs[c].resize(6 * ProbeMips);
                for (UINT face = 0; face < 6; ++face)
                    for (UINT mip = 0; mip < ProbeMips; ++mip)
                    {
                        D3D11_RENDER_TARGET_VIEW_DESC view{};
                        view.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                        view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
                        view.Texture2DArray.MipSlice = mip;
                        view.Texture2DArray.FirstArraySlice = face;
                        view.Texture2DArray.ArraySize = 1;
                        Check(m_Device->CreateRenderTargetView(probe.cubes[c].Get(), &view, probe.cubeRtvs[c][face * ProbeMips + mip].GetAddressOf()), "Probe cube target view creation failed.");
                    }
            }
            D3D11_BUFFER_DESC constants{};
            constants.ByteWidth = 80;
            constants.Usage = D3D11_USAGE_DYNAMIC;
            constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            constants.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            Check(m_Device->CreateBuffer(&constants, nullptr, probe.constants.GetAddressOf()), "Probe constant buffer creation failed.");
        }
        if (probe.face == 0)
        {
            probe.snapshot = ProbeScene(scene, probe.index);
            auto& capture = *probe.capture;
            capture.SetSceneLighting(m_EnvironmentIntensity, m_SunIntensity);
            capture.SetHdriEnabled(m_Environment.IsHdriEnabled());
            capture.SetWindEnabled(m_WindEnabled);
            capture.SetSubsurfaceEnabled(m_SubsurfaceEnabled);
            capture.SetDecalsEnabled(m_DecalsEnabled);
            capture.SetOrderIndependentTransparency(m_OitEnabled);
            capture.m_WindTime = m_WindTime;
        }
        const auto perspective = XMMatrixPerspectiveFovLH(XM_PIDIV2, 1, .1f, 300);
        // One face per call (as D3D12); the sixth call also filters when synchronous, asynchronous filtering takes two
        // more calls of three faces each.
        if (probe.face < 6)
        {
            XMFLOAT4X4 viewProjection;
            XMStoreFloat4x4(&viewProjection, ProbeFaceView(probe.position, probe.face) * perspective);
            probe.capture->DrawScene(probe.targetRtv.Get(), probe.snapshot, viewProjection, probe.position);
            m_Context->CopySubresourceRegion(probe.staging.Get(), D3D11CalcSubresource(0, probe.face, 1), 0, 0, 0, probe.target.Get(), 0, nullptr);
            ++probe.face;
            if (asynchronous || probe.face < 6) return;
        }
        const UINT firstFace = asynchronous ? (probe.face - 6) * 3 : 0;
        const UINT endFace = asynchronous ? firstFace + 3 : 6;
        const UINT output = 1 - probe.published;
        // Mip 0 is the capture itself; mips 1.. are GGX lobes of rising roughness (ProbeFilterPS reads the staging cube).
        ID3D11ShaderResourceView* none[3]{};
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        m_Context->PSSetShaderResources(5, 3, none);
        for (UINT face = firstFace; face < endFace; ++face)
            m_Context->CopySubresourceRegion(probe.cubes[output].Get(), D3D11CalcSubresource(0, face, ProbeMips), 0, 0, 0,
                probe.staging.Get(), D3D11CalcSubresource(0, face, 1), nullptr);
        ID3D11ShaderResourceView* source = probe.stagingSrv.Get();
        m_Context->PSSetShaderResources(5, 1, &source);
        ID3D11SamplerState* clamp = m_LinearClamp.Get();
        m_Context->PSSetSamplers(2, 1, &clamp);
        ID3D11Buffer* constants = probe.constants.Get();
        m_Context->VSSetConstantBuffers(1, 1, &constants);
        m_Context->PSSetConstantBuffers(1, 1, &constants);
        m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        for (UINT face = firstFace; face < endFace; ++face)
            for (UINT mip = 1; mip < ProbeMips; ++mip)
            {
                struct { XMFLOAT4X4 inverse; XMFLOAT4 camera; } values{};
                XMStoreFloat4x4(&values.inverse, XMMatrixInverse(nullptr, ProbeFaceView({0, 0, 0}, face) * perspective));
                values.camera.w = float(mip) / (ProbeMips - 1);
                D3D11_MAPPED_SUBRESOURCE mapped{};
                Check(m_Context->Map(constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Probe constants map failed.");
                std::memcpy(mapped.pData, &values, sizeof(values));
                m_Context->Unmap(constants, 0);
                const float extent = float(ProbeSize >> mip);
                const D3D11_VIEWPORT viewport{0, 0, extent, extent, 0, 1};
                m_Context->RSSetViewports(1, &viewport);
                ID3D11RenderTargetView* rtv = probe.cubeRtvs[output][face * ProbeMips + mip].Get();
                m_Context->OMSetRenderTargets(1, &rtv, nullptr);
                FullScreen(m_ProbeFilterPs.Get());
            }
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        m_Context->PSSetShaderResources(5, 1, none);
        if (asynchronous) ++probe.face;
        if (endFace < 6) return;
        // Publish the finished cube.
        if (probe.index < 0)
        {
            m_Environment.SetD3D11LocalCubemap(probe.cubeSrvs[output]);
            m_ProbePosition = probe.position; m_ProbeMinimum = probe.minimum; m_ProbeMaximum = probe.maximum;
        }
        else
        {
            if (m_ObjectProbes.size() <= std::size_t(probe.index)) m_ObjectProbes.resize(probe.index + 1);
            if (!m_ObjectProbes[probe.index]) m_ObjectProbes[probe.index] = std::make_shared<EnvironmentMap>(m_Environment);
            m_ObjectProbes[probe.index]->SetD3D11LocalCubemap(probe.cubeSrvs[output]);
            if (!m_Environment.IsLocalEnabled())
            {
                m_Environment.SetD3D11LocalCubemap(probe.cubeSrvs[output]);
                m_ProbePosition = probe.position; m_ProbeMinimum = probe.minimum; m_ProbeMaximum = probe.maximum;
            }
        }
        probe.face = 0;
        probe.published = output;
        ++m_DynamicProbeUpdates;
    }

    // Reflection probe grid (as D3D12ReflectionProbe.cpp): each face is drawn by the capture renderer into `target` and
    // copied into one face of `staging`; after the sixth, ProbeFilterPS writes every face and mip of the slot's cubes.
    struct D3D11Pipeline::ProbeGrid
    {
        std::unique_ptr<D3D11Pipeline> capture;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> target, staging, cubes;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> targetRtv;
        std::vector<Microsoft::WRL::ComPtr<ID3D11RenderTargetView>> cubeRtvs; // (slot * 6 + face) * mips + mip
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> stagingSrv, cubesSrv;
        Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    };

    namespace
    {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> GridTexture(ID3D11Device* device, UINT slices, UINT mips, DXGI_FORMAT format, UINT bind, UINT misc)
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = desc.Height = ProbeGridSize;
            desc.MipLevels = mips;
            desc.ArraySize = slices;
            desc.Format = format;
            desc.SampleDesc.Count = 1;
            desc.BindFlags = bind;
            desc.MiscFlags = misc;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            Check(device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf()), "Reflection probe grid texture creation failed.");
            return texture;
        }
    }

    ID3D11ShaderResourceView* D3D11Pipeline::ProbeGridView() const { return m_ProbeGrid ? m_ProbeGrid->cubesSrv.Get() : nullptr; }

    void D3D11Pipeline::CaptureProbeGridFace(const GraphicsDevice& graphicsDevice, const Scene& scene, unsigned face, const DirectX::XMFLOAT3& position)
    {
        using namespace DirectX;
        const auto& device = D3D11Device::From(graphicsDevice);
        if (!m_ProbeGrid)
        {
            auto grid = std::make_shared<ProbeGrid>();
            grid->capture = std::make_unique<D3D11Pipeline>(device, ProbeGridSize, ProbeGridSize, &m_Environment, true);
            auto& capture = *grid->capture;
            capture.m_ProbeCapture = true;
            capture.SetLocalReflectionEnabled(false);
            capture.SetTaaEnabled(false); capture.SetSsrEnabled(false); capture.SetSsaoEnabled(false);
            capture.SetFogEnabled(false); capture.SetAutoExposureEnabled(false); capture.SetBloomEnabled(false);
            grid->target = GridTexture(m_Device, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET, 0);
            Check(m_Device->CreateRenderTargetView(grid->target.Get(), nullptr, grid->targetRtv.GetAddressOf()), "Probe grid target view creation failed.");
            grid->staging = GridTexture(m_Device, 6, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_TEXTURECUBE);
            Check(m_Device->CreateShaderResourceView(grid->staging.Get(), nullptr, grid->stagingSrv.GetAddressOf()), "Probe grid staging view creation failed.");
            grid->cubes = GridTexture(m_Device, 6 * ProbeGridSlots, ProbeGridMips, DXGI_FORMAT_R11G11B10_FLOAT,
                D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_TEXTURECUBE);
            D3D11_SHADER_RESOURCE_VIEW_DESC array{};
            array.Format = DXGI_FORMAT_R11G11B10_FLOAT;
            array.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
            array.TextureCubeArray.MipLevels = ProbeGridMips;
            array.TextureCubeArray.NumCubes = ProbeGridSlots;
            Check(m_Device->CreateShaderResourceView(grid->cubes.Get(), &array, grid->cubesSrv.GetAddressOf()), "Probe grid cube array view creation failed.");
            grid->cubeRtvs.resize(std::size_t(6) * ProbeGridSlots * ProbeGridMips);
            for (UINT slice = 0; slice < 6 * ProbeGridSlots; ++slice)
                for (UINT mip = 0; mip < ProbeGridMips; ++mip)
                {
                    D3D11_RENDER_TARGET_VIEW_DESC view{};
                    view.Format = DXGI_FORMAT_R11G11B10_FLOAT;
                    view.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
                    view.Texture2DArray.MipSlice = mip;
                    view.Texture2DArray.FirstArraySlice = slice;
                    view.Texture2DArray.ArraySize = 1;
                    Check(m_Device->CreateRenderTargetView(grid->cubes.Get(), &view, grid->cubeRtvs[slice * ProbeGridMips + mip].GetAddressOf()), "Probe grid target view creation failed.");
                }
            D3D11_BUFFER_DESC constants{};
            constants.ByteWidth = 80;
            constants.Usage = D3D11_USAGE_DYNAMIC;
            constants.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            constants.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            Check(m_Device->CreateBuffer(&constants, nullptr, grid->constants.GetAddressOf()), "Probe grid constant buffer creation failed.");
            m_ProbeGrid = std::move(grid);
        }
        auto& grid = *m_ProbeGrid;
        auto& capture = *grid.capture;
        if (face == 0)
        {
            // A probe starts: the capture renderer lights the scene as this one does (sky, sun, baked light, weather).
            capture.SetSceneLighting(m_EnvironmentIntensity, m_SunIntensity);
            capture.SetHdriEnabled(m_Environment.IsHdriEnabled());
            capture.SetWindEnabled(m_WindEnabled); capture.m_WindTime = m_WindTime;
            capture.SetSubsurfaceEnabled(m_SubsurfaceEnabled);
            capture.SetDecalsEnabled(m_DecalsEnabled);
            capture.SetOrderIndependentTransparency(m_OitEnabled);
            capture.SetSun(m_SunDirection, m_SunColor);
            capture.m_Weather = m_Weather; capture.m_NightStars = m_NightStars;
            capture.m_Baked = m_Baked; capture.m_BakedEnabled = m_BakedEnabled;
            capture.m_BakedMinimum = m_BakedMinimum; capture.m_BakedMaximum = m_BakedMaximum;
            std::copy(std::begin(m_BakedCells), std::end(m_BakedCells), capture.m_BakedCells);
        }
        static const XMFLOAT3 directions[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        static const XMFLOAT3 ups[] = {{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
        XMFLOAT4X4 viewProjection;
        XMStoreFloat4x4(&viewProjection, XMMatrixLookToLH(XMLoadFloat3(&position), XMLoadFloat3(&directions[face]), XMLoadFloat3(&ups[face]))
            * XMMatrixPerspectiveFovLH(XM_PIDIV2, 1, .05f, 150));
        capture.DrawScene(grid.targetRtv.Get(), scene, viewProjection, position);
        m_Context->CopySubresourceRegion(grid.staging.Get(), D3D11CalcSubresource(0, face, 1), 0, 0, 0, grid.target.Get(), 0, nullptr);
    }

    void D3D11Pipeline::FilterProbeGrid(unsigned slot)
    {
        using namespace DirectX;
        if (!m_ProbeGrid || slot >= ProbeGridSlots) return;
        auto& grid = *m_ProbeGrid;
        static const XMFLOAT3 directions[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        static const XMFLOAT3 ups[] = {{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
        const auto perspective = XMMatrixPerspectiveFovLH(XM_PIDIV2, 1, .1f, 300);
        ID3D11ShaderResourceView* none[1]{};
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        m_Context->PSSetShaderResources(68, 1, none); // the cube array becomes a target
        ID3D11ShaderResourceView* source = grid.stagingSrv.Get();
        m_Context->PSSetShaderResources(5, 1, &source);
        ID3D11SamplerState* clamp = m_LinearClamp.Get();
        m_Context->PSSetSamplers(2, 1, &clamp);
        ID3D11Buffer* constants = grid.constants.Get();
        m_Context->VSSetConstantBuffers(1, 1, &constants);
        m_Context->PSSetConstantBuffers(1, 1, &constants);
        m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        // Mip m is the GGX lobe of roughness m / (mips - 1); mip 0 (roughness 0) is the capture itself.
        for (UINT face = 0; face < 6; ++face)
            for (UINT mip = 0; mip < ProbeGridMips; ++mip)
            {
                struct { XMFLOAT4X4 inverse; XMFLOAT4 camera; } values{};
                XMStoreFloat4x4(&values.inverse, XMMatrixInverse(nullptr, XMMatrixLookToLH(XMVectorZero(), XMLoadFloat3(&directions[face]), XMLoadFloat3(&ups[face])) * perspective));
                values.camera.w = float(mip) / (ProbeGridMips - 1);
                D3D11_MAPPED_SUBRESOURCE mapped{};
                Check(m_Context->Map(constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Probe grid constants map failed.");
                std::memcpy(mapped.pData, &values, sizeof(values));
                m_Context->Unmap(constants, 0);
                const float extent = float(ProbeGridSize >> mip);
                const D3D11_VIEWPORT viewport{0, 0, extent, extent, 0, 1};
                m_Context->RSSetViewports(1, &viewport);
                ID3D11RenderTargetView* rtv = grid.cubeRtvs[(slot * 6 + face) * ProbeGridMips + mip].Get();
                m_Context->OMSetRenderTargets(1, &rtv, nullptr);
                FullScreen(m_ProbeFilterPs.Get());
            }
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        m_Context->PSSetShaderResources(5, 1, none);
    }
}
