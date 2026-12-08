#pragma once
// One raster frame of D3D12Pipeline::DrawScene: the state its passes share (internal to D3D12Pipeline.cpp and
// D3D12Raster*.cpp). PrepareFrame fills it; RecordShadows, RecordCameraPasses, RecordPost and FinishFrame read it.
#include "D3D12Pipeline.h"
#include "Engine/renderer/scene/Light.h"
#include "Engine/world/Scene.h"
#include <DirectXMath.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <utility>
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

    struct D3D12Pipeline::RasterFrame
    {
        RasterFrame(ID3D12GraphicsCommandList* commandList, ID3D12Resource* target, D3D12_CPU_DESCRIPTOR_HANDLE targetView,
            const Scene& frameScene, const DirectX::XMFLOAT4X4& unjittered, const DirectX::XMFLOAT3& camera)
            : list(commandList), backBuffer(target), rtv(targetView), scene(frameScene), unjitteredViewProjection(unjittered),
              cameraPosition(camera), frameObjects(frameScene.GetObjects()), viewProjection(unjittered) {}
        RasterFrame(const RasterFrame&) = delete;
        RasterFrame& operator=(const RasterFrame&) = delete;

        // Indirect draw command (the command signature's 96-byte stride).
        struct DrawCommand
        {
            D3D12_GPU_VIRTUAL_ADDRESS constants;
            D3D12_VERTEX_BUFFER_VIEW vertices[3];
            D3D12_INDEX_BUFFER_VIEW indices;
            D3D12_DRAW_INDEXED_ARGUMENTS draw;
            UINT padding;
        };
        // The light constant buffer (Cube.hlsl LightConstants).
        struct GpuLight { DirectX::XMFLOAT4 positionRange, colorIntensity, directionInner, outerType; };
        struct GpuDecal { DirectX::XMFLOAT4X4 worldToDecal; DirectX::XMFLOAT4 color,settings; };
        struct LightConstants { DirectX::XMFLOAT4 count; GpuLight lights[Scene::MaxRasterLights]; DirectX::XMFLOAT4X4 matrices[LocalShadowSlices]; DirectX::XMFLOAT4X4 cascades[4]; DirectX::XMFLOAT4 splits; DirectX::XMFLOAT4 options; DirectX::XMFLOAT4 fogColorDensity; DirectX::XMFLOAT4 fogHeight; DirectX::XMFLOAT4 fogDistance; DirectX::XMFLOAT4X4 frameViewProjection; DirectX::XMFLOAT4 probePosition, probeMinimum, probeMaximum; DirectX::XMFLOAT4 aoKernelOptions; DirectX::XMFLOAT4 aoKernel[64]; DirectX::XMFLOAT4 decalCount; GpuDecal decals[Scene::MaxDecals]; DirectX::XMFLOAT4 sunLight, sunTint, bakedMinimum, bakedMaximum, bakedCells; DirectX::XMFLOAT4X4 rainMatrix; DirectX::XMFLOAT4 weatherOptions, weatherFall, weatherLight; DirectX::XMFLOAT4 waterOptions, waterArea, waterRipples[16], stainOptions, stains[64], stainColors[64], weatherLightning; } lightConstants{};
        // A selected LOD replaces the object's mesh for this frame only, in place (copying the objects cost
        // ~13 ms per frame for 9000 parts); the originals come back when the frame ends, also on an exception.
        struct LodSwap
        {
            std::vector<std::pair<SceneObject*, std::shared_ptr<const Mesh>>> originals;
            ~LodSwap() { for (auto& [object, mesh] : originals) object->mesh = std::move(mesh); }
        };

        ID3D12GraphicsCommandList* list;
        ID3D12Resource* backBuffer;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv;
        const Scene& scene;
        DirectX::XMFLOAT4X4 unjitteredViewProjection;
        DirectX::XMFLOAT3 cameraPosition;
        const std::vector<SceneObject>& frameObjects;
        LodSwap lodSwap;
        std::chrono::steady_clock::time_point cpuLast = std::chrono::steady_clock::now();
        std::vector<bool> hidden;                       // CPU occlusion (box occluders) and hidden objects
        DirectX::XMFLOAT4X4 viewProjection;             // jittered with TAA
        DirectX::XMFLOAT2 jitterUv{};
        bool gpuTiming = false;
        D3D12_CPU_DESCRIPTOR_HANDLE hdrRtv{};
        std::vector<const Light*> rasterLights;
        DirectX::XMFLOAT4X4 cascades[4]{};
        DirectX::XMFLOAT4X4 lightViewProjection{};      // cascade 0 (object constants' shadow transform)
        std::vector<DirectX::XMFLOAT4X4> frameWorlds, frameNormals;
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
        UINT nextShadowSlice = 0;
        D3D12_GPU_DESCRIPTOR_HANDLE localShadowHandle{}, aoHandle{};
        D3D12_VIEWPORT viewport{};
        D3D12_RECT scissor{};
        bool reuseDepth = false;                        // opaque / SSR / glass test against the prepass depth
        static_assert(sizeof(DrawCommand) == 96, "Matches the indirect command signature stride.");
        static_assert(sizeof(LightConstants) == 9200); // the light buffer holds 9216 bytes
    };
}
