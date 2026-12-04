#include "D3D12Buffer.h"
#include "D3D12CommandContext.h"

#include <cstring>
#include <stdexcept>

namespace e999
{
    D3D12Buffer::D3D12Buffer(
        const D3D12Device& device,
        D3D12CommandContext& context,
        const void* data,
        UINT sizeInBytes,
        D3D12_RESOURCE_STATES finalState
    ) : m_SizeInBytes(sizeInBytes)
    {
        if (data == nullptr || sizeInBytes == 0)
        {
            throw std::invalid_argument("Buffer data must not be empty.");
        }

        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = 1;
        heap.VisibleNodeMask = 1;

        D3D12_RESOURCE_DESC description{};
        description.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        description.Width = sizeInBytes;
        description.Height = 1;
        description.DepthOrArraySize = 1;
        description.MipLevels = 1;
        description.SampleDesc.Count = 1;
        description.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        // The copy below overwrites every byte: skip the driver's zero fill.
        if (FAILED(device.GetDevice()->CreateCommittedResource(
            &heap, D3D12_HEAP_FLAG_CREATE_NOT_ZEROED, &description,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(m_Resource.GetAddressOf()))))
        {
            throw std::runtime_error("GPU buffer creation failed.");
        }

        // Inside an upload batch (model loading) this is recorded and submitted with the others.
        context.UploadBufferData(m_Resource.Get(), data, sizeInBytes, finalState);
    }
}
