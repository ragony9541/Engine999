#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <filesystem>
#include <vector>

namespace e999
{
    // Occlusion culling of the raster camera passes on the GPU (Shaders/raster/Occlusion.hlsl): a tile max-depth
    // buffer from depth, then a compute pass that copies the indirect commands to draw to an argument buffer with
    // a count per batch. The depth prepass runs in two phases (objects the opaque pass saw last frame, then the
    // rest tested against that depth); the opaque pass is tested against the finished prepass depth.
    // Works on the D3D12 FL 12_0 raster path; graphics state is left alone (compute root signature and pipeline
    // only), the caller's descriptor heap stays bound.
    class D3D12OcclusionCull
    {
    public:
        static constexpr unsigned TileSize = 8, MaxBatches = 64;
        enum class Mode : unsigned { Test = 0, Previous = 1, Rest = 2, Shadow = 3 };
        D3D12OcclusionCull(ID3D12Device* device, const std::filesystem::path& shaderDirectory);
        // Grows the argument buffer to commandCount commands and the visibility record to objectCount objects.
        // Call before recording.
        void Reserve(unsigned long long commandCount, unsigned long long objectCount);
        // Starts a frame's culling: new frame number, counts cleared (before the prepass's phase 1).
        void BeginFrame(ID3D12GraphicsCommandList* list);
        // Builds the tile buffer from sceneDepth (SRV table in the bound heap, PIXEL|NON_PIXEL readable) and clears
        // the counts (the previous phase's draws must be recorded already). slice >= 0: sceneDepth is a Texture2DArray
        // (shadow maps) and the tiles come from that slice; cull those commands with Mode::Shadow (no visibility record).
        void BuildTiles(ID3D12GraphicsCommandList* list, D3D12_GPU_DESCRIPTOR_HANDLE sceneDepth, unsigned width, unsigned height, int slice = -1);
        // Culls commands [offset, offset + count) of the upload argument buffer into the same range of the
        // output buffer and counts them in slot `batch`. commands / bounds: GPU addresses of the upload data.
        void Cull(ID3D12GraphicsCommandList* list, D3D12_GPU_VIRTUAL_ADDRESS commands, D3D12_GPU_VIRTUAL_ADDRESS bounds,
            unsigned long long offset, unsigned count, unsigned batch, Mode mode);
        // Moves the outputs to INDIRECT_ARGUMENT for ExecuteIndirect (after the last Cull of the frame).
        void Finish(ID3D12GraphicsCommandList* list);
        ID3D12Resource* Commands() const { return m_Commands.Get(); }
        ID3D12Resource* Counts() const { return m_Counts.Get(); }
    private:
        void Begin(ID3D12GraphicsCommandList* list);
        Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_Root;
        void Retire(Microsoft::WRL::ComPtr<ID3D12Resource>& buffer);
        void Bind(ID3D12GraphicsCommandList* list, const unsigned (&constants)[10]);
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_Clear, m_Tiles, m_TilesArray, m_Cull;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_TileBuffer, m_Commands, m_Counts, m_ObjectFrames;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> m_Retired; // replaced buffers frames in flight may still read
        unsigned long long m_TileCapacity = 0, m_CommandCapacity = 0, m_ObjectCapacity = 0;
        unsigned m_TilesX = 0, m_TilesY = 0, m_Width = 0, m_Height = 0;
        unsigned m_Frame = 2; // objects start at frame 0: never "visible last frame"
        bool m_Writing = false;
    };
}
