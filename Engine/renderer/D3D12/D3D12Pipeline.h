#pragma once

#include "D3D12Device.h"
#include "D3D12OcclusionCull.h"
#include "Engine/assets/E999File.h"
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include <array>
#include <memory>
#include <chrono>
#include <functional>
#include "Engine/renderer/resources/EnvironmentMap.h"
#include "Engine/renderer/FluidPass.h"
#include "Engine/renderer/scene/BakedLighting.h"
#include "Engine/renderer/scene/Weather.h"
#include "Engine/renderer/raster/RasterRenderer.h"

namespace e999
{
    class Scene;
    class D3D12RaytracingScene;
    class D3D12CommandContext;
    class Texture;
    class Mesh;
    struct SceneObject;
    class D3D12Pipeline final : public RasterRenderer
    {
    public:
        static constexpr UINT FrameCount = 2;
        // Caller must wait for this slot's fence before selecting it.
        void BeginFrame(UINT slot);
        // hybrid: build the camera / post pipeline states from the DXIL E999_HYBRID shaders (HybridSupported devices only).
        // probeGridCapture: a reflection probe grid capture renderer (small shadow maps, objects hidden from probes skipped).
        D3D12Pipeline(const D3D12Device& device, UINT width, UINT height, const EnvironmentMap* sharedEnvironment = nullptr, bool hybrid = false, bool probeGridCapture = false);
        // Hybrid tier: DXR 1.1 on a GPU with ray tracing hardware (not GeForce GTX, whose DXR runs in shader cores), not
        // E999_HYBRID=0 and not a forced low / integrated / legacy hardware tier.
        static bool HybridSupported(const D3D12Device& device);
        ~D3D12Pipeline() override;
        bool HybridShaders() const { return m_Hybrid; }
        // Builds the hybrid acceleration structure for scene when its objects or meshes changed (waits for the GPU then);
        // moved, skinned, cloth and wind objects are refit by DrawScene. false (logged once): no rays this frame.
        bool PrepareHybrid(const D3D12Device& device, D3D12CommandContext& context, const Scene& scene);
        void ReleaseHybrid();
        bool HybridActive() const override { return m_HybridFrame; }
        bool GiActive() const override { return m_GiFrame; }
        bool ScreenGiActive() const override { return m_GiFrame && m_GiScreen; }
        UINT HybridInstances() const;
        GraphicsBackend Backend() const override { return GraphicsBackend::D3D12; }
        // Caller must drain the GPU before replacing size-dependent targets.
        void Resize(UINT width, UINT height) override;
        void CaptureReflectionProbe(const GraphicsDevice& device, const Scene& scene, const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum, const DirectX::XMFLOAT3& maximum, int probeIndex = -1) override;
        void SetLocalReflectionEnabled(bool enabled) override { m_Environment.SetLocalEnabled(enabled); InvalidateTextureDescriptors(); ResetTaaHistory(); }
        bool IsLocalReflectionEnabled() const override { return m_Environment.IsLocalEnabled(); }
        // Called once per frame (when set) to composite volumetric fluids into the HDR scene (D3D12 only: NVIDIA Flow).
        void SetFluidPass(FluidPass pass) { m_FluidPass = std::move(pass); }
        void ConfigureDynamicProbe(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum,
            const DirectX::XMFLOAT3& maximum, int probeIndex = -1) override;
        // Same graphics queue as rendering. Async skips busy capture resources.
        void UpdateDynamicProbe(const GraphicsDevice& device, const Scene& scene, bool asynchronous = false) override;
        void CompleteGpuProfile() override;
        bool IsHdriEnabled() const override { return m_Environment.IsHdriEnabled(); }
        void SetHdriEnabled(bool enabled) override { m_Environment.SetHdriEnabled(enabled); ResetTaaHistory(); }
        // Sky panorama for IBL and background (nullptr = built-in); call with the GPU idle.
        void SetEnvironmentImage(const GraphicsDevice& device, const HdrImage* image) override { m_Environment.SetImage(D3D12Device::From(device), image); m_TextureDescriptorsReady = false; ResetTaaHistory(); }
        // Baked diffuse lighting (high preset) replaces the environment irradiance inside its
        // probe grid; nullptr disables it. Call with the GPU idle.
        void SetBakedLighting(const GraphicsDevice& device, const BakedLighting* lighting) override;
        void CompleteExposure() override;
        ID3D12PipelineState* GetState() const { return m_State.Get(); }
        void DrawScene(
            ID3D12GraphicsCommandList* list, ID3D12Resource* backBuffer,
            D3D12_CPU_DESCRIPTOR_HANDLE rtv,
            const Scene& scene, const DirectX::XMFLOAT4X4& viewProjection, const DirectX::XMFLOAT3& cameraPosition,
            const float (&clearColor)[4]
        );

    private:
        // DrawScene by pass (D3D12RasterFrame.h; D3D12RasterPrepare / Shadows / Camera / Post / Draw.cpp).
        struct RasterFrame;
        void PrepareFrame(RasterFrame& f);
        void RecordShadows(RasterFrame& f);
        void RecordCameraPasses(RasterFrame& f);
        bool RecordPost(RasterFrame& f); // false: a reflection probe capture ended the frame
        void FinishFrame(RasterFrame& f);
        void Mark(RasterFrame& f, UINT index);
        static void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
        void ResetBindings(RasterFrame& f);
        bool Visible(RasterFrame& f, const SceneObject& object, size_t objectIndex, DirectX::CXMMATRIX objectToClip);
        bool ObjectProbeOf(const SceneObject& object) const;
        D3D12_GPU_DESCRIPTOR_HANDLE ReflectionTable(RasterFrame& f, const SceneObject& object);
        UINT64 WriteConstants(RasterFrame& f, const SceneObject& object, size_t objectIndex, const DirectX::XMMATRIX& objectWorld,
            const DirectX::XMMATRIX& objectToClip);
        UINT64 ObjectConstants(RasterFrame& f, const SceneObject& object, size_t objectIndex, const DirectX::XMMATRIX& objectWorld,
            const DirectX::XMMATRIX& objectToClip);
        void DrawObject(RasterFrame& f, const SceneObject& object, DirectX::CXMMATRIX cameraViewProjection,
            ID3D12PipelineState* state = nullptr, D3D12_GPU_DESCRIPTOR_HANDLE materialTable = {});
        void ScreenBox(const DirectX::XMFLOAT3& low, const DirectX::XMFLOAT3& high, DirectX::CXMMATRIX toClip, bool keep,
            UINT width, UINT height, DirectX::XMFLOAT4* out) const;
        bool DrawIndirect(RasterFrame& f, DirectX::CXMMATRIX cameraViewProjection,
            const std::function<ID3D12PipelineState*(size_t)>& stateFor, unsigned cull = 0,
            const std::function<void()>& betweenPhases = {}, const std::vector<const Mesh*>* meshes = nullptr);
        void CopySceneDepth(RasterFrame& f);
        struct DynamicProbe;
        std::shared_ptr<DynamicProbe> m_DynamicProbe;
        // Reflection probe grid (RasterRenderer::UpdateProbeGrid, D3D12ReflectionProbe.cpp): capture renderer, staging cube,
        // the R11G11B10 cube array the shaders read (t45, root parameter 20, descriptor m_ProbeGridDescriptor) and its filter.
        struct ProbeGrid;
        std::shared_ptr<ProbeGrid> m_ProbeGrid;
        UINT m_ProbeGridDescriptor = 0;
        void CaptureProbeGridFace(const GraphicsDevice& device, const Scene& scene, unsigned face, const DirectX::XMFLOAT3& position) override;
        void FilterProbeGrid(unsigned slot) override;
        void BindProbeGrid(ID3D12GraphicsCommandList* list) const;
        ID3D12Resource* ProbeGridCubes() const;
        // Hybrid tier: DXIL shaders, the scene acceleration structure (refit each frame before LOD swaps) and whether
        // this frame binds it (root parameter 14, t40).
        bool m_Hybrid = false, m_HybridFrame = false, m_HybridFailed = false;
        std::unique_ptr<D3D12RaytracingScene> m_RayScene;
        const Scene* m_RaySource = nullptr; // the scene DrawScene may refit (nullptr: no rays this frame)
        const Scene* m_RayBuiltFor = nullptr; std::chrono::steady_clock::time_point m_RayBuildTime{}; // rebuilds at most once a second
        void BindHybrid(ID3D12GraphicsCommandList* list) const;
        // Hit shading (reflection / GI rays): mesh vertex (space3) and index (space4) tables in the scene heap at
        // m_HybridDescriptor (written with the texture descriptors for the scene m_HybridDescriptorsFor), and per-object
        // hit materials (t41, one upload buffer per frame). Root parameters 15..17; BindHybridGeometry sets them.
        std::unique_ptr<D3D12RaytracingScene> m_RetiredRayScene; // kept one rebuild longer: frames in flight still read it
        UINT m_HybridDescriptor = 0, m_HybridMeshes = 0; const D3D12RaytracingScene* m_HybridDescriptorsFor = nullptr;
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, FrameCount> m_HybridObjects; std::array<UINT64, FrameCount> m_HybridObjectBytes{};
        bool m_HybridGeometry = false; // this frame's hit tables are valid
        void WriteHybridObjects(const Scene& scene, bool objects);
        void BindHybridGeometry(ID3D12GraphicsCommandList* list) const;
        // GI (ray traced in the hybrid tier, screen-space otherwise): half-resolution RGBA16F history pair (ping-pong) and
        // the filtered result ([2]); descriptors m_GiDescriptor.. = 4 tables of {gi p, filtered, TAA output t} (table
        // 2p + t) so one 3-wide table (t42..t44) serves every pass. The hit material buffer starts with a 256-byte
        // HybridFrame constant block (b4, root parameter 18), written every GI frame.
        static constexpr UINT GiDescriptors = 12; bool m_GiScreen = false;
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 3> m_HybridGiTargets; Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_HybridGiRtv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_HybridGiState, m_HybridGiBlurState;
        UINT m_GiDescriptor = 0, m_GiCurrent = 0; bool m_GiFrame = false, m_GiHistoryValid = false; DirectX::XMFLOAT4X4 m_GiPreviousViewProjection{};
        bool EnsureHybridGi();
        void RecordHybridGi(ID3D12GraphicsCommandList* list);
        void BindHybridGi(ID3D12GraphicsCommandList* list) const;
        unsigned m_PostFrame=0;DirectX::XMFLOAT4X4 m_RainRendered{};bool m_RainCacheValid=false;std::uint64_t m_RainSignature=0;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_PrecipitationState;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_OitAccumulation, m_OitRevealage;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_OitRtv, m_OitSrv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_OitState, m_OitDoubleSidedState, m_OitComposeState;
        void EnsureOitTargets();
        void InvalidateTextureDescriptors()
        {
            m_TextureDescriptorsReady = false;
            for (auto& frame : m_Frames) frame.descriptorsReady = false;
        }
        std::array<std::vector<std::shared_ptr<const Mesh>>, FrameCount> m_FrameMeshes;
        std::array<std::vector<EnvironmentMap>, FrameCount> m_FrameEnvironments;
        struct FrameResources
        {
            Microsoft::WRL::ComPtr<ID3D12Resource> objects, lights, meter, timestamps, commands;
            Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> textures;
            std::vector<std::shared_ptr<const Texture>> cachedTextures;
            unsigned char* objectData = nullptr, *commandData = nullptr;
            UINT64 objectCapacity = 0, commandCapacity = 0;
            bool descriptorsReady = false, hdri = false, meterPending = false, profilePending = false;
            float exposureDeltaTime = 0;
        };
        std::array<FrameResources, FrameCount> m_Frames;
        UINT m_ActiveFrame = 0;
        // GPU-driven camera passes (2026-12-05): per-draw constants / vertex / index views and draw
        // arguments go to an upload buffer that ExecuteIndirect reads, one call per pipeline state
        // (E999_RASTER_INDIRECT=0 records the old per-draw calls for comparison).
        Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_DrawSignature;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_DrawCommands;
        unsigned char* m_DrawCommandData = nullptr;
        UINT64 m_DrawCommandCapacity = 0; // bytes: 96-byte commands, then 32-byte screen bounds per command
        std::unique_ptr<D3D12OcclusionCull> m_OcclusionCull; // opaque draws culled against the depth prepass (E999_RASTER_GPU_CULL=0: off)
        void SwapFrameResources(FrameResources& frame);
        std::vector<std::shared_ptr<EnvironmentMap>> m_ObjectProbes;
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,3> m_Baked;UINT m_BakedDescriptor=0;
        DirectX::XMFLOAT4X4 m_CascadeMatrices[4]{};
        std::uint64_t m_CascadeSignature[4]{};
        bool m_CascadeCacheValid[4]{};
        std::vector<std::shared_ptr<const Texture>> m_CachedTextures;
        bool m_TextureDescriptorsReady = false, m_CachedHdri = false;
        void PrepareTextureDescriptors(const Scene& scene);
        EnvironmentMap m_Environment;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_HalfFogTexture;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_HalfFogRtv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_FogHalfState, m_FogComposeState;
        bool m_ProfilePending = false;
        UINT64 m_TimestampFrequency = 0;
        Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_TimestampHeap;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_TimestampReadback;
        std::uint64_t m_LocalShadowSignature = 0;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_FogState;
        // SSR: the opaque pass writes its reflection inputs (targets 1..3, created on first use) and one full-screen
        // pass traces and composites them. m_ReflectionRtv: 3 real targets, then 3 null ones for SSR off.
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_SsrComposeState;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Reflection[3];
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_ReflectionRtv;
        UINT m_ReflectionDescriptor = 0;
        void EnsureReflectionTargets();
        Microsoft::WRL::ComPtr<ID3D12Resource> m_LightConstants;
        // Textured projected decals (editor decal nodes, C-7) in Raster: per-frame constants (b3) and
        // an albedo / normal map table (t0..t31, space1) after the baked-lighting volumes.
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, FrameCount> m_DecalConstants;UINT m_DecalDescriptor=0;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_LocalShadowMap;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_LocalShadowDsvHeap;
        UINT m_TaaWrite = 0;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Motion, m_TaaHistory[2];
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_TaaRtvHeap;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_MotionState, m_MotionDoubleSidedState, m_TaaState;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_AoGeometry, m_Ao[2];
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_AoRtv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_AoState, m_AoBlurState, m_AoDebugState;
        bool m_MeterPending = false;
        float m_MeterDeltaTime = 0.0f;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Meter, m_MeterReadback;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_MeterRtv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_MeterState;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT m_MeterFootprint{};
        UINT64 m_MeterBytes = 0;
        UINT m_BloomWidth = 1, m_BloomHeight = 1;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Bloom[2];
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_BloomRtvHeap;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_BloomExtractState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_BloomBlurState;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_HdrColor;
        FluidPass m_FluidPass;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_HdrRtvHeap;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_PostSrvHeap;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_PostRootSignature;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_PostState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_SkyState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_GlassState;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_SceneColor;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_SceneDepth;
        Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
        UINT m_SrvDescriptorSize = 0;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_ObjectConstants;
        unsigned char* m_ObjectConstantData = nullptr;
        UINT64 m_ObjectConstantCapacity = 0; Microsoft::WRL::ComPtr<ID3D12PipelineState> m_OutlineState; Microsoft::WRL::ComPtr<ID3D12Resource> m_ClothVertices; unsigned char* m_ClothVertexData = nullptr; UINT64 m_ClothCapacity = 0; std::vector<D3D12_VERTEX_BUFFER_VIEW> m_ClothViews,m_ClothPreviousViews;std::vector<D3D12_INDEX_BUFFER_VIEW> m_ClothIndexViews;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_RootSignature;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_State;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_DepthReuseState,m_DepthReuseDoubleSidedState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_FogReferenceState,m_FogComposeReferenceState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_FastState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_FastDoubleSidedState;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Depth;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_DsvHeap;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_ShadowState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_DoubleSidedState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_DoubleSidedShadowState;
        // Depth-only shadow casters (no pixel shader): opaque materials.
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_ShadowOpaqueState, m_ShadowOpaqueDoubleSidedState;
        // Alpha-blended materials (glTF BLEND), drawn sorted after the opaque and glass passes.
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_BlendState, m_BlendDoubleSidedState;
        // Opaque pipelines with the projected-decal loop, built the first time a scene has decals
        // (keeps it out of every other pipeline: it doubles GPU-validation PSO cost).
        void EnsureDecalStates();void EnsureBlendStates();
        std::filesystem::path m_ShaderPath;std::vector<D3D12_INPUT_ELEMENT_DESC> m_Inputs;D3D12_GRAPHICS_PIPELINE_STATE_DESC m_OpaqueDesc{};Microsoft::WRL::ComPtr<ID3DBlob> m_MainVs;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_DecalState, m_DecalDoubleSidedState, m_DecalDepthReuseState, m_DecalDepthReuseDoubleSidedState, m_DecalFastState, m_DecalFastDoubleSidedState;
        // Depth prepass writing motion too, and glass motion drawn after it without depth writes.
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_MotionGlassState, m_MotionGlassDoubleSidedState;
        // Depth / normal prepass [alpha-masked][with motion][double-sided] (PrepassVS, Cube.hlsl).
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_Prepass[2][2][2];
        Microsoft::WRL::ComPtr<ID3D12Resource> m_ShadowMap;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_ShadowDsvHeap;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_ShadowSrvHeap;
        // Prepass geometry for SSAO / SSR (Cube.hlsl PackGeometry): view depth, octahedral normal, object id in 8 bytes.
        static constexpr DXGI_FORMAT AoGeometryFormat = DXGI_FORMAT_R32G32_UINT;
    };
}

