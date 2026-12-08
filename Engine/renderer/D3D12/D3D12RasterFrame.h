#pragma once
// One raster frame of D3D12Pipeline::DrawScene: the state its passes share (internal to D3D12Pipeline.cpp and
// D3D12Raster*.cpp). The API-neutral half (RasterPlan) comes from RasterRenderer::PlanVisibility / PlanView;
// PrepareFrame adds the D3D12 half, then RecordShadows, RecordCameraPasses, RecordPost and FinishFrame read it.
#include "D3D12Pipeline.h"
#include "Engine/renderer/scene/Light.h"
#include "Engine/world/Scene.h"
#include <DirectXMath.h>
#include <atomic>
#include <stdexcept>
#include <vector>

namespace e999
{
    namespace
    {
        // Material SRVs per object: albedo, normal, roughness, metallic, emission, occlusion.
        constexpr UINT MaterialDescriptors = 12;
        inline void Check(HRESULT result, const char* message)
        {
            if (FAILED(result))
                throw std::runtime_error(message);
        }
    }

    // GPU occlusion cull of an indirect pass (D3D12OcclusionCull): CullOpaque tests against the finished depth prepass;
    // CullPrepass draws the prepass in two phases; CullShadow tests against the tiles of a shadow map slice.
    enum RasterCull : unsigned { CullNone, CullOpaque, CullPrepass, CullShadow };

    struct D3D12Pipeline::RasterFrame : RasterPlan
    {
        RasterFrame(ID3D12GraphicsCommandList* commandList, ID3D12Resource* target, D3D12_CPU_DESCRIPTOR_HANDLE targetView,
            const Scene& frameScene, const DirectX::XMFLOAT4X4& unjittered, const DirectX::XMFLOAT3& camera)
            : RasterPlan(frameScene, unjittered, camera), list(commandList), backBuffer(target), rtv(targetView) {}

        // Indirect draw command (the command signature's 96-byte stride).
        struct DrawCommand
        {
            D3D12_GPU_VIRTUAL_ADDRESS constants;
            D3D12_VERTEX_BUFFER_VIEW vertices[3];
            D3D12_INDEX_BUFFER_VIEW indices;
            D3D12_DRAW_INDEXED_ARGUMENTS draw;
            UINT padding;
        };

        ID3D12GraphicsCommandList* list;
        ID3D12Resource* backBuffer;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv;
        bool gpuTiming = false;
        D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv{};
        // Camera passes share visibility and object constants; unchanged bindings are skipped.
        bool cameraPass = false;
        std::vector<signed char> cameraVisible;
        std::vector<UINT64> cameraConstants;
        ID3D12PipelineState* boundState = nullptr;
        UINT64 boundMaterial = 0, boundReflection = 0, boundConstants = 0;
        const Mesh* boundMesh = nullptr;
        std::atomic<UINT64> constantCursor{0};           // object constants are appended from several threads
        D3D12_GPU_DESCRIPTOR_HANDLE materialMaps{};      // bindless material maps (object 0's slot)
        UINT64 commandCursor = 0, commandLimit = 0;     // indirect argument buffer
        D3D12_GPU_DESCRIPTOR_HANDLE localShadowHandle{}, aoHandle{};
        D3D12_VIEWPORT viewport{};
        D3D12_RECT scissor{};
        bool reuseDepth = false;                        // opaque / SSR / glass test against the prepass depth
        static_assert(sizeof(DrawCommand) == 96, "Matches the indirect command signature stride.");
    };
}
