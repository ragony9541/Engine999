#include "D3D12OcclusionCull.h"
#include "RasterShader.h"
#include <stdexcept>
#include <algorithm>

namespace e999
{
    namespace
    {
        void Check(HRESULT result, const char* message) { if (FAILED(result)) throw std::runtime_error(message); }
        Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(ID3D12Device* device, UINT64 bytes, D3D12_RESOURCE_STATES state)
        {
            D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width = bytes; desc.Height = 1;
            desc.DepthOrArraySize = desc.MipLevels = 1; desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            Microsoft::WRL::ComPtr<ID3D12Resource> buffer;
            Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(buffer.GetAddressOf())),
                "Occlusion buffer allocation failed.");
            return buffer;
        }
        void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
        {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = resource;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = before; barrier.Transition.StateAfter = after;
            list->ResourceBarrier(1, &barrier);
        }
        void UavBarrier(ID3D12GraphicsCommandList* list)
        {
            D3D12_RESOURCE_BARRIER barrier{}; barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            list->ResourceBarrier(1, &barrier);
        }
    }

    D3D12OcclusionCull::D3D12OcclusionCull(ID3D12Device* device, const std::filesystem::path& shaderDirectory) : m_Device(device)
    {
        D3D12_DESCRIPTOR_RANGE depthRange{};
        depthRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; depthRange.NumDescriptors = 1;
        D3D12_ROOT_PARAMETER parameters[7]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; parameters[0].Constants.Num32BitValues = 8;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable.NumDescriptorRanges = 1; parameters[1].DescriptorTable.pDescriptorRanges = &depthRange;
        for (UINT i = 0; i < 2; ++i) { parameters[2+i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; parameters[2+i].Descriptor.ShaderRegister = 1+i; }
        for (UINT i = 0; i < 3; ++i) { parameters[4+i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; parameters[4+i].Descriptor.ShaderRegister = i; }
        D3D12_ROOT_SIGNATURE_DESC root{}; root.NumParameters = 7; root.pParameters = parameters;
        Microsoft::WRL::ComPtr<ID3DBlob> serialized, errors;
        Check(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, serialized.GetAddressOf(), errors.GetAddressOf()),
            "Occlusion root signature serialization failed.");
        Check(device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS(m_Root.GetAddressOf())),
            "Occlusion root signature creation failed.");
        const auto shader = shaderDirectory / L"Occlusion.hlsl";
        const auto tiles = LoadRasterShader(shader, "HiZCS", "cs_5_1");
        const auto cull = LoadRasterShader(shader, "CullCS", "cs_5_1");
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{}; desc.pRootSignature = m_Root.Get();
        desc.CS = {tiles->GetBufferPointer(), tiles->GetBufferSize()};
        Check(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(m_Tiles.GetAddressOf())), "Occlusion tile pipeline failed.");
        desc.CS = {cull->GetBufferPointer(), cull->GetBufferSize()};
        Check(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(m_Cull.GetAddressOf())), "Occlusion cull pipeline failed.");
        m_Counts = Buffer(device, MaxBatches * 4, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    }

    void D3D12OcclusionCull::Reserve(unsigned long long commandCount)
    {
        commandCount = std::max<unsigned long long>(commandCount, 64);
        if (commandCount <= m_CommandCapacity) return;
        // Buffers still read by frames in flight stay alive until this many later reallocations.
        if (m_Commands) { m_Retired.push_back(m_Commands); if (m_Retired.size() > 4) m_Retired.erase(m_Retired.begin()); }
        m_CommandCapacity = commandCount + commandCount / 4;
        m_Commands = Buffer(m_Device.Get(), m_CommandCapacity * 96, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    }

    void D3D12OcclusionCull::Begin(ID3D12GraphicsCommandList* list)
    {
        if (m_Writing) return;
        Transition(list, m_Commands.Get(), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        Transition(list, m_Counts.Get(), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        m_Writing = true;
    }

    void D3D12OcclusionCull::BuildTiles(ID3D12GraphicsCommandList* list, D3D12_GPU_DESCRIPTOR_HANDLE sceneDepth, unsigned width, unsigned height)
    {
        if (!m_Commands) Reserve(64);
        m_Width = width; m_Height = height;
        m_TilesX = (width + TileSize - 1) / TileSize; m_TilesY = (height + TileSize - 1) / TileSize;
        const UINT64 tileBytes = UINT64(m_TilesX) * m_TilesY * 4;
        if (tileBytes > m_TileCapacity)
        {
            if (m_TileBuffer) { m_Retired.push_back(m_TileBuffer); if (m_Retired.size() > 4) m_Retired.erase(m_Retired.begin()); }
            m_TileBuffer = Buffer(m_Device.Get(), tileBytes, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            m_TileCapacity = tileBytes;
        }
        Begin(list);
        list->SetComputeRootSignature(m_Root.Get());
        list->SetPipelineState(m_Tiles.Get());
        const UINT constants[8] = {0, 0, 0, m_TilesX, m_TilesY, width, height, MaxBatches};
        list->SetComputeRoot32BitConstants(0, 8, constants, 0);
        list->SetComputeRootDescriptorTable(1, sceneDepth);
        list->SetComputeRootShaderResourceView(2, m_TileBuffer->GetGPUVirtualAddress()); // unused here
        list->SetComputeRootShaderResourceView(3, m_TileBuffer->GetGPUVirtualAddress());
        list->SetComputeRootUnorderedAccessView(4, m_TileBuffer->GetGPUVirtualAddress());
        list->SetComputeRootUnorderedAccessView(5, m_Commands->GetGPUVirtualAddress());
        list->SetComputeRootUnorderedAccessView(6, m_Counts->GetGPUVirtualAddress());
        list->Dispatch((m_TilesX + 7) / 8, (m_TilesY + 7) / 8, 1);
        UavBarrier(list);
    }

    void D3D12OcclusionCull::Cull(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS commands, D3D12_GPU_VIRTUAL_ADDRESS bounds,
        unsigned long long offset, unsigned count, unsigned batch)
    {
        if (batch >= MaxBatches || offset + count > m_CommandCapacity) throw std::logic_error("Occlusion cull batch out of range.");
        list->SetComputeRootSignature(m_Root.Get());
        list->SetPipelineState(m_Cull.Get());
        const UINT constants[8] = {UINT(offset), count, batch, m_TilesX, m_TilesY, m_Width, m_Height, MaxBatches};
        list->SetComputeRoot32BitConstants(0, 8, constants, 0);
        list->SetComputeRootShaderResourceView(2, commands);
        list->SetComputeRootShaderResourceView(3, bounds);
        list->SetComputeRootUnorderedAccessView(4, m_TileBuffer->GetGPUVirtualAddress());
        list->SetComputeRootUnorderedAccessView(5, m_Commands->GetGPUVirtualAddress());
        list->SetComputeRootUnorderedAccessView(6, m_Counts->GetGPUVirtualAddress());
        list->Dispatch((count + 63) / 64, 1, 1);
    }

    void D3D12OcclusionCull::Finish(ID3D12GraphicsCommandList* list)
    {
        if (!m_Writing) return;
        UavBarrier(list);
        Transition(list, m_Commands.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        Transition(list, m_Counts.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        m_Writing = false;
    }
}
