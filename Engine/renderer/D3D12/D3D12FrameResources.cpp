#include "D3D12Pipeline.h"
#include <stdexcept>
#include <utility>

namespace e999
{
    void D3D12Pipeline::SwapFrameResources(FrameResources& frame)
    {
        using std::swap;
        swap(m_ObjectConstants, frame.objects);
        swap(m_ObjectConstantData, frame.objectData);
        swap(m_ObjectConstantCapacity, frame.objectCapacity);
        swap(m_DrawCommands, frame.commands);
        swap(m_DrawCommandData, frame.commandData);
        swap(m_DrawCommandCapacity, frame.commandCapacity);
        swap(m_LightConstants, frame.lights);
        swap(m_MeterReadback, frame.meter);
        swap(m_TimestampReadback, frame.timestamps);
        swap(m_ShadowSrvHeap, frame.textures);
        swap(m_CachedTextures, frame.cachedTextures);
        swap(m_TextureDescriptorsReady, frame.descriptorsReady);
        swap(m_CachedHdri, frame.hdri);
        swap(m_MeterPending, frame.meterPending);
        swap(m_ProfilePending, frame.profilePending);
        swap(m_MeterDeltaTime, frame.exposureDeltaTime);
    }

    void D3D12Pipeline::BeginFrame(UINT slot)
    {
        if (slot >= FrameCount) throw std::invalid_argument("Invalid frame slot.");
        if (slot != m_ActiveFrame)
        {
            SwapFrameResources(m_Frames[m_ActiveFrame]);
            SwapFrameResources(m_Frames[slot]);
            m_ActiveFrame = slot;
        }
        // This slot's fence has completed. Read its results before reusing it.
        CompleteExposure();
        CompleteGpuProfile();
        const auto buffer = [&](Microsoft::WRL::ComPtr<ID3D12Resource>& resource,
            UINT64 bytes, D3D12_HEAP_TYPE type)
        {
            if (resource) return;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = type;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = bytes;
            desc.Height = 1;
            desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            const auto state = type == D3D12_HEAP_TYPE_UPLOAD ?
                D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST;
            if (FAILED(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                &desc, state, nullptr, IID_PPV_ARGS(resource.GetAddressOf()))))
                throw std::runtime_error("Frame buffer allocation failed.");
        };
        buffer(m_LightConstants, RasterLightBufferBytes, D3D12_HEAP_TYPE_UPLOAD);
        buffer(m_MeterReadback, m_MeterBytes, D3D12_HEAP_TYPE_READBACK);
        if (m_TimestampHeap) buffer(m_TimestampReadback, 13 * sizeof(UINT64), D3D12_HEAP_TYPE_READBACK);
        if (!m_ShadowSrvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC desc{};
            desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            desc.NumDescriptors = 4;
            if (FAILED(m_Device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(m_ShadowSrvHeap.GetAddressOf()))))
                throw std::runtime_error("Frame descriptor heap allocation failed.");
        }
    }

    void D3D12Pipeline::Resize(UINT width, UINT height)
    {
        if (!width || !height) throw std::invalid_argument("Invalid pipeline dimensions.");
        if (width == m_Width && height == m_Height) return;
        const auto check = [](HRESULT result)
        {
            if (FAILED(result)) throw std::runtime_error("Render target resize failed.");
        };
        const auto resize = [&](Microsoft::WRL::ComPtr<ID3D12Resource>& target,
            UINT targetWidth, UINT targetHeight, const D3D12_CLEAR_VALUE* clear = nullptr)
        {
            auto desc = target->GetDesc();
            desc.Width = targetWidth;
            desc.Height = targetHeight;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            const auto state = target.Get() == m_Depth.Get() ?
                D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            Microsoft::WRL::ComPtr<ID3D12Resource> replacement;
            check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE,
                &desc, state, clear, IID_PPV_ARGS(replacement.GetAddressOf())));
            target = std::move(replacement);
        };
        D3D12_CLEAR_VALUE depthClear{};
        depthClear.Format = DXGI_FORMAT_D32_FLOAT;
        depthClear.DepthStencil.Depth = 1;
        resize(m_Depth, width, height, &depthClear);
        resize(m_HdrColor, width, height);
        resize(m_SceneColor, width, height);
        resize(m_SceneDepth, width, height);
        m_OitAccumulation.Reset(); m_OitRevealage.Reset(); m_OitRtv.Reset(); m_OitSrv.Reset();
        resize(m_AoGeometry, width, height);
        for (auto& target : m_Reflection) target.Reset(); // recreated at the new size by the next SSR frame
        resize(m_Motion, width, height);
        for (auto& target : m_TaaHistory) resize(target, width, height);
        for (auto& target : m_Ao) resize(target, (width+1)/2, (height+1)/2);
        m_BloomWidth = (width + 1) / 2;
        m_BloomHeight = (height + 1) / 2;
        for (auto& target : m_Bloom) resize(target, m_BloomWidth, m_BloomHeight);
        resize(m_HalfFogTexture, m_BloomWidth, m_BloomHeight);
        m_Device->CreateDepthStencilView(m_Depth.Get(), nullptr, m_DsvHeap->GetCPUDescriptorHandleForHeapStart());
        m_Device->CreateRenderTargetView(m_HdrColor.Get(), nullptr, m_HdrRtvHeap->GetCPUDescriptorHandleForHeapStart());
        m_Device->CreateRenderTargetView(m_HalfFogTexture.Get(), nullptr, m_HalfFogRtv->GetCPUDescriptorHandleForHeapStart());
        const UINT stride = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        auto ao = m_AoRtv->GetCPUDescriptorHandleForHeapStart();
        ID3D12Resource* aoTargets[] = {m_AoGeometry.Get(), m_Ao[0].Get(), m_Ao[1].Get()};
        for (auto* target : aoTargets)
        {
            m_Device->CreateRenderTargetView(target, nullptr, ao);
            ao.ptr += stride;
        }
        auto bloom = m_BloomRtvHeap->GetCPUDescriptorHandleForHeapStart();
        for (const auto& target : m_Bloom)
        {
            m_Device->CreateRenderTargetView(target.Get(), nullptr, bloom);
            bloom.ptr += stride;
        }
        auto taa = m_TaaRtvHeap->GetCPUDescriptorHandleForHeapStart();
        ID3D12Resource* taaTargets[] = {m_Motion.Get(), m_TaaHistory[0].Get(), m_TaaHistory[1].Get()};
        for (auto* target : taaTargets)
        {
            m_Device->CreateRenderTargetView(target, nullptr, taa);
            taa.ptr += stride;
        }
        auto post = m_PostSrvHeap->GetCPUDescriptorHandleForHeapStart();
        ID3D12Resource* postTargets[] = {m_HdrColor.Get(), m_Bloom[0].Get(), m_Bloom[1].Get(),
            m_Motion.Get(), m_TaaHistory[0].Get(), m_TaaHistory[1].Get()};
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels = 1;
        for (auto* target : postTargets)
        {
            m_Device->CreateShaderResourceView(target, &view, post);
            post.ptr += m_SrvDescriptorSize;
        }
        m_Width = width;
        m_Height = height;
        m_TextureDescriptorsReady = false;
        for (auto& frame : m_Frames) frame.descriptorsReady = false;
        m_TaaWrite = 0;
        ResetTaaHistory();
    }
}
