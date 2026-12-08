#include "D3D11Renderer2D.h"
#include "Engine/renderer/raster/RasterShader.h"
#include "Engine/renderer/resources/Texture.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace e999
{
    namespace
    {
        void Check2D(HRESULT result, const char* what)
        {
            if (FAILED(result)) throw std::runtime_error(std::string("D3D11 2D renderer: ") + what + " failed.");
        }

        std::filesystem::path SpriteShaderFile()
        {
            wchar_t executable[32768]{};
            GetModuleFileNameW(nullptr, executable, 32768);
            return std::filesystem::path(executable).parent_path() / L"Shaders" / L"Sprite2D.hlsl";
        }

        struct FrameConstants
        {
            DirectX::XMFLOAT4X4 viewProjection;
            std::uint32_t baseInstance, pointSampling;
            float outputScale, padding;
            float spare[12];
        };
        static_assert(sizeof(FrameConstants) % 16 == 0, "constant buffer size");
    }

    D3D11Renderer2D::D3D11Renderer2D(const D3D11Device& device, GraphicsContext& context) : m_Device(device)
    {
        auto* gpu = device.GetDevice();
        const auto file = SpriteShaderFile();
        const auto vs = LoadRasterShader(file, "SpriteVS", "vs_5_0");
        const auto ps = LoadRasterShader(file, "SpritePS", "ps_5_0");
        Check2D(gpu->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_Vs), "vertex shader");
        Check2D(gpu->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_Ps), "pixel shader");
        D3D11_BLEND_DESC blend{};
        auto& target = blend.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        Check2D(gpu->CreateBlendState(&blend, &m_Blend), "blend state");
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        raster.ScissorEnable = FALSE;
        Check2D(gpu->CreateRasterizerState(&raster, &m_Raster), "rasterizer state");
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
        Check2D(gpu->CreateDepthStencilState(&depth, &m_Depth), "depth state");
        D3D11_SAMPLER_DESC sampler{};
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        Check2D(gpu->CreateSamplerState(&sampler, &m_Point), "point sampler");
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        Check2D(gpu->CreateSamplerState(&sampler, &m_Linear), "linear sampler");
        D3D11_BUFFER_DESC constants{sizeof(FrameConstants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        Check2D(gpu->CreateBuffer(&constants, nullptr, &m_Constants), "constant buffer");
        m_White = std::make_shared<Texture>(device, context, 1, 1, std::vector<std::uint8_t>{255, 255, 255, 255});
    }

    D3D11Renderer2D::~D3D11Renderer2D() = default;

    void D3D11Renderer2D::Draw(ID3D11RenderTargetView* target, UINT width, UINT height, const Sprite2DFrame& frame)
    {
        if (!target || !width || !height) throw std::invalid_argument("2D renderer needs a render target.");
        auto* context = m_Device.GetContext();
        context->ClearRenderTargetView(target, frame.clear);
        m_DrawCalls = 0;
        if (frame.instances.empty()) return;
        if (m_Capacity < frame.instances.size())
        {
            const std::size_t capacity = std::max<std::size_t>(1024, std::min(Sprite2DFrame::MaxSprites, frame.instances.size() * 3 / 2));
            D3D11_BUFFER_DESC desc{UINT(capacity * sizeof(SpriteInstance)), D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE,
                D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(SpriteInstance)};
            m_InstanceView.Reset();
            m_Instances.Reset();
            Check2D(m_Device.GetDevice()->CreateBuffer(&desc, nullptr, &m_Instances), "instance buffer");
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_UNKNOWN;
            view.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            view.Buffer.NumElements = UINT(capacity);
            Check2D(m_Device.GetDevice()->CreateShaderResourceView(m_Instances.Get(), &view, &m_InstanceView), "instance view");
            m_Capacity = capacity;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        Check2D(context->Map(m_Instances.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "instance map");
        std::memcpy(mapped.pData, frame.instances.data(), frame.instances.size() * sizeof(SpriteInstance));
        context->Unmap(m_Instances.Get(), 0);

        const float factor[4]{};
        const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
        ID3D11Buffer* constants = m_Constants.Get();
        ID3D11ShaderResourceView* instances = m_InstanceView.Get();
        ID3D11SamplerState* samplers[2] = {m_Point.Get(), m_Linear.Get()};
        context->OMSetRenderTargets(1, &target, nullptr);
        context->OMSetBlendState(m_Blend.Get(), factor, 0xFFFFFFFF);
        context->OMSetDepthStencilState(m_Depth.Get(), 0);
        context->RSSetState(m_Raster.Get());
        context->RSSetViewports(1, &viewport);
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(m_Vs.Get(), nullptr, 0);
        context->VSSetConstantBuffers(0, 1, &constants);
        context->VSSetShaderResources(0, 1, &instances);
        context->PSSetShader(m_Ps.Get(), nullptr, 0);
        context->PSSetConstantBuffers(0, 1, &constants);
        context->PSSetSamplers(0, 2, samplers);
        for (const auto& batch : frame.batches)
        {
            FrameConstants values{};
            values.viewProjection = frame.viewProjection;
            values.baseInstance = batch.first;
            values.pointSampling = batch.pointSampling ? 1u : 0u;
            values.outputScale = frame.outputScale;
            Check2D(context->Map(m_Constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "constant map");
            std::memcpy(mapped.pData, &values, sizeof(values));
            context->Unmap(m_Constants.Get(), 0);
            const Texture* texture = batch.texture ? batch.texture : m_White.get();
            ID3D11ShaderResourceView* image = texture->GetD3D11View();
            if (!image) throw std::runtime_error("2D renderer: a sprite texture has no D3D11 view.");
            context->PSSetShaderResources(1, 1, &image);
            context->DrawInstanced(6, batch.count, 0, 0);
            ++m_DrawCalls;
        }
        ID3D11ShaderResourceView* none[2] = {};
        ID3D11RenderTargetView* noTarget = nullptr;
        context->VSSetShaderResources(0, 1, none);
        context->PSSetShaderResources(1, 1, none);
        context->OMSetRenderTargets(1, &noTarget, nullptr);
        context->OMSetBlendState(nullptr, factor, 0xFFFFFFFF);
    }
}
