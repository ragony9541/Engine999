#include "D3D11DisplayScaler.h"
#include "Engine/renderer/raster/RasterShader.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>

namespace e999
{
    namespace
    {
        void CheckDisplay(HRESULT result, const char* what)
        {
            if (FAILED(result)) throw std::runtime_error(std::string("D3D11 display scaler: ") + what + " failed.");
        }
    }

    D3D11DisplayScaler::D3D11DisplayScaler(const D3D11Device& device) : m_Device(device)
    {
        auto* gpu = device.GetDevice();
        wchar_t executable[32768]{};
        GetModuleFileNameW(nullptr, executable, 32768);
        const auto file = std::filesystem::path(executable).parent_path() / L"Shaders" / L"Display.hlsl";
        const auto cs = LoadRasterShader(file, "CSMain", "cs_5_0");
        CheckDisplay(gpu->CreateComputeShader(cs->GetBufferPointer(), cs->GetBufferSize(), nullptr, &m_Scale), "scaler shader");
        const auto vs = LoadRasterShader(file, "VSOverlay", "vs_5_0");
        const auto ps = LoadRasterShader(file, "PSOverlay", "ps_5_0");
        CheckDisplay(gpu->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_OverlayVs), "overlay vertex shader");
        CheckDisplay(gpu->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_OverlayPs), "overlay pixel shader");
        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        CheckDisplay(gpu->CreateInputLayout(elements, 4, vs->GetBufferPointer(), vs->GetBufferSize(), &m_OverlayLayout), "overlay input layout");
        D3D11_BLEND_DESC blend{};
        auto& target = blend.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        CheckDisplay(gpu->CreateBlendState(&blend, &m_Blend), "overlay blend");
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        CheckDisplay(gpu->CreateRasterizerState(&raster, &m_Raster), "overlay rasterizer");
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
        CheckDisplay(gpu->CreateDepthStencilState(&depth, &m_Depth), "overlay depth");
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.MaxAnisotropy = 1;
        sampler.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        CheckDisplay(gpu->CreateSamplerState(&sampler, &m_Sampler), "sampler");
        D3D11_BUFFER_DESC constants{64, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        CheckDisplay(gpu->CreateBuffer(&constants, nullptr, &m_Constants), "constants");
    }

    void D3D11DisplayScaler::Resize(UINT rw, UINT rh, UINT dw, UINT dh)
    {
        if (!rw || !rh || !dw || !dh) throw std::invalid_argument("Zero render/display resolution.");
        if (rw != m_RenderWidth || rh != m_RenderHeight)
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = rw;
            desc.Height = rh;
            desc.MipLevels = desc.ArraySize = 1;
            desc.Format = m_Hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_TYPELESS;
            desc.SampleDesc.Count = 1;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            m_SourceRtv.Reset();
            m_SourceView.Reset();
            m_SourceTexture.Reset();
            CheckDisplay(m_Device.GetDevice()->CreateTexture2D(&desc, nullptr, &m_SourceTexture), "source allocation");
            const auto viewFormat = m_Hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            D3D11_RENDER_TARGET_VIEW_DESC rtv{};
            rtv.Format = viewFormat;
            rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            CheckDisplay(m_Device.GetDevice()->CreateRenderTargetView(m_SourceTexture.Get(), &rtv, &m_SourceRtv), "source target");
            D3D11_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = viewFormat;
            view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipLevels = 1;
            CheckDisplay(m_Device.GetDevice()->CreateShaderResourceView(m_SourceTexture.Get(), &view, &m_SourceView), "source view");
            m_RenderWidth = rw;
            m_RenderHeight = rh;
        }
        ResizeDisplay(dw, dh);
    }

    void D3D11DisplayScaler::SetHdr(bool enabled, float paperScale)
    {
        if (!(paperScale > 0)) throw std::invalid_argument("HDR paper white scale must be positive.");
        m_PaperScale = paperScale;
        if (enabled == m_Hdr) return;
        m_Hdr = enabled;
        const UINT rw = m_RenderWidth, rh = m_RenderHeight, dw = m_DisplayWidth, dh = m_DisplayHeight;
        m_RenderWidth = m_RenderHeight = m_DisplayWidth = m_DisplayHeight = 0;
        if (rw && rh && dw && dh) Resize(rw, rh, dw, dh);
    }

    void D3D11DisplayScaler::ResizeDisplay(UINT width, UINT height)
    {
        if (width == m_DisplayWidth && height == m_DisplayHeight) return;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = m_Hdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
        m_ScaledUav.Reset();
        m_ScaledRtv.Reset();
        m_Scaled.Reset();
        CheckDisplay(m_Device.GetDevice()->CreateTexture2D(&desc, nullptr, &m_Scaled), "output allocation");
        CheckDisplay(m_Device.GetDevice()->CreateUnorderedAccessView(m_Scaled.Get(), nullptr, &m_ScaledUav), "output view");
        CheckDisplay(m_Device.GetDevice()->CreateRenderTargetView(m_Scaled.Get(), nullptr, &m_ScaledRtv), "output target");
        m_DisplayWidth = width;
        m_DisplayHeight = height;
    }

    void D3D11DisplayScaler::UploadOverlay()
    {
        if (!m_Overlay.width || !m_Overlay.height || m_Overlay.Pixels().empty()) return;
        if ((!m_Overlay.vertices && (m_Overlay.x + m_Overlay.width > m_DisplayWidth || m_Overlay.y + m_Overlay.height > m_DisplayHeight)) ||
            m_Overlay.Pixels().size() != size_t(m_Overlay.width) * m_Overlay.height * 4)
            throw std::runtime_error("Invalid editor overlay bounds/pixels.");
        if (m_OverlayView && m_Overlay.cachedPixels && m_OverlayPixels == m_Overlay.cachedPixels) return;
        if (!m_OverlayTexture || m_OverlayWidth < m_Overlay.width || m_OverlayHeight < m_Overlay.height)
        {
            m_OverlayWidth = std::max(m_OverlayWidth, (m_Overlay.width + 63) & ~63u);
            m_OverlayHeight = std::max(m_OverlayHeight, (m_Overlay.height + 63) & ~63u);
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = m_OverlayWidth;
            desc.Height = m_OverlayHeight;
            desc.MipLevels = desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            m_OverlayView.Reset();
            m_OverlayTexture.Reset();
            CheckDisplay(m_Device.GetDevice()->CreateTexture2D(&desc, nullptr, &m_OverlayTexture), "overlay allocation");
            CheckDisplay(m_Device.GetDevice()->CreateShaderResourceView(m_OverlayTexture.Get(), nullptr, &m_OverlayView), "overlay view");
        }
        const D3D11_BOX box{0, 0, 0, m_Overlay.width, m_Overlay.height, 1};
        m_Device.GetContext()->UpdateSubresource(m_OverlayTexture.Get(), 0, &box, m_Overlay.Pixels().data(), m_Overlay.width * 4, 0);
        m_OverlayPixels = m_Overlay.cachedPixels;
    }

    void D3D11DisplayScaler::Present(ID3D11Texture2D* back)
    {
        D3D11_TEXTURE2D_DESC backDesc{};
        back->GetDesc(&backDesc);
        if (backDesc.Width != m_DisplayWidth || backDesc.Height != m_DisplayHeight) throw std::runtime_error("Display size mismatch.");
        auto* context = m_Device.GetContext();
        const bool hasVertices = m_Overlay.vertices && !m_Overlay.vertices->empty();
        if (m_RenderWidth == m_DisplayWidth && m_RenderHeight == m_DisplayHeight && m_Overlay.Pixels().empty() && !hasVertices)
        {
            context->CopyResource(back, m_SourceTexture.Get());
            return;
        }
        float fitWidth = float(m_DisplayWidth), fitHeight = float(m_DisplayHeight);
        if (preserveAspect)
        {
            const float scale = std::min(fitWidth / m_RenderWidth, fitHeight / m_RenderHeight);
            fitWidth = m_RenderWidth * scale;
            fitHeight = m_RenderHeight * scale;
        }
        UploadOverlay();
        const bool atlas = m_Overlay.vertices != nullptr;
        float values[16] = {(m_DisplayWidth - fitWidth) * .5f, (m_DisplayHeight - fitHeight) * .5f, fitWidth, fitHeight,
            float(m_DisplayWidth), float(m_DisplayHeight), float(m_RenderWidth), float(m_RenderHeight),
            float(m_Overlay.x), float(m_Overlay.y), atlas ? 0.f : float(m_Overlay.width), atlas ? 0.f : float(m_Overlay.height),
            1, 1, m_Hdr ? 1.f : 0.f, m_PaperScale};
        if (atlas)
        {
            values[12] = m_OverlayWidth ? float(m_Overlay.width) / m_OverlayWidth : 1.f;
            values[13] = m_OverlayHeight ? float(m_Overlay.height) / m_OverlayHeight : 1.f;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        CheckDisplay(context->Map(m_Constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "constants map");
        std::memcpy(mapped.pData, values, sizeof(values));
        context->Unmap(m_Constants.Get(), 0);
        ID3D11Buffer* constants = m_Constants.Get();
        ID3D11SamplerState* sampler = m_Sampler.Get();
        // The overlay view is bound only while it holds this frame's pixels (an empty overlay reads zero).
        ID3D11ShaderResourceView* views[2] = {m_SourceView.Get(), m_Overlay.Pixels().empty() ? nullptr : m_OverlayView.Get()};
        ID3D11UnorderedAccessView* uav = m_ScaledUav.Get();
        ID3D11RenderTargetView* noTarget = nullptr;
        context->OMSetRenderTargets(1, &noTarget, nullptr);
        context->CSSetShader(m_Scale.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 2, views);
        context->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
        context->CSSetSamplers(0, 1, &sampler);
        context->CSSetConstantBuffers(0, 1, &constants);
        context->Dispatch((m_DisplayWidth + 7) / 8, (m_DisplayHeight + 7) / 8, 1);
        ID3D11ShaderResourceView* noViews[2] = {};
        ID3D11UnorderedAccessView* noUav = nullptr;
        context->CSSetShaderResources(0, 2, noViews);
        context->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
        context->CSSetShader(nullptr, nullptr, 0);
        if (hasVertices)
        {
            const size_t bytes = m_Overlay.vertices->size() * sizeof(ViewportOverlayVertex);
            if (bytes > UINT_MAX) throw std::runtime_error("Editor overlay vertex limit exceeded.");
            if (m_VertexCapacity < bytes)
            {
                const UINT capacity = UINT((bytes + 65535) & ~size_t(65535));
                D3D11_BUFFER_DESC desc{capacity, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
                m_OverlayVertices.Reset();
                CheckDisplay(m_Device.GetDevice()->CreateBuffer(&desc, nullptr, &m_OverlayVertices), "overlay vertices");
                m_VertexCapacity = capacity;
                m_OverlayVertexData.reset();
            }
            if (m_OverlayVertexData != m_Overlay.vertices)
            {
                CheckDisplay(context->Map(m_OverlayVertices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "overlay vertex map");
                std::memcpy(mapped.pData, m_Overlay.vertices->data(), bytes);
                context->Unmap(m_OverlayVertices.Get(), 0);
                m_OverlayVertexData = m_Overlay.vertices;
            }
            const float factor[4]{};
            const D3D11_VIEWPORT viewport{0, 0, float(m_DisplayWidth), float(m_DisplayHeight), 0, 1};
            ID3D11RenderTargetView* target = m_ScaledRtv.Get();
            ID3D11Buffer* vertices = m_OverlayVertices.Get();
            const UINT stride = sizeof(ViewportOverlayVertex), offset = 0;
            context->OMSetRenderTargets(1, &target, nullptr);
            context->OMSetBlendState(m_Blend.Get(), factor, 0xFFFFFFFF);
            context->OMSetDepthStencilState(m_Depth.Get(), 0);
            context->RSSetState(m_Raster.Get());
            context->RSSetViewports(1, &viewport);
            context->IASetInputLayout(m_OverlayLayout.Get());
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context->IASetVertexBuffers(0, 1, &vertices, &stride, &offset);
            context->VSSetShader(m_OverlayVs.Get(), nullptr, 0);
            context->VSSetConstantBuffers(0, 1, &constants);
            context->PSSetShader(m_OverlayPs.Get(), nullptr, 0);
            context->PSSetConstantBuffers(0, 1, &constants);
            context->PSSetShaderResources(1, 1, &views[1]);
            context->PSSetSamplers(0, 1, &sampler);
            context->Draw(UINT(m_Overlay.vertices->size()), 0);
            ID3D11ShaderResourceView* none = nullptr;
            context->PSSetShaderResources(1, 1, &none);
            context->OMSetRenderTargets(1, &noTarget, nullptr);
            context->OMSetBlendState(nullptr, factor, 0xFFFFFFFF);
        }
        context->CopyResource(back, m_Scaled.Get());
    }
}
