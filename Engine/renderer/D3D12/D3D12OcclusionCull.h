#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <filesystem>
#include <vector>

namespace e999
{
    // Opaque-pass occlusion culling on the GPU (Shaders/raster/Occlusion.hlsl): a tile max-depth buffer from the
    // depth prepass, then a compute pass that copies the indirect commands whose screen box is not behind it to
    // an argument buffer with a count per batch. Works on the D3D12 FL 12_0 raster path; graphics state is left
    // alone (compute root signature and pipeline only), the caller's descriptor heap stays bound.
    class D3D12OcclusionCull
    {
    public:
        static constexpr unsigned TileSize = 8, MaxBatches = 64;
        D3D12OcclusionCull(ID3D12Device* device, const std::filesystem::path& shaderDirectory);
        // Grows the argument buffer to hold commandCount commands. Call before recording.
        void Reserve(unsigned long long commandCount);
        // Builds the tile buffer from sceneDepth (SRV table in the bound heap, PIXEL|NON_PIXEL readable).
        void BuildTiles(ID3D12GraphicsCommandList* list, D3D12_GPU_DESCRIPTOR_HANDLE sceneDepth, unsigned width, unsigned height);
        // Culls commands [offset, offset + count) of the upload argument buffer into the same range of the
        // output buffer and counts them in slot `batch`. commands / bounds: GPU addresses of the upload data.
        void Cull(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS commands, D3D12_GPU_VIRTUAL_ADDRESS bounds,
            unsigned long long offset, unsigned count, unsigned batch);
        // Moves the outputs to INDIRECT_ARGUMENT for ExecuteIndirect (after the last Cull of the frame).
        void Finish(ID3D12GraphicsCommandList* list);
        ID3D12Resource* Commands() const { return m_Commands.Get(); }
        ID3D12Resource* Counts() const { return m_Counts.Get(); }
    private:
        void Begin(ID3D12GraphicsCommandList* list);
        Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_Root;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_Tiles, m_Cull;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_TileBuffer, m_Commands, m_Counts;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_Retired; // replaced buffers frames in flight may still read
        unsigned long long m_TileCapacity = 0, m_CommandCapacity = 0;
        unsigned m_TilesX = 0, m_TilesY = 0, m_Width = 0, m_Height = 0;
        bool m_Writing = false;
    };
}
