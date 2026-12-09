#include "D3D12Renderer2D.h"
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
        template <class T> using ComPtr12 = Microsoft::WRL::ComPtr<T>;

        void Check2D(HRESULT result, const char* what)
        {
            if (FAILED(result)) throw std::runtime_error(std::string("D3D12 2D renderer: ") + what + " failed.");
        }

        ComPtr12<ID3D12Resource> UploadBuffer(ID3D12Device* device, std::size_t bytes, void** mapped, const char* what)
        {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = bytes;
            desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            ComPtr12<ID3D12Resource> buffer;
            Check2D(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer)), what);
            const D3D12_RANGE none{0, 0};
            Check2D(buffer->Map(0, &none, mapped), what);
            return buffer;
        }

        void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
        {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
            list->ResourceBarrier(1, &barrier);
        }
    }

    D3D12Renderer2D::D3D12Renderer2D(const D3D12Device& device, GraphicsContext& context) : m_Device(device.GetDevice())
    {
        D3D12_ROOT_PARAMETER parameters[4]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants = {0, 0, UINT(sizeof(Sprite2DFrame::Constants) / 4)};
        parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[1].Descriptor = {0, 0};
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 1, 0, 0}; // t1 image, t2 normal map, t3 occlusion
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[2].DescriptorTable = {1, &range};
        parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; // t4 lights
        parameters[3].Descriptor = {4, 0};
        parameters[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        for (UINT i = 0; i < 2; ++i)
        {
            samplers[i].Filter = i == 0 ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            samplers[i].AddressU = samplers[i].AddressV = samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[i].MaxAnisotropy = 1;
            samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
            samplers[i].MaxLOD = D3D12_FLOAT32_MAX;
            samplers[i].ShaderRegister = i;
            samplers[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC root{4, parameters, 2, samplers, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> blob, error;
        Check2D(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error), "root signature serialisation");
        Check2D(m_Device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_Root)), "root signature");

        wchar_t executable[32768]{};
        GetModuleFileNameW(nullptr, executable, 32768);
        const auto file = std::filesystem::path(executable).parent_path() / L"Shaders" / L"Sprite2D.hlsl";
        const auto vs = LoadRasterShader(file, "SpriteVS", "vs_5_1");
        const auto ps = LoadRasterShader(file, "SpritePS", "ps_5_1");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};
        state.pRootSignature = m_Root.Get();
        state.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        state.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        auto& blend = state.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.LogicOp = D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        state.SampleMask = UINT_MAX;
        state.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable = TRUE;
        state.DepthStencilState.DepthEnable = FALSE;
        state.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.NumRenderTargets = 1;
        state.SampleDesc.Count = 1;
        state.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        Check2D(m_Device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&m_Sdr)), "SDR pipeline");
        state.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        Check2D(m_Device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&m_Hdr)), "HDR pipeline");
        // Occlusion map: casters overlap with max blending (a soft edge never thins a solid one behind it).
        const auto occluder = LoadRasterShader(file, "OccluderPS", "ps_5_1");
        state.PS = {occluder->GetBufferPointer(), occluder->GetBufferSize()};
        blend.SrcBlend = blend.SrcBlendAlpha = blend.DestBlend = blend.DestBlendAlpha = D3D12_BLEND_ONE;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_MAX;
        state.RTVFormats[0] = DXGI_FORMAT_R8_UNORM;
        Check2D(m_Device->CreateGraphicsPipelineState(&state, IID_PPV_ARGS(&m_Occluder)), "occluder pipeline");
        m_DescriptorSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        m_White = std::make_shared<Texture>(device, context, 1, 1, std::vector<std::uint8_t>{255, 255, 255, 255});
    }

    D3D12Renderer2D::~D3D12Renderer2D()
    {
        for (auto& slot : m_Slots)
        {
            if (slot.instances && slot.mapped) slot.instances->Unmap(0, nullptr);
            if (slot.lights && slot.lightsMapped) slot.lights->Unmap(0, nullptr);
        }
    }

    void D3D12Renderer2D::PrepareOcclusion(Slot& slot, unsigned width, unsigned height)
    {
        if (slot.occlusion && slot.occlusionSize[0] == width && slot.occlusionSize[1] == height) return;
        slot.occlusion.Reset();
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_R8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{DXGI_FORMAT_R8_UNORM, {0, 0, 0, 0}};
        Check2D(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear, IID_PPV_ARGS(&slot.occlusion)), "occlusion map");
        if (!slot.occlusionRtv)
        {
            D3D12_DESCRIPTOR_HEAP_DESC rtv{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
            Check2D(m_Device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&slot.occlusionRtv)), "occlusion RTV heap");
        }
        m_Device->CreateRenderTargetView(slot.occlusion.Get(), nullptr, slot.occlusionRtv->GetCPUDescriptorHandleForHeapStart());
        slot.occlusionSize[0] = width;
        slot.occlusionSize[1] = height;
    }

    void D3D12Renderer2D::Record(ID3D12GraphicsCommandList* list, unsigned slotIndex, D3D12_CPU_DESCRIPTOR_HANDLE target, bool hdr,
        UINT width, UINT height, const Sprite2DFrame& frame)
    {
        if (!list || !width || !height || slotIndex >= FrameSlots) throw std::invalid_argument("2D renderer needs a command list, target and frame slot.");
        auto& slot = m_Slots[slotIndex];
        m_DrawCalls = 0;
        if (frame.instances.empty())
        {
            list->OMSetRenderTargets(1, &target, FALSE, nullptr);
            list->ClearRenderTargetView(target, frame.clear, 0, nullptr);
            return;
        }
        if (slot.capacity < frame.instances.size())
        {
            if (slot.instances && slot.mapped) slot.instances->Unmap(0, nullptr);
            slot.mapped = nullptr;
            slot.instances.Reset();
            const std::size_t capacity = std::max<std::size_t>(1024, std::min(2 * Sprite2DFrame::MaxSprites, frame.instances.size() * 3 / 2));
            slot.instances = UploadBuffer(m_Device.Get(), capacity * sizeof(SpriteInstance), &slot.mapped, "instance buffer");
            slot.capacity = capacity;
        }
        std::memcpy(slot.mapped, frame.instances.data(), frame.instances.size() * sizeof(SpriteInstance));
        if (!slot.lights) slot.lights = UploadBuffer(m_Device.Get(), Sprite2DFrame::MaxLights * sizeof(Light2D), &slot.lightsMapped, "light buffer");
        const std::size_t lightCount = std::min(frame.lights.size(), Sprite2DFrame::MaxLights);
        if (lightCount) std::memcpy(slot.lightsMapped, frame.lights.data(), lightCount * sizeof(Light2D));
        const bool shadows = frame.lit && frame.shadowSize[0] && frame.shadowSize[1] && !frame.occluderBatches.empty();
        if (shadows) PrepareOcclusion(slot, frame.shadowSize[0], frame.shadowSize[1]);
        const UINT needed = UINT(std::max<std::size_t>(frame.batches.size() + frame.occluderBatches.size(), 1) * 3);
        if (slot.descriptors < needed)
        {
            slot.heap.Reset();
            D3D12_DESCRIPTOR_HEAP_DESC heap{};
            heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            heap.NumDescriptors = std::max<UINT>(256, needed * 3 / 2);
            heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            Check2D(m_Device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&slot.heap)), "descriptor heap");
            slot.descriptors = heap.NumDescriptors;
        }
        ID3D12DescriptorHeap* heaps[] = {slot.heap.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootSignature(m_Root.Get());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->SetGraphicsRootShaderResourceView(1, slot.instances->GetGPUVirtualAddress());
        list->SetGraphicsRootShaderResourceView(3, slot.lights->GetGPUVirtualAddress());
        auto cpu = slot.heap->GetCPUDescriptorHandleForHeapStart();
        auto gpu = slot.heap->GetGPUDescriptorHandleForHeapStart();
        const auto image = [&](const Texture* texture, ID3D12Resource* raw = nullptr)
        {
            ID3D12Resource* resource = raw ? raw : texture->GetResource();
            if (!resource) throw std::runtime_error("2D renderer: a sprite texture has no D3D12 resource.");
            D3D12_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = raw ? DXGI_FORMAT_R8_UNORM : texture->GetViewFormat();
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.Texture2D.MipLevels = UINT(-1);
            m_Device->CreateShaderResourceView(resource, &view, cpu);
            cpu.ptr += m_DescriptorSize;
        };
        const auto draw = [&](const Sprite2DBatch& batch, bool occluder)
        {
            const auto table = gpu;
            image(batch.texture ? batch.texture : m_White.get());
            image(batch.normal ? batch.normal : m_White.get());
            if (shadows && !occluder) image(nullptr, slot.occlusion.Get());
            else image(m_White.get());
            gpu.ptr += 3 * m_DescriptorSize;
            const auto values = frame.BatchConstants(batch, occluder);
            list->SetGraphicsRoot32BitConstants(0, UINT(sizeof(values) / 4), &values, 0);
            list->SetGraphicsRootDescriptorTable(2, table);
            list->DrawInstanced(6, batch.count, 0, 0);
            ++m_DrawCalls;
        };
        if (shadows)
        {
            const auto rtv = slot.occlusionRtv->GetCPUDescriptorHandleForHeapStart();
            Transition(list, slot.occlusion.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            const float zero[4]{};
            list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            list->ClearRenderTargetView(rtv, zero, 0, nullptr);
            const D3D12_VIEWPORT viewport{0, 0, float(frame.shadowSize[0]), float(frame.shadowSize[1]), 0, 1};
            const D3D12_RECT scissor{0, 0, LONG(frame.shadowSize[0]), LONG(frame.shadowSize[1])};
            list->RSSetViewports(1, &viewport);
            list->RSSetScissorRects(1, &scissor);
            list->SetPipelineState(m_Occluder.Get());
            for (const auto& batch : frame.occluderBatches) draw(batch, true);
            Transition(list, slot.occlusion.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
        list->OMSetRenderTargets(1, &target, FALSE, nullptr);
        list->ClearRenderTargetView(target, frame.clear, 0, nullptr);
        const D3D12_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
        const D3D12_RECT scissor{0, 0, LONG(width), LONG(height)};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->SetPipelineState(hdr ? m_Hdr.Get() : m_Sdr.Get());
        for (const auto& batch : frame.batches) draw(batch, false);
    }
}
