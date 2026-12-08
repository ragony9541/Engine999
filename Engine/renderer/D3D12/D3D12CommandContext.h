#pragma once

#include "D3D12Device.h"
#include "Engine/renderer/GraphicsContext.h"
#include <DirectXMath.h>
#include <vector>
#include <array>
#include <functional>
#include <stdexcept>

namespace e999
{
    class Scene;
    class D3D12Pipeline;
    class D3D12RtRenderer;
    class D3D12DisplayScaler;
    class D3D12FrameOverlay;

    class D3D12CommandContext : public GraphicsContext
    {
    public:
        explicit D3D12CommandContext(const D3D12Device& device);
        ~D3D12CommandContext() override;
        GraphicsBackend Backend() const override { return GraphicsBackend::D3D12; }
        // A resource's context, which must be this backend's.
        static D3D12CommandContext& From(GraphicsContext& context)
        {
            if (context.Backend() != GraphicsBackend::D3D12) throw std::invalid_argument("A D3D12 resource was given a context of another graphics API.");
            return static_cast<D3D12CommandContext&>(context);
        }

        D3D12CommandContext(const D3D12CommandContext&) = delete;

        D3D12CommandContext& operator=(
            const D3D12CommandContext&
            ) = delete;

        void WaitForGpu() override;
        ID3D12CommandQueue* Queue() const { return m_CommandQueue.Get(); }
        // Optional end-of-frame layer (game UI) composited onto the presented buffer.
        void SetFrameOverlay(D3D12FrameOverlay* overlay) { m_Overlay = overlay; }
        void ExecuteCompute(const std::function<void(ID3D12GraphicsCommandList*)>& record);
        void MakeComputeReadable(ID3D12Resource* texture);
        void RenderRt(ID3D12Resource* back,D3D12RtRenderer& renderer,const Scene& scene,
            const DirectX::XMFLOAT4X4& vp,const DirectX::XMFLOAT3& eye,bool asynchronous=true,D3D12DisplayScaler* display=nullptr,ID3D12Resource* displayBack=nullptr);
        // Records only the frame overlay (game UI layer) on a PRESENT-state back buffer, e.g. a
        // loading screen while renderer pipelines are created on another thread.
        void RenderOverlay(ID3D12Resource* back);
        double GetLastCpuRecordMilliseconds() const { return m_LastCpuRecordMilliseconds; }
        void BuildAccelerationStructures(const std::vector<D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC>& builds);

        void UploadTexture(ID3D12Resource* destination, ID3D12Resource* source,
            const std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& footprints);

        void UploadBuffer(
            ID3D12Resource* destination,
            ID3D12Resource* source,
            UINT64 sizeInBytes,
            D3D12_RESOURCE_STATES finalState
        );
        // Copies data into a new DEFAULT-heap buffer (destination, COPY_DEST state) and moves it to finalState.
        // Outside an upload batch this waits for the GPU; inside one it is recorded and submitted at the end.
        void UploadBufferData(ID3D12Resource* destination, const void* data, UINT64 sizeInBytes, D3D12_RESOURCE_STATES finalState);
        // Upload batch (model loading): buffer uploads share staging memory and one submission per
        // 256 MiB instead of a GPU round trip each (Zero Day: 27000 buffers). Nothing may use the
        // buffers on the GPU before EndUploadBatch, which submits and waits. Use UploadBatch (RAII).
        void BeginUploadBatch();
        void EndUploadBatch();
        struct UploadBatch { D3D12CommandContext& context; explicit UploadBatch(D3D12CommandContext& c) : context(c) { context.BeginUploadBatch(); } ~UploadBatch() noexcept(false) { context.EndUploadBatch(); } };

        // Asynchronous mode permits two frames in flight. Drain before destroying
        // the pipeline, resizing targets, or submitting it through another context.
        void RenderScene(
            ID3D12Resource* backBuffer,
            D3D12_CPU_DESCRIPTOR_HANDLE rtv,
            const float (&color)[4],
            D3D12Pipeline& pipeline,
            const Scene& scene, const DirectX::XMFLOAT4X4& viewProjection, const DirectX::XMFLOAT3& cameraPosition,
            bool asynchronous = false,D3D12DisplayScaler* display=nullptr,ID3D12Resource* displayBack=nullptr
        );

        // A frame drawn by another renderer (2D pipeline): waits for the frame slot, moves target (PRESENT state) to
        // RENDER_TARGET, calls record(list, slot) and finishes like RenderScene (display scaler, frame overlay, submit).
        void RenderCustom(ID3D12Resource* target, const std::function<void(ID3D12GraphicsCommandList*, unsigned)>& record,
            bool asynchronous = true, D3D12DisplayScaler* display = nullptr, ID3D12Resource* displayBack = nullptr);

    private:
        double m_LastCpuRecordMilliseconds = 0;
        D3D12FrameOverlay* m_Overlay = nullptr;
        void WaitForFence(UINT64 value);
        struct Frame
        {
            Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
            UINT64 fence = 0;
        };
        std::array<Frame, 2> m_Frames;
        UINT m_NextFrame = 0;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator>
            m_CommandAllocator;

        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>
            m_CommandList;

        Microsoft::WRL::ComPtr<ID3D12CommandQueue>
            m_CommandQueue;

        Microsoft::WRL::ComPtr<ID3D12Fence>
            m_Fence;

        UINT64 m_FenceValue = 0;
        HANDLE m_FenceEvent = nullptr;
        // Upload batch state (BeginUploadBatch): own list, staging chunks alive until the submission completes.
        void FlushUploadBatch();
        Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> m_BatchAllocator;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_BatchList;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_BatchStaging;
        // Copy targets stay alive until the batch runs (a mesh dropped mid-load would otherwise be freed first).
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_BatchTargets;
        unsigned char* m_BatchMapped = nullptr;
        UINT64 m_BatchChunkSize = 0, m_BatchChunkUsed = 0, m_BatchBytes = 0;
        unsigned m_BatchDepth = 0;
        bool m_BatchRecording = false;
    };
}


