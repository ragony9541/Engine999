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

    }

    D3D11Renderer2D::D3D11Renderer2D(const D3D11Device& device, GraphicsContext& context) : m_Device(device)
    {
        auto* gpu = device.GetDevice();
        const auto file = SpriteShaderFile();
        const auto vs = LoadRasterShader(file, "SpriteVS", "vs_5_0");
        const auto ps = LoadRasterShader(file, "SpritePS", "ps_5_0");
        Check2D(gpu->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_Vs), "vertex shader");
        Check2D(gpu->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_Ps), "pixel shader");
        const auto occluder = LoadRasterShader(file, "OccluderPS", "ps_5_0");
        Check2D(gpu->CreatePixelShader(occluder->GetBufferPointer(), occluder->GetBufferSize(), nullptr, &m_OccluderPs), "occluder shader");
        D3D11_BLEND_DESC blend{};
        auto& target = blend.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        Check2D(gpu->CreateBlendState(&blend, &m_Blend), "blend state");
        target.SrcBlend = target.SrcBlendAlpha = target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_ONE;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_MAX;
        Check2D(gpu->CreateBlendState(&blend, &m_MaxBlend), "max blend state");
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
        D3D11_BUFFER_DESC constants{sizeof(Sprite2DFrame::Constants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        Check2D(gpu->CreateBuffer(&constants, nullptr, &m_Constants), "constant buffer");
        D3D11_BUFFER_DESC lights{UINT(Sprite2DFrame::MaxLights * sizeof(Light2D)), D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE,
            D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Light2D)};
        Check2D(gpu->CreateBuffer(&lights, nullptr, &m_Lights), "light buffer");
        D3D11_SHADER_RESOURCE_VIEW_DESC lightView{};
        lightView.Format = DXGI_FORMAT_UNKNOWN;
        lightView.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        lightView.Buffer.NumElements = UINT(Sprite2DFrame::MaxLights);
        Check2D(gpu->CreateShaderResourceView(m_Lights.Get(), &lightView, &m_LightView), "light view");
        m_White = std::make_shared<Texture>(device, context, 1, 1, std::vector<std::uint8_t>{255, 255, 255, 255});
    }

    D3D11Renderer2D::~D3D11Renderer2D() = default;

    void D3D11Renderer2D::Draw(ID3D11RenderTargetView* target, UINT width, UINT height, const Sprite2DFrame& frame)
    {
        if (!target || !width || !height) throw std::invalid_argument("2D renderer needs a render target.");
        auto* context = m_Device.GetContext();
        m_DrawCalls = 0;
        if (frame.instances.empty())
        {
            context->ClearRenderTargetView(target, frame.clear);
            return;
        }
        if (m_Capacity < frame.instances.size())
        {
            const std::size_t capacity = std::max<std::size_t>(1024, std::min(2 * Sprite2DFrame::MaxSprites, frame.instances.size() * 3 / 2));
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
        const std::size_t lightCount = std::min(frame.lights.size(), Sprite2DFrame::MaxLights);
        if (lightCount)
        {
            Check2D(context->Map(m_Lights.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "light map");
            std::memcpy(mapped.pData, frame.lights.data(), lightCount * sizeof(Light2D));
            context->Unmap(m_Lights.Get(), 0);
        }
        const bool shadows = frame.lit && frame.shadowSize[0] && frame.shadowSize[1] && !frame.occluderBatches.empty();
        if (shadows && (!m_Occlusion || m_OcclusionSize[0] != frame.shadowSize[0] || m_OcclusionSize[1] != frame.shadowSize[1]))
        {
            m_OcclusionView.Reset();
            m_OcclusionTarget.Reset();
            m_Occlusion.Reset();
            D3D11_TEXTURE2D_DESC desc{frame.shadowSize[0], frame.shadowSize[1], 1, 1, DXGI_FORMAT_R8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT,
                D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
            Check2D(m_Device.GetDevice()->CreateTexture2D(&desc, nullptr, &m_Occlusion), "occlusion map");
            Check2D(m_Device.GetDevice()->CreateRenderTargetView(m_Occlusion.Get(), nullptr, &m_OcclusionTarget), "occlusion target");
            Check2D(m_Device.GetDevice()->CreateShaderResourceView(m_Occlusion.Get(), nullptr, &m_OcclusionView), "occlusion view");
            m_OcclusionSize[0] = frame.shadowSize[0];
            m_OcclusionSize[1] = frame.shadowSize[1];
        }

        const float factor[4]{};
        ID3D11Buffer* constants = m_Constants.Get();
        ID3D11ShaderResourceView* instances = m_InstanceView.Get();
        ID3D11ShaderResourceView* lightView = m_LightView.Get();
        ID3D11SamplerState* samplers[2] = {m_Point.Get(), m_Linear.Get()};
        context->OMSetDepthStencilState(m_Depth.Get(), 0);
        context->RSSetState(m_Raster.Get());
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(m_Vs.Get(), nullptr, 0);
        context->VSSetConstantBuffers(0, 1, &constants);
        context->VSSetShaderResources(0, 1, &instances);
        context->PSSetConstantBuffers(0, 1, &constants);
        context->PSSetSamplers(0, 2, samplers);
        context->PSSetShaderResources(4, 1, &lightView);
        const auto view = [&](const Texture* texture)
        {
            ID3D11ShaderResourceView* result = (texture ? texture : m_White.get())->GetD3D11View();
            if (!result) throw std::runtime_error("2D renderer: a sprite texture has no D3D11 view.");
            return result;
        };
        const auto draw = [&](const Sprite2DBatch& batch, bool occluder)
        {
            const auto values = frame.BatchConstants(batch, occluder);
            Check2D(context->Map(m_Constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "constant map");
            std::memcpy(mapped.pData, &values, sizeof(values));
            context->Unmap(m_Constants.Get(), 0);
            ID3D11ShaderResourceView* images[3] = {view(batch.texture), view(batch.normal),
                shadows && !occluder ? m_OcclusionView.Get() : view(nullptr)};
            context->PSSetShaderResources(1, 3, images);
            context->DrawInstanced(6, batch.count, 0, 0);
            ++m_DrawCalls;
        };
        if (shadows)
        {
            const float zero[4]{};
            ID3D11RenderTargetView* occlusion = m_OcclusionTarget.Get();
            ID3D11ShaderResourceView* unbound[3] = {};
            context->PSSetShaderResources(1, 3, unbound);
            context->OMSetRenderTargets(1, &occlusion, nullptr);
            context->ClearRenderTargetView(occlusion, zero);
            context->OMSetBlendState(m_MaxBlend.Get(), factor, 0xFFFFFFFF);
            const D3D11_VIEWPORT viewport{0, 0, float(frame.shadowSize[0]), float(frame.shadowSize[1]), 0, 1};
            context->RSSetViewports(1, &viewport);
            context->PSSetShader(m_OccluderPs.Get(), nullptr, 0);
            for (const auto& batch : frame.occluderBatches) draw(batch, true);
        }
        context->OMSetRenderTargets(1, &target, nullptr);
        context->ClearRenderTargetView(target, frame.clear);
        context->OMSetBlendState(m_Blend.Get(), factor, 0xFFFFFFFF);
        const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
        context->RSSetViewports(1, &viewport);
        context->PSSetShader(m_Ps.Get(), nullptr, 0);
        for (const auto& batch : frame.batches) draw(batch, false);
        ID3D11ShaderResourceView* none[4] = {};
        ID3D11RenderTargetView* noTarget = nullptr;
        context->VSSetShaderResources(0, 1, none);
        context->PSSetShaderResources(1, 4, none);
        context->OMSetRenderTargets(1, &noTarget, nullptr);
        context->OMSetBlendState(nullptr, factor, 0xFFFFFFFF);
    }
}
