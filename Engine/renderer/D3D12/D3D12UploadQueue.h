#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <deque>
#include <vector>

namespace e999
{
    // Asynchronous uploads on a dedicated D3D12 copy queue (A-6). Copies are batched until
    // Submit; nothing waits on the graphics queue. Destinations must be created in COMMON:
    // copy-queue access decays them back to COMMON, and the graphics queue implicitly
    // promotes them to shader-read states, so no barriers are needed afterwards.
    // A texture may be bound only after Completed(fence) for its Submit returns true.
    class D3D12UploadQueue
    {
    public:
        explicit D3D12UploadQueue(ID3D12Device* device);
        ~D3D12UploadQueue();
        D3D12UploadQueue(const D3D12UploadQueue&) = delete;
        D3D12UploadQueue& operator=(const D3D12UploadQueue&) = delete;

        void CopyTexture(ID3D12Resource* destination, Microsoft::WRL::ComPtr<ID3D12Resource> upload,
            const std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& footprints);
        // Executes the recorded batch and returns its fence value (the last one if empty).
        UINT64 Submit();
        bool Completed(UINT64 fence) const;
        void WaitIdle();

    private:
        struct Batch { Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator; std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> uploads; UINT64 fence = 0; };
        void Begin();
        void Retire();
        Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_Queue;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_List;
        Microsoft::WRL::ComPtr<ID3D12Fence> m_Fence;
        HANDLE m_Event = nullptr;
        UINT64 m_FenceValue = 0;
        Batch m_Recording;
        bool m_Open = false;
        std::deque<Batch> m_InFlight;
        std::vector<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>> m_FreeAllocators;
    };
}
