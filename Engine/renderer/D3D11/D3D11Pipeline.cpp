// D3D11 raster backend (V4 D3D11 plan step 3). See D3D11Pipeline.h; the D3D12 counterparts are
// D3D12RasterShadows.cpp (shadow maps), D3D12RasterCamera.cpp (motion, prepass, SSAO, sky, opaque, SSR, glass,
// blend) and D3D12RasterPost.cpp (fog, precipitation, TAA, exposure, bloom, tone map).
#include "D3D11Pipeline.h"
#include "Engine/renderer/raster/RasterShader.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/BakedLighting.h"
#include "Engine/world/Scene.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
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

        constexpr DXGI_FORMAT ReflectionFormats[3] = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT};
        constexpr DXGI_FORMAT AoGeometryFormat = DXGI_FORMAT_R32G32_UINT;

        // PostProcess.hlsl PostSettings (b0).
        struct PostConstants { float exposure, strength, threshold, knee, stepX, stepY, motionDebug, filmic; DirectX::XMFLOAT4 grade, filters, extra; };
        static_assert(sizeof(PostConstants) == 80);
    }

    struct D3D11Pipeline::Frame : RasterPlan
    {
        using RasterPlan::RasterPlan;
        ID3D11Buffer* boundConstants = nullptr;
        UINT boundOffset = UINT_MAX;
        const Mesh* boundMesh = nullptr;
        ID3D11PixelShader* boundPixelShader = nullptr;
        bool pixelShaderKnown = false;
        ID3D11RasterizerState* boundRaster = nullptr;
        const EnvironmentMap* boundEnvironment = nullptr; // t5..t7
        // Camera passes (motion, prepass, opaque, glass, blend) share one visibility result and, with the ring, one
        // constant record per object (ring offset; invalid after the ring wraps).
        std::vector<signed char> cameraVisible;
        std::vector<UINT> cameraConstants;
        unsigned cameraGeneration = 0;
        bool geometryPrepass = false, motionVectors = false;
    };

    D3D11Pipeline::Target D3D11Pipeline::MakeTarget(ID3D11Device* device, unsigned width, unsigned height, DXGI_FORMAT format)
    {
        Target target;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = std::max(1u, width);
        desc.Height = std::max(1u, height);
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        Check(device->CreateTexture2D(&desc, nullptr, target.texture.GetAddressOf()), "Render target creation failed.");
        Check(device->CreateRenderTargetView(target.texture.Get(), nullptr, target.rtv.GetAddressOf()), "Render target view creation failed.");
        Check(device->CreateShaderResourceView(target.texture.Get(), nullptr, target.srv.GetAddressOf()), "Render target shader view creation failed.");
        return target;
    }

    D3D11Pipeline::D3D11Pipeline(const D3D11Device& device, unsigned width, unsigned height, const EnvironmentMap* sharedEnvironment, bool probeGridCapture)
        : RasterRenderer(width, height), m_Device(device.GetDevice()), m_Context(device.GetContext()),
          m_Environment(sharedEnvironment ? *sharedEnvironment : EnvironmentMap(device))
    {
        if (probeGridCapture) { m_ProbeGridCapture = true; m_ShadowSize = ProbeCaptureShadowSize; m_LocalShadowSize = ProbeCaptureLocalShadowSize; }
        const auto shaders = ShaderDirectory();
        const auto cube = shaders / L"Cube.hlsl", post = shaders / L"PostProcess.hlsl";
        const auto vertexShader = [&](const std::filesystem::path& file, const char* entry, ComPtr<ID3D11VertexShader>& shader)
        {
            const auto blob = LoadRasterShader(file, entry, "vs_5_0");
            Check(m_Device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.GetAddressOf()), entry);
            return blob;
        };
        const auto pixelShader = [&](const std::filesystem::path& file, const char* entry, ComPtr<ID3D11PixelShader>& shader)
        {
            const auto blob = LoadRasterShader(file, entry, "ps_5_0");
            Check(m_Device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, shader.GetAddressOf()), entry);
        };
        const auto mainVs = vertexShader(cube, "VSMain", m_MainVs);
        const auto shadowVs = vertexShader(cube, "ShadowVS", m_ShadowVs);
        const auto prepassVs = vertexShader(cube, "PrepassVS", m_PrepassVs);
        const auto outlineVs = vertexShader(cube, "OutlineVS", m_OutlineVs);
        vertexShader(cube, "SkyVS", m_SkyVs);
        vertexShader(post, "PostVS", m_PostVs);
        const std::pair<const char*, ComPtr<ID3D11PixelShader>*> cubeShaders[] = {
            {"PSMain", &m_MainPs}, {"FastPS", &m_FastPs}, {"PSMainDecals", &m_MainDecalsPs}, {"FastDecalsPS", &m_FastDecalsPs},
            {"ShadowMaskPS", &m_ShadowMaskPs}, {"SkyPS", &m_SkyPs}, {"GlassPS", &m_GlassPs}, {"GlassOitPS", &m_GlassOitPs},
            {"OutlinePS", &m_OutlinePs}, {"SsrComposePS", &m_SsrComposePs}, {"FogPS", &m_FogPs}, {"FogHalfPS", &m_FogHalfPs},
            {"FogComposePS", &m_FogComposePs}, {"FogReferencePS", &m_FogReferencePs}, {"FogComposeReferencePS", &m_FogComposeReferencePs},
            {"PrecipitationPS", &m_PrecipitationPs}, {"SsaoPS", &m_SsaoPs}, {"SsaoBlurPS", &m_SsaoBlurPs}, {"SsaoDebugPS", &m_SsaoDebugPs},
            {"MotionPS", &m_MotionPs}, {"PrepassSolidPS", &m_PrepassPs[0][0]}, {"PrepassSolidMotionPS", &m_PrepassPs[0][1]},
            {"PrepassMaskPS", &m_PrepassPs[1][0]}, {"PrepassMaskMotionPS", &m_PrepassPs[1][1]}, {"ProbeFilterPS", &m_ProbeFilterPs},
            {"HybridGiPS", &m_GiPs}, {"HybridGiBlurPS", &m_GiBlurPs}};
        for (const auto& [entry, shader] : cubeShaders) pixelShader(cube, entry, *shader);
        const std::pair<const char*, ComPtr<ID3D11PixelShader>*> postShaders[] = {
            {"PostPS", &m_PostPs}, {"BloomExtractPS", &m_BloomExtractPs}, {"BloomBlurPS", &m_BloomBlurPs},
            {"OitComposePS", &m_OitComposePs}, {"MeterPS", &m_MeterPs}, {"TaaPS", &m_TaaPs}};
        for (const auto& [entry, shader] : postShaders) pixelShader(post, entry, *shader);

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
        const auto layout = [&](ID3DBlob* vs, ComPtr<ID3D11InputLayout>& result)
        {
            Check(m_Device->CreateInputLayout(inputs.data(), static_cast<UINT>(inputs.size()), vs->GetBufferPointer(), vs->GetBufferSize(), result.GetAddressOf()), "Input layout creation failed.");
        };
        layout(mainVs.Get(), m_MainLayout);
        layout(shadowVs.Get(), m_ShadowLayout);
        layout(prepassVs.Get(), m_PrepassLayout);
        layout(outlineVs.Get(), m_OutlineLayout);

        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_BACK;
        raster.DepthClipEnable = TRUE;
        Check(m_Device->CreateRasterizerState(&raster, m_CullBack.GetAddressOf()), "Rasterizer state creation failed.");
        raster.CullMode = D3D11_CULL_FRONT; // toon outlines: inverted hull
        Check(m_Device->CreateRasterizerState(&raster, m_CullFront.GetAddressOf()), "Rasterizer state creation failed.");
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
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        Check(m_Device->CreateDepthStencilState(&depth, m_DepthTest.GetAddressOf()), "Depth state creation failed.");
        depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL; // opaque surfaces over the prepass depth
        Check(m_Device->CreateDepthStencilState(&depth, m_DepthReuse.GetAddressOf()), "Depth state creation failed.");
        depth.DepthEnable = FALSE;
        Check(m_Device->CreateDepthStencilState(&depth, m_DepthOff.GetAddressOf()), "Depth state creation failed.");

        const auto blendState = [&](D3D11_BLEND source, D3D11_BLEND destination, ComPtr<ID3D11BlendState>& state)
        {
            D3D11_BLEND_DESC blend{};
            auto& target = blend.RenderTarget[0];
            target.BlendEnable = TRUE;
            target.SrcBlend = source; target.DestBlend = destination; target.BlendOp = D3D11_BLEND_OP_ADD;
            target.SrcBlendAlpha = D3D11_BLEND_ZERO; target.DestBlendAlpha = D3D11_BLEND_ONE; target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            Check(m_Device->CreateBlendState(&blend, state.GetAddressOf()), "Blend state creation failed.");
        };
        blendState(D3D11_BLEND_ONE, D3D11_BLEND_SRC_ALPHA, m_FogBlend);               // fog: in-scattering + scene x transmittance
        blendState(D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, m_PrecipitationBlend); // premultiplied rain / snow
        blendState(D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, m_AlphaBlend);   // glTF BLEND, destination alpha kept
        {
            // Weighted blended OIT: accumulation adds, revealage multiplies by (1 - alpha).
            D3D11_BLEND_DESC blend{};
            blend.IndependentBlendEnable = TRUE;
            auto& accumulation = blend.RenderTarget[0];
            accumulation.BlendEnable = TRUE;
            accumulation.SrcBlend = accumulation.DestBlend = accumulation.SrcBlendAlpha = accumulation.DestBlendAlpha = D3D11_BLEND_ONE;
            accumulation.BlendOp = accumulation.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            accumulation.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            auto& revealage = blend.RenderTarget[1];
            revealage = accumulation;
            revealage.SrcBlend = revealage.SrcBlendAlpha = D3D11_BLEND_ZERO;
            revealage.DestBlend = revealage.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
            Check(m_Device->CreateBlendState(&blend, m_OitBlend.GetAddressOf()), "OIT blend state creation failed.");
        }

        // Samplers s0..s2 of Cube.hlsl: shadow comparison (white border), anisotropic wrap, linear clamp
        // (PostProcess.hlsl reads s0 as linear clamp).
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

        // Object constants: a ring bound with offsets when the driver offers constant buffer offsetting and
        // no-overwrite maps of constant buffers (D3D11.1), otherwise one discarded buffer per draw.
        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
        ComPtr<ID3D11DeviceContext1> context1;
        if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options)))
            && options.ConstantBufferOffsetting && options.MapNoOverwriteOnDynamicConstantBuffer
            && SUCCEEDED(m_Context->QueryInterface(IID_PPV_ARGS(context1.GetAddressOf()))))
        {
            m_Context1 = context1;
            m_ConstantRing = DynamicConstants(m_Device, RingBytes);
        }
        m_ObjectBuffer = DynamicConstants(m_Device, ObjectConstantBytes);
        m_SkinnedObjectBuffer = DynamicConstants(m_Device, SkinnedObjectConstantBytes);
        m_SkyBuffer = DynamicConstants(m_Device, 80);
        m_LightBuffer = DynamicConstants(m_Device, sizeof(RasterPlan::LightConstants));
        m_DecalBuffer = DynamicConstants(m_Device, sizeof(RasterPlan::ProjectedDecalConstants));
        m_PostBuffer = DynamicConstants(m_Device, sizeof(PostConstants));
        m_GiBuffer = DynamicConstants(m_Device, 80);
        const MorphVertex zero{};
        D3D11_BUFFER_DESC morphs{};
        morphs.ByteWidth = sizeof(MorphVertex);
        morphs.Usage = D3D11_USAGE_IMMUTABLE;
        morphs.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        const D3D11_SUBRESOURCE_DATA zeroData{&zero, 0, 0};
        Check(m_Device->CreateBuffer(&morphs, &zeroData, m_ZeroMorphs.GetAddressOf()), "Morph stream creation failed.");

        DepthArray(m_Device, m_ShadowSize, 5, m_ShadowMap, m_ShadowDsv.data(), m_ShadowSrv); // 4 sun cascades + the rain cover map
        m_LocalShadowDsv.resize(LocalShadowSlices);
        DepthArray(m_Device, m_LocalShadowSize, LocalShadowSlices, m_LocalShadowMap, m_LocalShadowDsv.data(), m_LocalShadowSrv);
        // Exposure meter: 64 x 64 log2 luminance, read back a frame or more later.
        m_Meter = MakeTarget(m_Device, 64, 64, DXGI_FORMAT_R32_FLOAT);
        D3D11_TEXTURE2D_DESC readback{};
        m_Meter.texture->GetDesc(&readback);
        readback.Usage = D3D11_USAGE_STAGING;
        readback.BindFlags = 0;
        readback.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        Check(m_Device->CreateTexture2D(&readback, nullptr, m_MeterReadback.GetAddressOf()), "Exposure readback creation failed.");
        CreateTargets();
    }

    void D3D11Pipeline::CreateTargets()
    {
        const unsigned halfWidth = (m_Width + 1) / 2, halfHeight = (m_Height + 1) / 2;
        m_Hdr = MakeTarget(m_Device, m_Width, m_Height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        m_SceneColor = MakeTarget(m_Device, m_Width, m_Height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        m_Motion = MakeTarget(m_Device, m_Width, m_Height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        for (auto& history : m_TaaHistory) history = MakeTarget(m_Device, m_Width, m_Height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        m_AoGeometry = MakeTarget(m_Device, m_Width, m_Height, AoGeometryFormat);
        for (auto& ao : m_Ao) ao = MakeTarget(m_Device, halfWidth, halfHeight, DXGI_FORMAT_R16_FLOAT);
        m_HalfFogTarget = MakeTarget(m_Device, halfWidth, halfHeight, DXGI_FORMAT_R16G16B16A16_FLOAT);
        for (auto& gi : m_Gi) gi = MakeTarget(m_Device, halfWidth, halfHeight, DXGI_FORMAT_R16G16B16A16_FLOAT);
        m_GiHistoryValid = false;
        m_BloomWidth = std::max(1u, halfWidth);
        m_BloomHeight = std::max(1u, halfHeight);
        for (auto& bloom : m_Bloom) bloom = MakeTarget(m_Device, m_BloomWidth, m_BloomHeight, DXGI_FORMAT_R16G16B16A16_FLOAT);
        for (auto& reflection : m_Reflection) reflection = {};
        m_OitAccumulation = m_OitRevealage = {};
        // Depth: written as D32, read through a float view while a read-only depth view keeps testing against it.
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = m_Width;
        desc.Height = m_Height;
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        Check(m_Device->CreateTexture2D(&desc, nullptr, m_Depth.ReleaseAndGetAddressOf()), "Depth target creation failed.");
        D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        Check(m_Device->CreateDepthStencilView(m_Depth.Get(), &dsv, m_Dsv.ReleaseAndGetAddressOf()), "Depth view creation failed.");
        dsv.Flags = D3D11_DSV_READ_ONLY_DEPTH;
        Check(m_Device->CreateDepthStencilView(m_Depth.Get(), &dsv, m_ReadOnlyDsv.ReleaseAndGetAddressOf()), "Read-only depth view creation failed.");
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1;
        Check(m_Device->CreateShaderResourceView(m_Depth.Get(), &srv, m_DepthSrv.ReleaseAndGetAddressOf()), "Depth shader view creation failed.");
    }

    void D3D11Pipeline::Resize(unsigned width, unsigned height)
    {
        if (width == 0 || height == 0) throw std::invalid_argument("Invalid pipeline dimensions.");
        if (width == m_Width && height == m_Height) return;
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        m_Context->ClearState();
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
            ComPtr<ID3D11Texture3D> volume;
            Check(m_Device->CreateTexture3D(&desc, &data, volume.GetAddressOf()), "Baked lighting volume creation failed.");
            Check(m_Device->CreateShaderResourceView(volume.Get(), nullptr, m_Baked[c].ReleaseAndGetAddressOf()), "Baked lighting view creation failed.");
        }
        m_BakedMinimum = lighting->minimum; m_BakedMaximum = lighting->maximum;
        m_BakedCells[0] = lighting->nx; m_BakedCells[1] = lighting->ny; m_BakedCells[2] = lighting->nz;
        m_BakedEnabled = true;
    }

    void D3D11Pipeline::CompleteExposure()
    {
        if (!m_MeterPending) return;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT result = m_Context->Map(m_MeterReadback.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (result == DXGI_ERROR_WAS_STILL_DRAWING) return;
        Check(result, "Exposure readback map failed.");
        m_MeterPending = false;
        std::array<float, 4096> samples{};
        std::size_t count = 0;
        for (unsigned y = 0; y < 64; ++y)
            for (unsigned x = 0; x < 64; ++x)
            {
                float value;
                std::memcpy(&value, static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch + x * sizeof(float), sizeof(float));
                if (std::isfinite(value)) samples[count++] = value;
            }
        m_Context->Unmap(m_MeterReadback.Get(), 0);
        AdaptExposure(samples.data(), count, m_MeterDeltaTime);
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

    void D3D11Pipeline::BindObjectConstants(Frame& f, std::size_t i, DirectX::FXMMATRIX world, DirectX::CXMMATRIX toClip, bool cameraPass)
    {
        const auto& object = f.frameObjects[i];
        const unsigned bytes = object.skeleton ? SkinnedObjectConstantBytes : ObjectConstantBytes;
        if (!m_Context1)
        {
            ID3D11Buffer* constants = object.skeleton ? m_SkinnedObjectBuffer.Get() : m_ObjectBuffer.Get();
            D3D11_MAPPED_SUBRESOURCE mapped{};
            Check(m_Context->Map(constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Object constants map failed.");
            WriteObjectConstants(f, object, i, world, toClip, m_DeformedStreams[i].vertices != 0, EnvironmentOf(object) != &m_Environment, 0, f.geometryPrepass, static_cast<unsigned char*>(mapped.pData));
            m_Context->Unmap(constants, 0);
            if (constants != f.boundConstants)
            {
                m_Context->VSSetConstantBuffers(0, 1, &constants);
                m_Context->PSSetConstantBuffers(0, 1, &constants);
                f.boundConstants = constants;
            }
            return;
        }
        // Ring: camera passes reuse the object's record of this frame while the ring has not wrapped since.
        UINT offset = UINT_MAX;
        if (cameraPass && f.cameraGeneration == m_RingGeneration && f.cameraConstants[i] != UINT_MAX) offset = f.cameraConstants[i];
        if (offset == UINT_MAX)
        {
            D3D11_MAP map = D3D11_MAP_WRITE_NO_OVERWRITE;
            if (m_RingCursor + bytes > RingBytes)
            {
                map = D3D11_MAP_WRITE_DISCARD;
                m_RingCursor = 0;
                ++m_RingGeneration;
                f.boundOffset = UINT_MAX;
            }
            if (cameraPass && f.cameraGeneration != m_RingGeneration)
            {
                std::fill(f.cameraConstants.begin(), f.cameraConstants.end(), UINT_MAX);
                f.cameraGeneration = m_RingGeneration;
            }
            D3D11_MAPPED_SUBRESOURCE mapped{};
            Check(m_Context->Map(m_ConstantRing.Get(), 0, map, 0, &mapped), "Constant ring map failed.");
            WriteObjectConstants(f, object, i, world, toClip, m_DeformedStreams[i].vertices != 0, EnvironmentOf(object) != &m_Environment, 0, f.geometryPrepass, static_cast<unsigned char*>(mapped.pData) + m_RingCursor);
            m_Context->Unmap(m_ConstantRing.Get(), 0);
            offset = m_RingCursor;
            m_RingCursor += bytes; // both sizes are multiples of 256 bytes (16 constants)
            if (cameraPass) f.cameraConstants[i] = offset;
        }
        if (offset != f.boundOffset || f.boundConstants != m_ConstantRing.Get())
        {
            ID3D11Buffer* ring = m_ConstantRing.Get();
            const UINT first = offset / 16, count = bytes / 16;
            m_Context1->VSSetConstantBuffers1(0, 1, &ring, &first, &count);
            m_Context1->PSSetConstantBuffers1(0, 1, &ring, &first, &count);
            f.boundOffset = offset;
            f.boundConstants = ring;
        }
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
        bool visible;
        if (cameraPass && f.cameraVisible[i] >= 0) visible = f.cameraVisible[i] != 0;
        else
        {
            visible = !((cameraPass && !dynamic && f.hidden[i]) || (m_FrustumCulling && !dynamic && !object.mesh->IsVisible(toClip, wind)));
            if (cameraPass) f.cameraVisible[i] = visible ? 1 : 0;
        }
        if (!visible) { ++m_CulledCount; return; }
        ++m_DrawCount;
        // Particle clouds and simulated cloth draw through the frame's streams (no stream = nothing to draw for particles).
        const auto& stream = m_DeformedStreams[i];
        if (object.particles && !stream.vertices) return;
        BindObjectConstants(f, i, world, toClip, cameraPass);
        if (materials) BindMaterial(object);
        if (cameraPass)
        {
            // Objects with their own reflection probe read its cubes at t5..t7.
            const EnvironmentMap* environment = EnvironmentOf(object);
            if (environment != f.boundEnvironment)
            {
                ID3D11ShaderResourceView* views[3]{};
                environment->GetD3D11Views(views);
                m_Context->PSSetShaderResources(5, 3, views);
                f.boundEnvironment = environment;
            }
        }
        if (stream.vertices)
        {
            // Slot 1: previous positions (motion vectors), slot 2: simulated position + normal; torn cloth's own indices.
            ID3D11Buffer* streams[3] = {mesh->GetD3D11VertexBuffer(), m_StreamBuffer.Get(), m_StreamBuffer.Get()};
            const UINT strides[3] = {sizeof(MeshVertex), 12, 16};
            const UINT offsets[3] = {0, static_cast<UINT>(stream.offset + stream.vertices * 16ull), static_cast<UINT>(stream.offset)};
            m_Context->IASetVertexBuffers(0, 3, streams, strides, offsets);
            if (stream.indices) m_Context->IASetIndexBuffer(m_StreamBuffer.Get(), DXGI_FORMAT_R32_UINT, static_cast<UINT>(stream.offset + stream.vertices * 28ull));
            else m_Context->IASetIndexBuffer(mesh->GetD3D11IndexBuffer(), mesh->GetIndexFormat(), mesh->GetIndexOffset());
            f.boundMesh = nullptr;
            m_Context->DrawIndexed(mesh->GetIndexCount(), 0, 0);
            return;
        }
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

    void D3D11Pipeline::FullScreen(ID3D11PixelShader* shader, ID3D11VertexShader* vertex)
    {
        m_Context->IASetInputLayout(nullptr);
        m_Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_Context->VSSetShader(vertex ? vertex : m_SkyVs.Get(), nullptr, 0);
        m_Context->PSSetShader(shader, nullptr, 0);
        m_Context->RSSetState(m_CullNone.Get());
        m_Context->OMSetDepthStencilState(m_DepthOff.Get(), 0);
        m_Context->Draw(3, 0);
    }

    void D3D11Pipeline::CopyHdrToSceneColor()
    {
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        ID3D11ShaderResourceView* none[1]{};
        m_Context->PSSetShaderResources(8, 1, none);
        m_Context->CopyResource(m_SceneColor.texture.Get(), m_Hdr.texture.Get());
    }

    void D3D11Pipeline::UploadPost(const void* data, std::size_t bytes)
    {
        Upload(m_Context, m_PostBuffer.Get(), data, bytes);
        ID3D11Buffer* buffer = m_PostBuffer.Get();
        m_Context->VSSetConstantBuffers(0, 1, &buffer);
        m_Context->PSSetConstantBuffers(0, 1, &buffer);
    }

    void D3D11Pipeline::BindSceneInputs(Frame& f)
    {
        ID3D11Buffer* frameBuffers[3] = {m_SkyBuffer.Get(), m_LightBuffer.Get(), m_DecalBuffer.Get()};
        m_Context->VSSetConstantBuffers(1, 3, frameBuffers);
        m_Context->PSSetConstantBuffers(1, 3, frameBuffers);
        ID3D11SamplerState* samplers[3] = {m_ShadowSampler.Get(), m_AnisotropicSampler.Get(), m_LinearClamp.Get()};
        m_Context->PSSetSamplers(0, 3, samplers);
        m_Context->VSSetSamplers(0, 3, samplers);
        ID3D11ShaderResourceView* shadows[1] = {m_ShadowSrv.Get()};
        m_Context->PSSetShaderResources(0, 1, shadows);
        ID3D11ShaderResourceView* environment[3]{};
        m_Environment.GetD3D11Views(environment);
        m_Context->PSSetShaderResources(5, 3, environment);
        f.boundEnvironment = &m_Environment;
        ID3D11ShaderResourceView* local[1] = {m_LocalShadowSrv.Get()};
        m_Context->PSSetShaderResources(10, 1, local);
        ID3D11ShaderResourceView* baked[3] = {m_Baked[0].Get(), m_Baked[1].Get(), m_Baked[2].Get()};
        m_Context->PSSetShaderResources(18, 3, baked);
        // Projected decal maps (t36..t67): albedo / normal of the first 16 decals.
        ID3D11ShaderResourceView* decals[DecalMapDescriptors]{};
        const auto& projected = f.scene.GetProjectedDecals();
        for (std::size_t d = 0; d < projected.size() && 2 * d + 1 < DecalMapDescriptors; ++d)
        {
            if (projected[d].albedoTexture && projected[d].albedoTexture->Backend() == GraphicsBackend::D3D11) decals[2 * d] = projected[d].albedoTexture->GetD3D11View();
            if (projected[d].normalTexture && projected[d].normalTexture->Backend() == GraphicsBackend::D3D11) decals[2 * d + 1] = projected[d].normalTexture->GetD3D11View();
        }
        m_Context->PSSetShaderResources(36, DecalMapDescriptors, decals);
        ID3D11ShaderResourceView* grid[1] = {ProbeGridView()}; // reflection probe grid (t68)
        m_Context->PSSetShaderResources(68, 1, grid);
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
        m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        f.pixelShaderKnown = false;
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
                    const float texels = std::max(x1 - x0, y1 - y0) * .5f * m_ShadowSize;
                    if (texels < 1.0f) continue;
                    if (m_LodEnabled && (!m_ProbeCapture || m_ProbeGridCapture))
                        for (const auto& lod : object.lods)
                            if (texels < lod.maximumPixelDiameter) mesh = lod.mesh.get();
                }
                const bool masked = object.material.AlphaTested();
                ID3D11PixelShader* shader = masked ? m_ShadowMaskPs.Get() : nullptr;
                if (!f.pixelShaderKnown || shader != f.boundPixelShader) { m_Context->PSSetShader(shader, nullptr, 0); f.boundPixelShader = shader; f.pixelShaderKnown = true; }
                DrawObject(f, i, mesh, lightViewProjection, false, masked);
            }
        };
        const D3D11_VIEWPORT shadowViewport{0, 0, static_cast<float>(m_ShadowSize), static_cast<float>(m_ShadowSize), 0, 1};
        m_Context->RSSetViewports(1, &shadowViewport);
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
            const D3D11_VIEWPORT localViewport{0, 0, static_cast<float>(m_LocalShadowSize), static_cast<float>(m_LocalShadowSize), 0, 1};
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
        const auto viewProjection = XMLoadFloat4x4(&f.viewProjection);
        const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(m_Width), static_cast<float>(m_Height), 0, 1};
        m_Context->RSSetViewports(1, &viewport);
        m_Context->ClearDepthStencilView(m_Dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        struct SkyConstants { XMFLOAT4X4 inverseViewProjection; XMFLOAT4 cameraPosition; } sky;
        XMStoreFloat4x4(&sky.inverseViewProjection, XMMatrixInverse(nullptr, viewProjection));
        sky.cameraPosition = {f.cameraPosition.x, f.cameraPosition.y, f.cameraPosition.z, m_NightStars};
        Upload(m_Context, m_SkyBuffer.Get(), &sky, sizeof(sky));
        BindSceneInputs(f);
        m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        m_Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        f.boundMesh = nullptr;
        f.boundRaster = nullptr;
        const auto setRaster = [&](ID3D11RasterizerState* raster) { if (raster != f.boundRaster) { m_Context->RSSetState(raster); f.boundRaster = raster; } };
        const auto sided = [&](const Material& material) { return material.doubleSided ? m_CullNone.Get() : m_CullBack.Get(); };
        const auto geometryPass = [&](ID3D11InputLayout* layout, ID3D11VertexShader* vertex)
        {
            m_Context->IASetInputLayout(layout);
            m_Context->VSSetShader(vertex, nullptr, 0);
            f.boundRaster = nullptr;
        };
        const auto unbind = [&](UINT slot, UINT count)
        {
            ID3D11ShaderResourceView* none[4]{};
            m_Context->PSSetShaderResources(slot, count, none);
        };
        unbind(8, 2); unbind(11, 4);
        const bool mergedMotion = f.motionVectors && f.geometryPrepass;
        const float motionClear[4] = {0, 0, -1, 0};
        // Motion vectors without a geometry prepass: their own depth-tested pass, then the depth starts over.
        if (f.motionVectors && !mergedMotion)
        {
            m_Context->ClearRenderTargetView(m_Motion.rtv.Get(), motionClear);
            ID3D11RenderTargetView* motion = m_Motion.rtv.Get();
            m_Context->OMSetRenderTargets(1, &motion, m_Dsv.Get());
            m_Context->OMSetDepthStencilState(m_DepthWrite.Get(), 0);
            geometryPass(m_MainLayout.Get(), m_MainVs.Get());
            m_Context->PSSetShader(m_MotionPs.Get(), nullptr, 0);
            for (std::size_t i = 0; i < objects.size(); ++i)
            {
                setRaster(sided(objects[i].material));
                DrawObject(f, i, nullptr, viewProjection, true, objects[i].material.AlphaTested());
            }
            m_Context->OMSetRenderTargets(0, nullptr, nullptr);
            m_Context->ClearDepthStencilView(m_Dsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        }
        // Depth / normal (+ motion) prepass, SSAO / GTAO at half resolution; the opaque pass then shades over this depth.
        if (f.geometryPrepass)
        {
            const float zero[4] = {};
            m_Context->ClearRenderTargetView(m_AoGeometry.rtv.Get(), zero);
            if (mergedMotion) m_Context->ClearRenderTargetView(m_Motion.rtv.Get(), motionClear);
            ID3D11RenderTargetView* targets[2] = {m_AoGeometry.rtv.Get(), m_Motion.rtv.Get()};
            m_Context->OMSetRenderTargets(mergedMotion ? 2 : 1, targets, m_Dsv.Get());
            m_Context->OMSetDepthStencilState(m_DepthWrite.Get(), 0);
            geometryPass(m_PrepassLayout.Get(), m_PrepassVs.Get());
            f.pixelShaderKnown = false;
            for (std::size_t i = 0; i < objects.size(); ++i)
            {
                const auto& material = objects[i].material;
                if (material.Transparent()) continue;
                ID3D11PixelShader* shader = m_PrepassPs[material.alphaMasked ? 1 : 0][mergedMotion ? 1 : 0].Get();
                if (!f.pixelShaderKnown || shader != f.boundPixelShader) { m_Context->PSSetShader(shader, nullptr, 0); f.boundPixelShader = shader; f.pixelShaderKnown = true; }
                setRaster(sided(material));
                DrawObject(f, i, nullptr, viewProjection, true, material.alphaMasked);
            }
            if (mergedMotion)
            {
                // Glass in front of opaque surfaces still owns the motion there (transparent history).
                ID3D11RenderTargetView* motion = m_Motion.rtv.Get();
                m_Context->OMSetRenderTargets(1, &motion, m_Dsv.Get());
                m_Context->OMSetDepthStencilState(m_DepthTest.Get(), 0);
                geometryPass(m_MainLayout.Get(), m_MainVs.Get());
                m_Context->PSSetShader(m_MotionPs.Get(), nullptr, 0);
                for (std::size_t i = 0; i < objects.size(); ++i)
                    if (objects[i].material.Transparent())
                    {
                        setRaster(sided(objects[i].material));
                        DrawObject(f, i, nullptr, viewProjection, true, objects[i].material.AlphaTested());
                    }
            }
            m_Context->OMSetRenderTargets(0, nullptr, nullptr);
            ID3D11ShaderResourceView* depth[1] = {m_DepthSrv.Get()};
            m_Context->PSSetShaderResources(9, 1, depth);
            ID3D11ShaderResourceView* geometry[1] = {m_AoGeometry.srv.Get()};
            m_Context->PSSetShaderResources(12, 1, geometry);
            if (m_SsaoEnabled || m_SsaoDebug)
            {
                const D3D11_VIEWPORT half{0, 0, static_cast<float>((m_Width + 1) / 2), static_cast<float>((m_Height + 1) / 2), 0, 1};
                m_Context->RSSetViewports(1, &half);
                ID3D11RenderTargetView* raw = m_Ao[0].rtv.Get();
                m_Context->OMSetRenderTargets(1, &raw, nullptr);
                FullScreen(m_SsaoPs.Get());
                ID3D11RenderTargetView* filtered = m_Ao[1].rtv.Get();
                m_Context->OMSetRenderTargets(1, &filtered, nullptr);
                ID3D11ShaderResourceView* rawView[1] = {m_Ao[0].srv.Get()};
                m_Context->PSSetShaderResources(13, 1, rawView);
                FullScreen(m_SsaoBlurPs.Get());
                m_Context->OMSetRenderTargets(0, nullptr, nullptr);
                ID3D11ShaderResourceView* filteredView[1] = {m_Ao[1].srv.Get()};
                m_Context->PSSetShaderResources(14, 1, filteredView);
                if (m_GiFrame) RecordScreenGi(); // half-resolution viewport, depth / geometry / AO bound
                m_Context->RSSetViewports(1, &viewport);
                f.boundRaster = nullptr;
            }
        }
        // Sky, then the opaque surfaces (with SSR their inputs in targets 1..3; weight cleared = no reflection where
        // nothing opaque is drawn).
        ID3D11RenderTargetView* hdr = m_Hdr.rtv.Get();
        ID3D11DepthStencilView* surfaceDepth = f.geometryPrepass ? m_ReadOnlyDsv.Get() : m_Dsv.Get();
        if (!f.geometryPrepass) unbind(9, 1);
        m_Context->OMSetRenderTargets(1, &hdr, surfaceDepth);
        FullScreen(m_SkyPs.Get());
        f.boundRaster = nullptr;
        if (m_SsrEnabled && !m_Reflection[0].texture)
            for (unsigned r = 0; r < 3; ++r) m_Reflection[r] = MakeTarget(m_Device, m_Width, m_Height, ReflectionFormats[r]);
        if (m_SsrEnabled)
        {
            unbind(21, 3);
            const float zero[4] = {};
            m_Context->ClearRenderTargetView(m_Reflection[1].rtv.Get(), zero);
            ID3D11RenderTargetView* targets[4] = {hdr, m_Reflection[0].rtv.Get(), m_Reflection[1].rtv.Get(), m_Reflection[2].rtv.Get()};
            m_Context->OMSetRenderTargets(4, targets, surfaceDepth);
        }
        m_Context->OMSetDepthStencilState(f.geometryPrepass ? m_DepthReuse.Get() : m_DepthWrite.Get(), 0);
        geometryPass(m_MainLayout.Get(), m_MainVs.Get());
        const bool decalSurfaces = !f.scene.GetProjectedDecals().empty();
        // FastPS: the simplified surface D3D12 picks without sun, SSAO, SSR, volumetric lights and cascade debug.
        const bool fastSurface = m_SunIntensity == 0 && !m_SsaoEnabled && !m_SsrEnabled && !m_LocalVolumetricEnabled && !m_CascadeDebug && m_SsaoSamples < 32;
        m_Context->PSSetShader(decalSurfaces ? (fastSurface ? m_FastDecalsPs.Get() : m_MainDecalsPs.Get()) : (fastSurface ? m_FastPs.Get() : m_MainPs.Get()), nullptr, 0);
        std::vector<std::size_t> glassObjects, blendObjects;
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            const auto& material = objects[i].material;
            if (material.glass) { glassObjects.push_back(i); continue; }
            if (material.alphaBlend) { blendObjects.push_back(i); continue; }
            setRaster(sided(material));
            DrawObject(f, i, nullptr, viewProjection, true, true);
        }
        // Toon outlines (inverted hull) for opaque toon materials with an outline width; they write depth.
        bool outlines = false;
        for (const auto& object : objects)
            outlines |= object.material.characterType == 4 && object.material.outline > 0 && !object.material.glass && !object.material.alphaBlend && !object.particles;
        if (outlines)
        {
            unbind(9, 1);
            m_Context->OMSetRenderTargets(1, &hdr, m_Dsv.Get());
            m_Context->OMSetDepthStencilState(m_DepthWrite.Get(), 0);
            geometryPass(m_OutlineLayout.Get(), m_OutlineVs.Get());
            m_Context->PSSetShader(m_OutlinePs.Get(), nullptr, 0);
            setRaster(m_CullFront.Get());
            for (std::size_t i = 0; i < objects.size(); ++i)
            {
                const auto& material = objects[i].material;
                if (material.characterType == 4 && material.outline > 0 && !material.glass && !material.alphaBlend && !objects[i].particles)
                    DrawObject(f, i, nullptr, viewProjection, true, true);
            }
        }
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        ID3D11ShaderResourceView* depth[1] = {m_DepthSrv.Get()};
        if (m_SsrEnabled)
        {
            // One full-screen pass over the opaque pass's SSR inputs.
            CopyHdrToSceneColor();
            ID3D11ShaderResourceView* scene[2] = {m_SceneColor.srv.Get(), m_DepthSrv.Get()};
            m_Context->PSSetShaderResources(8, 2, scene);
            ID3D11ShaderResourceView* inputs[3] = {m_Reflection[0].srv.Get(), m_Reflection[1].srv.Get(), m_Reflection[2].srv.Get()};
            m_Context->PSSetShaderResources(21, 3, inputs);
            m_Context->OMSetRenderTargets(1, &hdr, nullptr);
            FullScreen(m_SsrComposePs.Get());
            m_Context->OMSetRenderTargets(0, nullptr, nullptr);
            unbind(21, 3);
            f.boundRaster = nullptr;
        }
        const auto byDistance = [&](std::vector<std::size_t>& list)
        {
            const auto distanceSquared = [&](std::size_t index)
            {
                const auto& p = objects[index].transform.position;
                const float x = p.x - f.cameraPosition.x, y = p.y - f.cameraPosition.y, z = p.z - f.cameraPosition.z;
                return x*x + y*y + z*z;
            };
            std::stable_sort(list.begin(), list.end(), [&](std::size_t a, std::size_t b) { return distanceSquared(a) > distanceSquared(b); });
        };
        if (!glassObjects.empty() && !m_OitEnabled)
        {
            // Sorted glass, far to near: each refracts the image with the glass behind it.
            byDistance(glassObjects);
            for (const auto index : glassObjects)
            {
                CopyHdrToSceneColor();
                ID3D11ShaderResourceView* scene[2] = {m_SceneColor.srv.Get(), m_DepthSrv.Get()};
                m_Context->PSSetShaderResources(8, 2, scene);
                m_Context->OMSetRenderTargets(1, &hdr, m_ReadOnlyDsv.Get());
                m_Context->OMSetDepthStencilState(m_DepthTest.Get(), 0);
                geometryPass(m_MainLayout.Get(), m_MainVs.Get());
                m_Context->PSSetShader(m_GlassPs.Get(), nullptr, 0);
                setRaster(m_CullBack.Get());
                DrawObject(f, index, nullptr, viewProjection, true, true);
            }
        }
        if (!glassObjects.empty() && m_OitEnabled)
        {
            if (!m_OitAccumulation.texture)
            {
                m_OitAccumulation = MakeTarget(m_Device, m_Width, m_Height, DXGI_FORMAT_R16G16B16A16_FLOAT);
                m_OitRevealage = MakeTarget(m_Device, m_Width, m_Height, DXGI_FORMAT_R16_FLOAT);
            }
            CopyHdrToSceneColor();
            ID3D11ShaderResourceView* scene[2] = {m_SceneColor.srv.Get(), m_DepthSrv.Get()};
            m_Context->PSSetShaderResources(8, 2, scene);
            const float zero[4] = {}, one[4] = {1, 1, 1, 1};
            m_Context->ClearRenderTargetView(m_OitAccumulation.rtv.Get(), zero);
            m_Context->ClearRenderTargetView(m_OitRevealage.rtv.Get(), one);
            ID3D11RenderTargetView* targets[2] = {m_OitAccumulation.rtv.Get(), m_OitRevealage.rtv.Get()};
            m_Context->OMSetRenderTargets(2, targets, m_ReadOnlyDsv.Get());
            m_Context->OMSetBlendState(m_OitBlend.Get(), nullptr, 0xFFFFFFFF);
            m_Context->OMSetDepthStencilState(m_DepthTest.Get(), 0);
            geometryPass(m_MainLayout.Get(), m_MainVs.Get());
            m_Context->PSSetShader(m_GlassOitPs.Get(), nullptr, 0);
            for (const auto index : glassObjects)
            {
                setRaster(sided(objects[index].material));
                DrawObject(f, index, nullptr, viewProjection, true, true);
            }
            m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
            // Composite (PostProcess.hlsl OitComposePS: t0 scene, t1 accumulation, t2 revealage, s0 linear clamp).
            m_Context->OMSetRenderTargets(1, &hdr, nullptr);
            ID3D11ShaderResourceView* oit[3] = {m_SceneColor.srv.Get(), m_OitAccumulation.srv.Get(), m_OitRevealage.srv.Get()};
            m_Context->PSSetShaderResources(0, 3, oit);
            ID3D11SamplerState* clamp = m_LinearClamp.Get();
            m_Context->PSSetSamplers(0, 1, &clamp);
            FullScreen(m_OitComposePs.Get(), m_PostVs.Get());
            m_Context->OMSetRenderTargets(0, nullptr, nullptr);
            unbind(0, 3);
            BindSceneInputs(f);
            f.boundRaster = nullptr;
            f.boundConstants = nullptr;
        }
        if (!blendObjects.empty())
        {
            // Alpha-blended surfaces (glTF BLEND): lit like opaque ones, back to front, depth tested but not written.
            byDistance(blendObjects);
            m_Context->PSSetShaderResources(9, 1, depth);
            m_Context->OMSetRenderTargets(1, &hdr, m_ReadOnlyDsv.Get());
            m_Context->OMSetBlendState(m_AlphaBlend.Get(), nullptr, 0xFFFFFFFF);
            m_Context->OMSetDepthStencilState(m_DepthTest.Get(), 0);
            geometryPass(m_MainLayout.Get(), m_MainVs.Get());
            m_Context->PSSetShader(m_MainPs.Get(), nullptr, 0);
            for (const auto index : blendObjects)
            {
                setRaster(sided(objects[index].material));
                DrawObject(f, index, nullptr, viewProjection, true, true);
            }
            m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        CpuMark(f, 3);
    }

    void D3D11Pipeline::RecordPost(Frame& f, ID3D11RenderTargetView* target)
    {
        using namespace DirectX;
        const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(m_Width), static_cast<float>(m_Height), 0, 1};
        ID3D11RenderTargetView* hdr = m_Hdr.rtv.Get();
        const auto unbind = [&](UINT slot, UINT count)
        {
            ID3D11ShaderResourceView* none[16]{};
            m_Context->PSSetShaderResources(slot, count, none);
        };
        ID3D11ShaderResourceView* depth[1] = {m_DepthSrv.Get()};
        if (m_FogEnabled && m_FogDensity > 0 && !m_CascadeDebug && !m_MotionDebug)
        {
            if (!m_FogBlending) CopyHdrToSceneColor();
            ID3D11ShaderResourceView* scene[2] = {m_SceneColor.srv.Get(), m_DepthSrv.Get()};
            m_Context->PSSetShaderResources(8, 2, scene);
            if (m_HalfFog && (m_VolumetricEnabled || m_LocalVolumetricEnabled))
            {
                // Volumetric fog at half (quarter from 3200 px wide) resolution, then composed at full resolution.
                const unsigned fogScale = m_Width >= 3200 ? 4 : 2;
                const D3D11_VIEWPORT half{0, 0, static_cast<float>((m_Width + fogScale - 1) / fogScale), static_cast<float>((m_Height + fogScale - 1) / fogScale), 0, 1};
                unbind(11, 1);
                ID3D11RenderTargetView* fog = m_HalfFogTarget.rtv.Get();
                m_Context->OMSetRenderTargets(1, &fog, nullptr);
                m_Context->RSSetViewports(1, &half);
                m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
                FullScreen(m_FogHalfPs.Get());
                m_Context->OMSetRenderTargets(1, &hdr, nullptr);
                ID3D11ShaderResourceView* halfFog[1] = {m_HalfFogTarget.srv.Get()};
                m_Context->PSSetShaderResources(11, 1, halfFog);
                m_Context->RSSetViewports(1, &viewport);
                m_Context->OMSetBlendState(m_FogBlending ? m_FogBlend.Get() : nullptr, nullptr, 0xFFFFFFFF);
                FullScreen(m_FogBlending ? m_FogComposePs.Get() : m_FogComposeReferencePs.Get());
            }
            else
            {
                m_Context->OMSetRenderTargets(1, &hdr, nullptr);
                m_Context->OMSetBlendState(m_FogBlending ? m_FogBlend.Get() : nullptr, nullptr, 0xFFFFFFFF);
                FullScreen(m_FogBlending ? m_FogPs.Get() : m_FogReferencePs.Get());
            }
            m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }
        // Falling rain / snow over the lit scene (premultiplied, behind scene depth), before TAA and post.
        if ((m_Weather.rain > 0 || m_Weather.snow > 0) && !m_CascadeDebug && !m_MotionDebug && !m_ProbeCapture)
        {
            m_Context->OMSetRenderTargets(1, &hdr, nullptr);
            m_Context->PSSetShaderResources(9, 1, depth);
            m_Context->OMSetBlendState(m_PrecipitationBlend.Get(), nullptr, 0xFFFFFFFF);
            FullScreen(m_PrecipitationPs.Get());
            m_Context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        }
        // Post-processing (PostProcess.hlsl): its t0..t3 and s0 replace the scene inputs.
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        unbind(0, 16);
        if (m_ProbeCapture)
        {
            // Probe faces keep the linear HDR scene (target: an R16G16B16A16_FLOAT texture of the pipeline's size).
            ComPtr<ID3D11Resource> resource;
            target->GetResource(resource.GetAddressOf());
            m_Context->CopyResource(resource.Get(), m_Hdr.texture.Get());
            CpuMark(f, 4);
            return;
        }
        ID3D11SamplerState* clamp = m_LinearClamp.Get();
        m_Context->PSSetSamplers(0, 1, &clamp);
        ID3D11ShaderResourceView* input = m_Hdr.srv.Get();
        if (m_TaaEnabled)
        {
            // TAA history lives on the unjittered output grid; motion vectors connect the jittered grids.
            const float taa[20] = {m_TaaHistoryValid ? 1.0f : 0.0f, 0, m_PreviousJitterUv.x, m_PreviousJitterUv.y, f.jitterUv.x, f.jitterUv.y, 0};
            UploadPost(taa, sizeof(taa));
            ID3D11RenderTargetView* history = m_TaaHistory[m_TaaWrite].rtv.Get();
            m_Context->OMSetRenderTargets(1, &history, nullptr);
            ID3D11ShaderResourceView* inputs[4] = {m_Hdr.srv.Get(), nullptr, m_Motion.srv.Get(), m_TaaHistory[1 - m_TaaWrite].srv.Get()};
            m_Context->PSSetShaderResources(0, 4, inputs);
            FullScreen(m_TaaPs.Get(), m_PostVs.Get());
            m_Context->OMSetRenderTargets(0, nullptr, nullptr);
            unbind(0, 4);
            input = m_TaaHistory[m_TaaWrite].srv.Get();
        }
        // One staging copy in flight: while it is unread, a new copy would keep it busy forever.
        if (m_AutoExposure && !m_MeterPending)
        {
            const D3D11_VIEWPORT meter{0, 0, 64, 64, 0, 1};
            m_Context->RSSetViewports(1, &meter);
            ID3D11RenderTargetView* meterTarget = m_Meter.rtv.Get();
            m_Context->OMSetRenderTargets(1, &meterTarget, nullptr);
            m_Context->PSSetShaderResources(0, 1, &input);
            FullScreen(m_MeterPs.Get(), m_PostVs.Get());
            m_Context->OMSetRenderTargets(0, nullptr, nullptr);
            m_Context->CopyResource(m_MeterReadback.Get(), m_Meter.texture.Get());
            m_MeterPending = true;
            m_MeterDeltaTime = m_ExposureDeltaTime;
        }
        PostConstants post{std::exp2(m_ExposureEV + m_ExposureCompensation), m_BloomEnabled ? m_BloomStrength : 0.0f, 1.0f, 0.5f, 0, 0,
            m_MotionDebug ? 1.0f : 0.0f, m_FilmicToneMapping ? 1.f : 0.f, m_ColorGrade, m_Filters, {float(m_PostFrame++ % 4096), 0, 0, 0}};
        if (post.strength > 0)
        {
            const D3D11_VIEWPORT bloomViewport{0, 0, static_cast<float>(m_BloomWidth), static_cast<float>(m_BloomHeight), 0, 1};
            m_Context->RSSetViewports(1, &bloomViewport);
            const auto pass = [&](unsigned destination, ID3D11ShaderResourceView* source, ID3D11PixelShader* shader)
            {
                unbind(0, 1);
                ID3D11RenderTargetView* bloom = m_Bloom[destination].rtv.Get();
                m_Context->OMSetRenderTargets(1, &bloom, nullptr);
                m_Context->PSSetShaderResources(0, 1, &source);
                UploadPost(&post, sizeof(post));
                FullScreen(shader, m_PostVs.Get());
                m_Context->OMSetRenderTargets(0, nullptr, nullptr);
            };
            pass(0, input, m_BloomExtractPs.Get());
            post.stepX = 2.0f / m_BloomWidth;
            pass(1, m_Bloom[0].srv.Get(), m_BloomBlurPs.Get());
            post.stepX = 0; post.stepY = 2.0f / m_BloomHeight;
            pass(0, m_Bloom[1].srv.Get(), m_BloomBlurPs.Get());
            unbind(0, 1);
        }
        m_Context->RSSetViewports(1, &viewport);
        m_Context->OMSetRenderTargets(1, &target, nullptr);
        ID3D11ShaderResourceView* inputs[4] = {input, m_Bloom[0].srv.Get(), m_Motion.srv.Get(), nullptr};
        m_Context->PSSetShaderResources(0, 4, inputs);
        UploadPost(&post, sizeof(post));
        FullScreen(m_PostPs.Get(), m_PostVs.Get());
        if (m_SsaoDebug && f.geometryPrepass)
        {
            // The AO term over the image (Cube.hlsl SsaoDebugPS with the scene inputs).
            unbind(0, 4);
            BindSceneInputs(f);
            ID3D11ShaderResourceView* ao[3] = {m_AoGeometry.srv.Get(), m_Ao[0].srv.Get(), m_Ao[1].srv.Get()};
            m_Context->PSSetShaderResources(12, 3, ao);
            m_Context->PSSetShaderResources(9, 1, depth);
            FullScreen(m_SsaoDebugPs.Get());
        }
        // Targets are written again next frame: leave nothing reading them.
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        unbind(0, 16);
        unbind(21, 3);
        CpuMark(f, 4);
    }

    void D3D11Pipeline::UploadDeformedStreams(const Frame& f)
    {
        const std::uint64_t bytes = PlanDeformedStreams(f.frameObjects, m_DeformedStreams);
        if (!bytes) return;
        if (m_StreamCapacity < bytes)
        {
            if (bytes * 2 > UINT_MAX) throw std::runtime_error("Cloth / particle streams exceed 4 GiB.");
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = static_cast<UINT>(bytes * 2);
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.BindFlags = D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            Check(m_Device->CreateBuffer(&desc, nullptr, m_StreamBuffer.ReleaseAndGetAddressOf()), "Cloth stream buffer creation failed.");
            m_StreamCapacity = bytes * 2;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        Check(m_Context->Map(m_StreamBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Cloth stream map failed.");
        PackDeformedStreams(f.frameObjects, m_DeformedStreams, static_cast<unsigned char*>(mapped.pData));
        m_Context->Unmap(m_StreamBuffer.Get(), 0);
    }

    void D3D11Pipeline::DrawScene(ID3D11RenderTargetView* target, const Scene& scene, const DirectX::XMFLOAT4X4& unjitteredViewProjection,
        const DirectX::XMFLOAT3& cameraPosition)
    {
        if (!target) throw std::invalid_argument("D3D11 scene target missing.");
        {
            ComPtr<ID3D11Resource> resource;
            target->GetResource(resource.GetAddressOf());
            ComPtr<ID3D11Texture2D> texture;
            D3D11_TEXTURE2D_DESC desc{};
            if (SUCCEEDED(resource.As(&texture))) texture->GetDesc(&desc);
            if (desc.Width != m_Width || desc.Height != m_Height) throw std::invalid_argument("Scene target dimensions do not match the HDR buffer.");
        }
        CompleteExposure(); // an earlier frame's meter, when the GPU has finished it
        // Screen-space GI needs GTAO (geometry prepass) and TAA (last frame's output); decided before PlanView writes
        // the lighting constants (hybridOptions).
        m_GiFrame = m_ScreenGi && m_GtaoEnabled && m_SsaoEnabled && m_TaaEnabled && !m_ProbeCapture && m_GiPs && m_GiBlurPs;
        if (!m_GiFrame) m_GiHistoryValid = false;
        Frame f(scene, unjitteredViewProjection, cameraPosition);
        PlanVisibility(f);
        CpuMark(f, 0);
        PlanView(f);
        f.geometryPrepass = m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled;
        f.motionVectors = m_TaaEnabled || m_MotionDebug;
        f.cameraVisible.assign(f.frameObjects.size(), -1);
        f.cameraConstants.assign(f.frameObjects.size(), UINT_MAX);
        f.cameraGeneration = m_RingGeneration;
        m_CurrentMorphs.resize(f.frameObjects.size());
        UploadDeformedStreams(f);
        Upload(m_Context, m_LightBuffer.Get(), &f.lightConstants, sizeof(f.lightConstants));
        Upload(m_Context, m_DecalBuffer.Get(), &f.projectedDecals, f.ProjectedDecalBytes());
        ID3D11Buffer* frameBuffers[2] = {m_LightBuffer.Get(), m_DecalBuffer.Get()};
        m_Context->VSSetConstantBuffers(2, 2, frameBuffers);
        m_Context->PSSetConstantBuffers(2, 2, frameBuffers);
        RecordShadows(f);
        RecordCamera(f);
        RecordPost(f, target);
        FinishHistory(f);
        m_GiPreviousViewProjection = unjitteredViewProjection; m_GiHistoryValid = m_GiFrame;
        if (m_TaaEnabled) m_TaaWrite = 1 - m_TaaWrite;
        CpuMark(f, 5);
    }

    // Screen-space GI, the D3D12 GI passes without rays: trace + temporal into this frame's history target (t15 = last
    // frame's, t17 = last frame's TAA output), then the depth / normal filter into the result the opaque pass reads (t16).
    void D3D11Pipeline::RecordScreenGi()
    {
        struct { DirectX::XMFLOAT4X4 previousViewProjection; DirectX::XMFLOAT4 options; } constants{
            m_GiPreviousViewProjection, {m_GiHistoryValid ? 1.f : 0.f, 1.f, m_TaaHistoryValid ? 1.f : 0.f, 0.f}};
        Upload(m_Context, m_GiBuffer.Get(), &constants, sizeof(constants));
        ID3D11Buffer* buffer = m_GiBuffer.Get();
        m_Context->PSSetConstantBuffers(4, 1, &buffer);
        const unsigned previous = m_GiCurrent, current = m_GiCurrent ^ 1u;
        ID3D11ShaderResourceView* none[3] = {};
        m_Context->PSSetShaderResources(15, 3, none); // the filtered result and both histories become targets below
        ID3D11RenderTargetView* target = m_Gi[current].rtv.Get();
        m_Context->OMSetRenderTargets(1, &target, nullptr);
        ID3D11ShaderResourceView* traceInputs[3] = {m_Gi[previous].srv.Get(), nullptr, m_TaaHistory[1 - m_TaaWrite].srv.Get()};
        m_Context->PSSetShaderResources(15, 3, traceInputs);
        FullScreen(m_GiPs.Get());
        target = m_Gi[2].rtv.Get();
        m_Context->OMSetRenderTargets(1, &target, nullptr);
        ID3D11ShaderResourceView* filterInputs[3] = {m_Gi[current].srv.Get(), nullptr, nullptr};
        m_Context->PSSetShaderResources(15, 3, filterInputs);
        FullScreen(m_GiBlurPs.Get());
        m_Context->OMSetRenderTargets(0, nullptr, nullptr);
        ID3D11ShaderResourceView* result[3] = {nullptr, m_Gi[2].srv.Get(), nullptr};
        m_Context->PSSetShaderResources(15, 3, result);
        m_GiCurrent = current;
    }
}