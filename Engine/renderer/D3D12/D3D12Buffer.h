#pragma once

#include "D3D12Device.h"

namespace e999
{
    class D3D12CommandContext;

    class D3D12Buffer
    {
    public:
        D3D12Buffer(
            const D3D12Device& device,
            D3D12CommandContext& context,
            const void* data,
            UINT sizeInBytes,
            D3D12_RESOURCE_STATES finalState
        );

        D3D12Buffer(const D3D12Buffer&) = delete;
        D3D12Buffer& operator=(const D3D12Buffer&) = delete;

        D3D12_GPU_VIRTUAL_ADDRESS GetGpuAddress() const
        {
            return m_Resource->GetGPUVirtualAddress();
        }

        UINT GetSizeInBytes() const { return m_SizeInBytes; }
        ID3D12Resource* GetResource() const { return m_Resource.Get(); }

    private:
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Resource;
        UINT m_SizeInBytes = 0;
    };
}
