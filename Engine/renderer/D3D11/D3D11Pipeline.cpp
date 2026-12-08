// D3D11 raster backend, core passes (V4 D3D11 plan step 3c). See D3D11Pipeline.h; the D3D12 counterparts are
// D3D12RasterShadows.cpp (shadow maps), D3D12RasterCamera.cpp (sky, opaque) and D3D12RasterPost.cpp (PostPS).
#include "D3D11Pipeline.h"
#include "Engine/renderer/raster/RasterShader.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/BakedLighting.h"
#include "Engine/world/Scene.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace e999
{
    namespace
    {
        void Check(HRESULT result, const char* message)
        {
            if (FAILED(result)) throw std::runtime_error(std::string(message) + " (D3D11)");
        }

        std::filesystem::path ShaderDirectory()
        {
            wchar_t executable[32768]{};
            const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
            if (length == 0 || length >= 32768) throw std::runtime_error("Executable path query failed.");
            return std::filesystem::path(executable).parent_path() / L"Shaders";
        }

        Microsoft::WRL::ComPtr<ID3D11Buffer> DynamicConstants(ID3D11Device* device, UINT bytes)
        {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = (bytes + 15) / 16 * 16;
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
            Check(device->CreateBuffer(&desc, nullptr, buffer.GetAddressOf()), "Constant buffer creation failed.");
            return buffer;
        }

        void Upload(ID3D11DeviceContext* context, ID3D11Buffer* buffer, const void* data, std::size_t bytes)
        {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            Check(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Constant buffer map failed.");
            std::memcpy(mapped.pData, data, bytes);
            context->Unmap(buffer, 0);
        }

        // A depth texture array (R32 typeless): one depth view per slice and a float view of all slices.
        void DepthArray(ID3D11Device* device, UINT size, UINT slices, Microsoft::WRL::ComPtr<ID3D11Texture2D>& texture,
            Microsoft::WRL::ComPtr<ID3D11DepthStencilView>* views, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv)
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = desc.Height = size;
            desc.MipLevels = 1;
            desc.ArraySize = slices;
            desc.Format = DXGI_FORMAT_R32_TYPELESS;
            desc.SampleDesc.Count = 1;
            desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
            Check(device->CreateTexture2D(&desc, nullptr, texture.ReleaseAndGetAddressOf()), "Shadow map creation failed.");
            for (UINT slice = 0; slice < slices; ++slice)
            {
                D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
                dsv.Format = DXGI_FORMAT_D32_FLOAT;
                dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
                dsv.Texture2DArray.FirstArraySlice = slice;
                dsv.Texture2DArray.ArraySize = 1;
                Check(device->CreateDepthStencilView(texture.Get(), &dsv, views[slice].ReleaseAndGetAddressOf()), "Shadow map view creation failed.");
            }
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_R32_FLOAT;
            view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            view.Texture2DArray.MipLevels = 1;
            view.Texture2DArray.ArraySize = slices;
            Check(device->CreateShaderResourceView(texture.Get(), &view, srv.ReleaseAndGetAddressOf()), "Shadow map shader view creation failed.");
        }
    }

    struct D3D11Pipeline::Frame : RasterPlan
    {
        using RasterPlan::RasterPlan;
        ID3D11Buffer* boundConstants = nullptr;
        const Mesh* boundMesh = nullptr;
        ID3D11PixelShader* boundPixelShader = nullptr;
        ID3D11RasterizerState* boundRaster = nullptr;
    };

    D3D11Pipeline::D3D11Pipeline(const D3D11Device& device, unsigned width, unsigned height, const EnvironmentMap* sharedEnvironment)
        : RasterRenderer(width, height), m_Device(device.GetDevice()), m_Context(device.GetContext()),
          m_Environment(sharedEnvironment ? *sharedEnvironment : EnvironmentMap(device))
    {
        const auto shaders = ShaderDirectory();
        const auto cube = shaders / L"Cube.hlsl", post = shaders / L"PostProcess.hlsl";
        const auto vertexShader = [&](const std::filesystem::path& file, const char* entry, Microsoft::WRL::ComPtr<ID3D11VertexShader>& shader)
        {
            const auto blob = LoadRasterShader(file, entry, "vs_5_0");
            Check(m_Device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.GetAddressOf()), entry);
            return blob;
        };
        const auto pixelShader = [&](const std::filesystem::path& file, const char* entry, Microsoft::WRL::ComPtr<ID3D11PixelShader>& shader)
        {
            const auto blob = LoadRasterShader(file, entry, "ps_5_0");
            Check(m_Device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.GetAddressOf()), entry);
        };
        const auto mainVs = vertexShader(cube, "VSMain", m_MainVs);
        const auto shadowVs = vertexShader(cube, "ShadowVS", m_ShadowVs);
        vertexShader(cube, "SkyVS", m_SkyVs);
        vertexShader(post, "PostVS", m_PostVs);
        pixelShader(cube, "PSMain", m_MainPs);
        pixelShader(cube, "FastPS", m_FastPs);
        pixelShader(cube, "ShadowMaskPS", m_ShadowMaskPs);
        pixelShader(cube, "SkyPS", m_SkyPs);
        pixelShader(post, "PostPS", m_PostPs);

        // The D3D12 input layout: mesh vertex (slot 0), morph targets (slot 1), cloth stream (slot 2).
        std::vector<D3D11_INPUT_ELEMENT_DESC> inputs = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, position)), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, color)), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, normal)), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, uv)), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT, 0, static_cast<UINT>(offsetof(MeshVertex, joints)), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, weights)), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, tangent)), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"CLOTH", 0, DXGI_FORMAT_R32G32B32A32_UINT, 2, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        for (unsigned morph = 0; morph < MaxMorphTargets; ++morph)
        {
            inputs.push_back({"MORPHPOS", morph, DXGI_FORMAT_R32G32B32_FLOAT, 1, morph * 12, D3D11_INPUT_PER_VERTEX_DATA, 0});
            inputs.push_back({"MORPHNORMAL", morph, DXGI_FORMAT_R32G32B32_FLOAT, 1, MaxMorphTargets * 12 + morph * 12, D3D11_INPUT_PER_VERTEX_DATA, 0});
        }
        Check(m_Device->CreateInputLayout(inputs.data(), static_cast<UINT>(inputs.size()), mainVs->GetBufferPointer(), mainVs->GetBufferSize(), m_MainLayout.GetAddressOf()), "Input layout creation failed.");
        Check(m_Device->CreateInputLayout(inputs.data(), static_cast<UINT>(inputs.size()), shadowVs->GetBufferPointer(), shadowVs->GetBufferSize(), m_ShadowLayout.GetAddressOf()), "Shadow input layout creation failed.");

        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_BACK;
        raster.DepthClipEnable = TRUE;
        Check(m_Device->CreateRasterizerState(&raster, m_CullBack.GetAddressOf()), "Rasterizer state creation failed.");
        raster.CullMode = D3D11_CULL_NONE;
        Check(m_Device->CreateRasterizerState(&raster, m_CullNone.GetAddressOf()), "Rasterizer state creation failed.");
        // Casters are never back-face culled (a one-sided ceiling seen from the sun); same bias as D3D12.
        raster.DepthBias = 500;
        raster.SlopeScaledDepthBias = 1.0f;
        Check(m_Device->CreateRasterizerState(&raster, m_ShadowRaster.GetAddressOf()), "Shadow rasterizer state creation failed.");

        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        depth.DepthFunc = D3D11_COMPARISON_LESS;
        Check(m_Device->CreateDepthStencilState(&depth, m_DepthWrite.GetAddressOf()), "Depth state creation failed.");
        depth.DepthEnable = FALSE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        Check(m_Device->CreateDepthStencilState(&depth, m_DepthOff.GetAddressOf()), "Depth state creation failed.");

        // Samplers s0..s2 of Cube.hlsl: shadow comparison (white border), anisotropic wrap, linear clamp.
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
        sampler.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        sampler.BorderColor[0] = sampler.BorderColor[1] = sampler.BorderColor[2] = sampler.BorderColor[3] = 1;
        sampler.MaxAnisotropy = 1;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        Check(m_Device->CreateSamplerState(&sampler, m_ShadowSampler.GetAddressOf()), "Sampler creation failed.");
        sampler.Filter = D3D11_FILTER_ANISOTROPIC;
        sampler.MaxAnisotropy = 16;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
        Check(m_Device->CreateSamplerState(&sampler, m_AnisotropicSampler.GetAddressOf()), "Sampler creation failed.");
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.MaxAnisotropy = 1;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        Check(m_Device->CreateSamplerState(&sampler, m_LinearClamp.GetAddressOf()), "Sampler creation failed.");

        m_ObjectBuffer = DynamicConstants(m_Device, ObjectConstantBytes);
        m_SkinnedObjectBuffer = DynamicConstants(m_Device, SkinnedObjectConstantBytes);
        m_SkyBuffer = DynamicConstants(m_Device, 80);
        m_LightBuffer = DynamicConstants(m_Device, sizeof(RasterPlan::LightConstants));
        m_DecalBuffer = DynamicConstants(m_Device, sizeof(RasterPlan::ProjectedDecalConstants));
        m_PostBuffer = DynamicConstants(m_Device, 80);
        const MorphVertex zero{};
        D3D11_BUFFER_DESC morphs{};
        morphs.ByteWidth = sizeof(MorphVertex);
        morphs.Usage = D3D11_USAGE_IMMUTABLE;
        morphs.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        const D3D11_SUBRESOURCE_DATA zeroData{&zero, 0, 0};
        Check(m_Device->CreateBuffer(&morphs, &zeroData, m_ZeroMorphs.GetAddressOf()), "Morph stream creation failed.");

        DepthArray(m_Device, ShadowSize, 5, m_ShadowMap, m_ShadowDsv.data(), m_ShadowSrv); // 4 sun cascades + the rain cover map
        m_LocalShadowDsv.resize(LocalShadowSlices);
        DepthArray(m_Device, LocalShadowSize, LocalShadowSlices, m_LocalShadowMap, m_LocalShadowDsv.data(), m_LocalShadowSrv);
        CreateTargets();
    }

    void D3D11Pipeline::CreateTargets()
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = m_Width;
        desc.Height = m_Height;
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        Check(m_Device->CreateTexture2D(&desc, nullptr, m_HdrColor.ReleaseAndGetAddressOf()), "HDR target creation failed.");
        Check(m_Device->CreateRenderTargetView(m_HdrColor.Get(), nullptr, m_HdrRtv.ReleaseAndGetAddressOf()), "HDR view creation failed.");
        Check(m_Device->CreateShaderResourceView(m_HdrColor.Get(), nullptr, m_HdrSrv.ReleaseAndGetAddressOf()), "HDR view creation failed.");
        desc.Format = DXGI_FORMAT_D32_FLOAT;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        Check(m_Device->CreateTexture2D(&desc, nullptr, m_Depth.ReleaseAndGetAddressOf()), "Depth target creation failed.");
        Check(m_Device->CreateDepthStencilView(m_Depth.Get(), nullptr, m_Dsv.ReleaseAndGetAddressOf()), "Depth view creation failed.");
    }

    void D3D11Pipeline::Resize(unsigned width, unsigned height)
    {
        if (width == 0 || height == 0) throw std::invalid_argument("Invalid pipeline dimensions.");
        if (width == m_Width && height == m_Height) return;
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        m_Width = width;
        m_Height = height;
        CreateTargets();
        ResetTaaHistory();
    }

    void D3D11Pipeline::SetBakedLighting(const GraphicsDevice&, const BakedLighting* lighting)
    {
        ResetTaaHistory();
        if (!lighting) { m_BakedEnabled = false; for (auto& view : m_Baked) view.Reset(); return; }
        lighting->Validate();
        const std::vector<DirectX::XMFLOAT4>* channels[3] = {&lighting->red, &lighting->green, &lighting->blue};
        for (unsigned c = 0; c < 3; ++c)
        {
            D3D11_TEXTURE3D_DESC desc{};
            desc.Width = lighting->nx;
            desc.Height = lighting->ny;
            desc.Depth = lighting->nz;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            const D3D11_SUBRESOURCE_DATA data{channels[c]->data(), lighting->nx * static_cast<UINT>(sizeof(DirectX::XMFLOAT4)),
                lighting->nx * lighting->ny * static_cast<UINT>(sizeof(DirectX::XMFLOAT4))};
            Microsoft::WRL::ComPtr<ID3D11Texture3D> volume;
            Check(m_Device->CreateTexture3D(&desc, &data, volume.GetAddressOf()), "Baked lighting volume creation failed.");
            Check(m_Device->CreateShaderResourceView(volume.Get(), nullptr, m_Baked[c].ReleaseAndGetAddressOf()), "Baked lighting view creation failed.");
        }
        m_BakedMinimum = lighting->minimum; m_BakedMaximum = lighting->maximum;
        m_BakedCells[0] = lighting->nx; m_BakedCells[1] = lighting->ny; m_BakedCells[2] = lighting->nz;
        m_BakedEnabled = true;
    }

    void D3D11Pipeline::BindMaterial(const SceneObject& object)
    {
        const auto& material = object.material;
        const std::shared_ptr<const Texture>* maps[12] = {
            &material.albedoTexture, &material.normalTexture, &material.roughnessTexture, &material.metallicTexture,
            &material.emissiveTexture, &material.occlusionTexture, &material.heightTexture, &material.coatTexture,
            &material.sheenTexture, &material.anisotropyTexture, &material.detailTexture, &material.wrinkleTexture};
        ID3D11ShaderResourceView* views[12]{};
        for (unsigned slot = 0; slot < 12; ++slot)
        {
            const auto& texture = *maps[slot];
            if (!texture) continue;
            if (texture->Backend() != GraphicsBackend::D3D11) throw std::invalid_argument("A D3D12 texture was given to the D3D11 renderer.");
            views[slot] = texture->GetD3D11View();
        }
        m_Context->PSSetShaderResources(24, 12, views);
    }

    void D3D11Pipeline::DrawObject(Frame& f, std::size_t i, const Mesh* mesh, DirectX::CXMMATRIX viewProjection, bool cameraPass, bool materials)
    {
        using namespace DirectX;
        const auto& object = f.frameObjects[i];
        if (!object.mesh) throw std::invalid_argument("Scene object requires a mesh.");
        if (!mesh) mesh = object.mesh.get();
        if (mesh->Backend() != GraphicsBackend::D3D11) throw std::invalid_argument("A D3D12 mesh was given to the D3D11 renderer.");
        const auto world = XMLoadFloat4x4(&f.frameWorlds[i]);
        const auto toClip = world * viewProjection;
        const bool dynamic = object.skeleton || object.cloth || object.particles;
        const float wind = m_WindEnabled ? object.material.windStrength : 0.0f;
        if ((cameraPass && !dynamic && f.hidden[i]) || (m_FrustumCulling && !dynamic && !object.mesh->IsVisible(toClip, wind)))
        {
            ++m_CulledCount;
            return;
        }
        ++m_DrawCount;
        // Particle clouds and simulated cloth draw through per-frame streams, which come with 3d (cloth draws its rest shape).
        if (object.particles) return;
        ID3D11Buffer* constants = object.skeleton ? m_SkinnedObjectBuffer.Get() : m_ObjectBuffer.Get();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        Check(m_Context->Map(constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Object constants map failed.");
        WriteObjectConstants(f, object, i, world, toClip, false, false, 0, false, static_cast<unsigned char*>(mapped.pData));
        m_Context->Unmap(constants, 0);
        if (constants != f.boundConstants)
        {
            m_Context->VSSetConstantBuffers(0, 1, &constants);
            m_Context->PSSetConstantBuffers(0, 1, &constants);
            f.boundConstants = constants;
        }
        if (materials) BindMaterial(object);
        if (mesh != f.boundMesh)
        {
            ID3D11Buffer* streams[3] = {mesh->GetD3D11VertexBuffer(), mesh->HasMorphs() ? mesh->GetD3D11MorphBuffer() : m_ZeroMorphs.Get(), mesh->GetD3D11VertexBuffer()};
            const UINT strides[3] = {sizeof(MeshVertex), mesh->HasMorphs() ? static_cast<UINT>(sizeof(MorphVertex)) : 0u, sizeof(MeshVertex)};
            const UINT offsets[3] = {};
            m_Context->IASetVertexBuffers(0, 3, streams, strides, offsets);
            m_Context->IASetIndexBuffer(mesh->GetD3D11IndexBuffer(), mesh->GetIndexFormat(), mesh->GetIndexOffset());
            f.boundMesh = mesh;
        }
        const auto& clusters = mesh->GetClusters();
        if (clusters.empty() || object.skeleton || object.cloth || !m_FrustumCulling)
        {
            m_Context->DrawIndexed(mesh->GetIndexCount(), 0, 0);
            return;
        }
        // Large static meshes: only the visible clusters, consecutive ones merged.
        UINT first = 0, count = 0;
        for (const auto& cluster : clusters)
        {
            if (!mesh->IsClusterVisible(cluster, toClip, wind)) continue;
            if (count && first + count == cluster.firstIndex) { count += cluster.indexCount; continue; }
            if (count) m_Context->DrawIndexed(count, first, 0);
            first = cluster.firstIndex; count = cluster.indexCount;
        }
        if (count) m_Context->DrawIndexed(count, first, 0);
    }

    void D3D11Pipeline::RecordShadows(Frame& f)
    {
        using namespace DirectX;
        const auto& frameObjects = f.frameObjects;
        const std::uint64_t casterSignature = ShadowCasterSignature(f);
        CpuMark(f, 1);
        // The maps are depth targets now: no shader may still read them.
        ID3D11ShaderResourceView* none[1]{};
        m_Context->PSSetShaderResources(0, 1, none);
        m_Context->PSSetShaderResources(10, 1, none);
        m_Context->IASetInputLayout(m_ShadowLayout.Get());
        m_Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_Context->VSSetShader(m_ShadowVs.Get(), nullptr, 0);
        m_Context->RSSetState(m_ShadowRaster.Get());
        m_Context->OMSetDepthStencilState(m_DepthWrite.Get(), 0);
        ID3D11SamplerState* samplers[3] = {m_ShadowSampler.Get(), m_AnisotropicSampler.Get(), m_LinearClamp.Get()};
        m_Context->PSSetSamplers(0, 3, samplers);
        // One shadow depth map. Orthographic maps (cascades, rain cover) skip casters under a texel there and draw
        // the coarsest automatic LOD whose error fits the map's texels (D3D12RasterShadows.cpp).
        const auto drawCasters = [&](ID3D11DepthStencilView* target, const XMFLOAT4X4& matrix, bool orthographic, bool rainCover)
        {
            m_Context->ClearDepthStencilView(target, D3D11_CLEAR_DEPTH, 1, 0);
            m_Context->OMSetRenderTargets(0, nullptr, target);
            const auto lightViewProjection = XMLoadFloat4x4(&matrix);
            for (std::size_t i = 0; i < frameObjects.size(); ++i)
            {
                const auto& object = frameObjects[i];
                if (object.hidden || object.material.glass || (rainCover ? object.particles != nullptr : !object.castsShadow)) continue;
                const Mesh* mesh = nullptr;
                if (orthographic && !object.skeleton && !object.cloth && !object.particles)
                {
                    const auto lo = object.mesh->GetMinimum(), hi = object.mesh->GetMaximum();
                    const auto toClip = XMLoadFloat4x4(&f.frameWorlds[i]) * lightViewProjection;
                    float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
                    for (unsigned corner = 0; corner < 8; ++corner)
                    {
                        XMFLOAT4 p;
                        XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(corner&1 ? hi.x : lo.x, corner&2 ? hi.y : lo.y, corner&4 ? hi.z : lo.z, 1), toClip));
                        x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
                    }
                    const float texels = std::max(x1 - x0, y1 - y0) * .5f * ShadowSize;
                    if (texels < 1.0f) continue;
                    if (m_LodEnabled && !m_ProbeCapture)
                        for (const auto& lod : object.lods)
                            if (texels < lod.maximumPixelDiameter) mesh = lod.mesh.get();
                }
                const bool masked = object.material.AlphaTested();
                ID3D11PixelShader* shader = masked ? m_ShadowMaskPs.Get() : nullptr;
                if (shader != f.boundPixelShader) { m_Context->PSSetShader(shader, nullptr, 0); f.boundPixelShader = shader; }
                DrawObject(f, i, mesh, lightViewProjection, false, masked);
            }
        };
        const D3D11_VIEWPORT shadowViewport{0, 0, static_cast<float>(ShadowSize), static_cast<float>(ShadowSize), 0, 1};
        m_Context->RSSetViewports(1, &shadowViewport);
        f.boundPixelShader = reinterpret_cast<ID3D11PixelShader*>(~std::uintptr_t(0)); // unknown
        const bool sunShadows = m_SunIntensity > 0 || m_CascadeDebug;
        for (unsigned cascade = 0; cascade < (sunShadows ? 4u : 0u); ++cascade)
        {
            const bool cached = m_CascadeCacheValid[cascade] && m_CascadeSignature[cascade] == casterSignature
                && std::memcmp(&m_CascadeMatrices[cascade], &f.cascades[cascade], sizeof(XMFLOAT4X4)) == 0;
            if (cached) continue;
            drawCasters(m_ShadowDsv[cascade].Get(), f.cascades[cascade], true, false);
            m_CascadeMatrices[cascade] = f.cascades[cascade];
            m_CascadeSignature[cascade] = casterSignature;
            m_CascadeCacheValid[cascade] = true;
            ++m_CascadeRenders;
        }
        // Rain cover map (slice 4): what the sky sees straight down, while there is weather.
        if (m_Weather.Active())
        {
            const bool cached = m_RainCacheValid && m_RainSignature == casterSignature && std::memcmp(&m_RainRendered, &m_RainMatrix, sizeof(XMFLOAT4X4)) == 0;
            if (!cached)
            {
                drawCasters(m_ShadowDsv[4].Get(), m_RainMatrix, true, true);
                m_RainRendered = m_RainMatrix; m_RainSignature = casterSignature; m_RainCacheValid = true;
            }
        }
        else m_RainCacheValid = false;
        // Local light slices: re-rendered when the casters or a slice's matrix changed.
        std::uint64_t shadowSignature = casterSignature;
        const auto hashValue = [&](const auto& value)
        {
            const auto* bytes = reinterpret_cast<const unsigned char*>(&value);
            for (std::size_t b = 0; b < sizeof(value); ++b) { shadowSignature ^= bytes[b]; shadowSignature *= 1099511628211ull; }
        };
        hashValue(f.nextShadowSlice);
        for (unsigned slice = 0; slice < f.nextShadowSlice; ++slice) hashValue(f.lightConstants.matrices[slice]);
        if (f.nextShadowSlice > 0 && (!m_LocalShadowCaching || !m_LocalShadowCacheValid || shadowSignature != m_LocalShadowSignature))
        {
            const D3D11_VIEWPORT localViewport{0, 0, static_cast<float>(LocalShadowSize), static_cast<float>(LocalShadowSize), 0, 1};
            m_Context->RSSetViewports(1, &localViewport);
            for (unsigned slice = 0; slice < f.nextShadowSlice; ++slice)
                drawCasters(m_LocalShadowDsv[slice].Get(), f.lightConstants.matrices[slice], false, false);
            m_LocalShadowSignature = shadowSignature;
            m_LocalShadowCacheValid = true;
        }
        if (f.nextShadowSlice == 0) m_LocalShadowCacheValid = false;
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void D3D11Pipeline::RecordCamera(Frame& f)
    {
        using namespace DirectX;
        CpuMark(f, 2);
        const auto& objects = f.frameObjects;
        const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(m_Width), static_cast<float>(m_Height), 0, 1};
        m_Context->RSSetViewports(1, &viewport);
        m_Context->ClearDepthStencilView(m_Dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        ID3D11RenderTargetView* hdr = m_HdrRtv.Get();
        m_Context->OMSetRenderTargets(1, &hdr, m_Dsv.Get());
        struct SkyConstants { XMFLOAT4X4 inverseViewProjection; XMFLOAT4 cameraPosition; } sky;
        XMStoreFloat4x4(&sky.inverseViewProjection, XMMatrixInverse(nullptr, XMLoadFloat4x4(&f.viewProjection)));
        sky.cameraPosition = {f.cameraPosition.x, f.cameraPosition.y, f.cameraPosition.z, m_NightStars};
        Upload(m_Context, m_SkyBuffer.Get(), &sky, sizeof(sky));
        ID3D11Buffer* frameBuffers[3] = {m_SkyBuffer.Get(), m_LightBuffer.Get(), m_DecalBuffer.Get()};
        m_Context->VSSetConstantBuffers(1, 3, frameBuffers);
        m_Context->PSSetConstantBuffers(1, 3, frameBuffers);
        ID3D11ShaderResourceView* shadows[1] = {m_ShadowSrv.Get()};
        m_Context->PSSetShaderResources(0, 1, shadows);
        ID3D11ShaderResourceView* environment[3]{};
        m_Environment.GetD3D11Views(environment);
        m_Context->PSSetShaderResources(5, 3, environment);
        ID3D11ShaderResourceView* local[1] = {m_LocalShadowSrv.Get()};
        m_Context->PSSetShaderResources(10, 1, local);
        ID3D11ShaderResourceView* baked[3] = {m_Baked[0].Get(), m_Baked[1].Get(), m_Baked[2].Get()};
        m_Context->PSSetShaderResources(18, 3, baked);
        ID3D11SamplerState* samplers[3] = {m_ShadowSampler.Get(), m_AnisotropicSampler.Get(), m_LinearClamp.Get()};
        m_Context->PSSetSamplers(0, 3, samplers);
        m_Context->VSSetSamplers(0, 3, samplers);
        // Sky first (no depth), then the opaque surfaces over it.
        m_Context->IASetInputLayout(nullptr);
        m_Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_Context->VSSetShader(m_SkyVs.Get(), nullptr, 0);
        m_Context->PSSetShader(m_SkyPs.Get(), nullptr, 0);
        m_Context->RSSetState(m_CullNone.Get());
        m_Context->OMSetDepthStencilState(m_DepthOff.Get(), 0);
        m_Context->Draw(3, 0);
        m_Context->IASetInputLayout(m_MainLayout.Get());
        m_Context->VSSetShader(m_MainVs.Get(), nullptr, 0);
        m_Context->OMSetDepthStencilState(m_DepthWrite.Get(), 0);
        // FastPS: the simplified surface D3D12 picks without sun, volumetric lights and cascade debug.
        const bool fastSurface = m_SunIntensity == 0 && !m_LocalVolumetricEnabled && !m_CascadeDebug && m_SsaoSamples < 32;
        m_Context->PSSetShader(fastSurface ? m_FastPs.Get() : m_MainPs.Get(), nullptr, 0);
        f.boundMesh = nullptr;
        f.boundRaster = nullptr;
        const auto viewProjection = XMLoadFloat4x4(&f.viewProjection);
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            const auto& material = objects[i].material;
            if (material.glass || material.alphaBlend) continue; // glass, OIT and blended surfaces: 3d
            ID3D11RasterizerState* raster = material.doubleSided ? m_CullNone.Get() : m_CullBack.Get();
            if (raster != f.boundRaster) { m_Context->RSSetState(raster); f.boundRaster = raster; }
            DrawObject(f, i, nullptr, viewProjection, true, true);
        }
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void D3D11Pipeline::RecordPost(Frame& f, ID3D11RenderTargetView* target)
    {
        using namespace DirectX;
        // PostPS constants (D3D12RasterPost.cpp): fixed exposure until metering comes with 3d; no bloom or history yet.
        struct PostConstants { float exposure, strength, threshold, knee, stepX, stepY, motionDebug, filmic; XMFLOAT4 grade, filters, extra; };
        const PostConstants post{std::exp2(m_ExposureEV + m_ExposureCompensation), 0.0f, 1.0f, 0.5f, 0, 0, 0,
            m_FilmicToneMapping ? 1.f : 0.f, m_ColorGrade, m_Filters, {float(m_PostFrame++ % 4096), 0, 0, 0}};
        static_assert(sizeof(PostConstants) == 80);
        Upload(m_Context, m_PostBuffer.Get(), &post, sizeof(post));
        m_Context->OMSetRenderTargets(1, &target, nullptr);
        ID3D11ShaderResourceView* inputs[4] = {m_HdrSrv.Get(), nullptr, nullptr, nullptr};
        m_Context->PSSetShaderResources(0, 4, inputs);
        ID3D11Buffer* buffer = m_PostBuffer.Get();
        m_Context->VSSetConstantBuffers(0, 1, &buffer);
        m_Context->PSSetConstantBuffers(0, 1, &buffer);
        ID3D11SamplerState* sampler = m_LinearClamp.Get();
        m_Context->PSSetSamplers(0, 1, &sampler);
        m_Context->IASetInputLayout(nullptr);
        m_Context->VSSetShader(m_PostVs.Get(), nullptr, 0);
        m_Context->PSSetShader(m_PostPs.Get(), nullptr, 0);
        m_Context->RSSetState(m_CullNone.Get());
        m_Context->OMSetDepthStencilState(m_DepthOff.Get(), 0);
        m_Context->Draw(3, 0);
        // The HDR target is written again next frame: leave nothing reading it.
        ID3D11ShaderResourceView* none[4]{};
        m_Context->PSSetShaderResources(0, 4, none);
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        CpuMark(f, 4);
    }

    void D3D11Pipeline::DrawScene(ID3D11RenderTargetView* target, const Scene& scene, const DirectX::XMFLOAT4X4& unjitteredViewProjection,
        const DirectX::XMFLOAT3& cameraPosition)
    {
        if (!target) throw std::invalid_argument("D3D11 scene target missing.");
        {
            Microsoft::WRL::ComPtr<ID3D11Resource> resource;
            target->GetResource(resource.GetAddressOf());
            Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
            D3D11_TEXTURE2D_DESC desc{};
            if (SUCCEEDED(resource.As(&texture))) texture->GetDesc(&desc);
            if (desc.Width != m_Width || desc.Height != m_Height) throw std::invalid_argument("Scene target dimensions do not match the HDR buffer.");
        }
        // TAA comes with 3d: until then the frame is planned without jitter (a jittered frame without its resolve shakes).
        struct TaaOff
        {
            bool& taa; bool saved;
            explicit TaaOff(bool& flag) : taa(flag), saved(flag) { taa = false; }
            ~TaaOff() { taa = saved; }
        } taaOff(m_TaaEnabled);
        Frame f(scene, unjitteredViewProjection, cameraPosition);
        PlanVisibility(f);
        CpuMark(f, 0);
        PlanView(f);
        m_CurrentMorphs.resize(f.frameObjects.size());
        Upload(m_Context, m_LightBuffer.Get(), &f.lightConstants, sizeof(f.lightConstants));
        Upload(m_Context, m_DecalBuffer.Get(), &f.projectedDecals, f.ProjectedDecalBytes());
        ID3D11Buffer* frameBuffers[2] = {m_LightBuffer.Get(), m_DecalBuffer.Get()};
        m_Context->VSSetConstantBuffers(2, 2, frameBuffers);
        m_Context->PSSetConstantBuffers(2, 2, frameBuffers);
        RecordShadows(f);
        RecordCamera(f);
        RecordPost(f, target);
        FinishHistory(f);
        CpuMark(f, 5);
    }
}
