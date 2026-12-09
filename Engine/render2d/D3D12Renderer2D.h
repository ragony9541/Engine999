#pragma once
// 2D pipeline on D3D12 (V4): records a Sprite2DFrame into a command list. Each of the context's frame slots has its
// own instance upload buffer and shader-visible descriptor heap, reused once that slot's fence has passed
// (D3D12CommandContext::RenderCustom waits for it before recording).
#include "Sprite2D.h"
#include "Engine/renderer/D3D12/D3D12Device.h"
#include <array>
#include <memory>

namespace e999
{
    class GraphicsContext;

    class D3D12Renderer2D
    {
    public:
        static constexpr unsigned FrameSlots = 2;
        D3D12Renderer2D(const D3D12Device& device, GraphicsContext& context);
        ~D3D12Renderer2D();
        // target is in RENDER_TARGET state; hdr picks the FP16 pipeline (else an sRGB view of RGBA8).
        void Record(ID3D12GraphicsCommandList* list, unsigned slot, D3D12_CPU_DESCRIPTOR_HANDLE target, bool hdr,
            UINT width, UINT height, const Sprite2DFrame& frame);
        unsigned LastDrawCalls() const { return m_DrawCalls; }

    private:
        template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
        struct Slot
        {
            ComPtr<ID3D12Resource> instances;
            void* mapped = nullptr;
            std::size_t capacity = 0;
            ComPtr<ID3D12DescriptorHeap> heap;
            UINT descriptors = 0;
            ComPtr<ID3D12Resource> lights;   // MaxLights Light2D, upload heap, persistently mapped
            void* lightsMapped = nullptr;
            ComPtr<ID3D12Resource> occlusion; // R8 occlusion map (PIXEL_SHADER_RESOURCE between frames)
            ComPtr<ID3D12DescriptorHeap> occlusionRtv;
            unsigned occlusionSize[2]{};
        };
        void PrepareOcclusion(Slot& slot, unsigned width, unsigned height);
        ComPtr<ID3D12Device> m_Device;
        ComPtr<ID3D12RootSignature> m_Root;
        ComPtr<ID3D12PipelineState> m_Sdr, m_Hdr, m_Occluder;
        std::shared_ptr<Texture> m_White;
        std::array<Slot, FrameSlots> m_Slots;
        UINT m_DescriptorSize = 0;
        unsigned m_DrawCalls = 0;
    };
}
