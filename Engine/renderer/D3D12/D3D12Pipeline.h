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

namespace e999
{
    class Scene;
    class Texture;
    class Mesh;
    struct SceneObject;
    class D3D12Pipeline
    {
    public:
        static constexpr UINT FrameCount = 2;
        // Caller must wait for this slot's fence before selecting it.
        void BeginFrame(UINT slot);
        // Caller must drain the GPU before replacing size-dependent targets.
        void Resize(UINT width, UINT height);
        D3D12Pipeline(const D3D12Device& device, UINT width, UINT height, const EnvironmentMap* sharedEnvironment = nullptr);
        void CaptureReflectionProbe(const D3D12Device& device, const Scene& scene, const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum, const DirectX::XMFLOAT3& maximum, int probeIndex = -1);
        void SetLocalReflectionEnabled(bool enabled) { m_Environment.SetLocalEnabled(enabled); InvalidateTextureDescriptors(); ResetTaaHistory(); }
        void SetFrustumCulling(bool enabled) { m_FrustumCulling = enabled; }
        void SetLodEnabled(bool enabled) { m_LodEnabled = enabled; ResetTaaHistory(); }
        void SetOcclusionCulling(bool enabled) { m_OcclusionCulling = enabled; }
        UINT GetOcclusionCulledCount() const { return m_OcclusionCulled; }
        UINT GetLodCount() const { return m_LodCount; }
        void SetGtaoEnabled(bool enabled) { m_GtaoEnabled = enabled; ResetTaaHistory(); }
        bool IsGtaoEnabled() const { return m_GtaoEnabled; }
        void SetDecalsEnabled(bool enabled) { m_DecalsEnabled = enabled; ResetTaaHistory(); }
        // Called once per frame (when set) to composite volumetric fluids into the HDR scene.
        void SetFluidPass(FluidPass pass) { m_FluidPass = std::move(pass); }
        void SetOrderIndependentTransparency(bool enabled) { m_OitEnabled = enabled; ResetTaaHistory(); }
        void SetFilmicToneMapping(bool enabled) { m_FilmicToneMapping = enabled; }
        bool IsFilmicToneMapping() const { return m_FilmicToneMapping; }
        void SetColorGrade(float temperature, float tint, float saturation, float contrast);
        // Raster lens / film filters 0..1 (0 = off): vignette, luminance film grain, chromatic aberration, sharpen.
        void SetFilters(float vignette, float grain, float chromaticAberration, float sharpen);
    // Night stars in the sky pass: strength = night x graphics.stars (0 = none), angle = star field turn (radians).
    // Rain / snow / wet surfaces (Shaders/common/Weather.hlsli); a top-down rain cover map (shadow array slice 4) keeps roofed ground dry.
    void SetWeather(const WeatherState& weather){m_Weather=weather;}
    void SetNightSky(float strength, float angle){m_NightStars=strength>0?2+std::round(std::min(strength,2.f)*1000)+std::fmod(std::max(angle,0.f)/6.2831853f,1.f)*.999f:1.f;}
        void SetExposureCompensation(float ev);
        void ConfigureDynamicProbe(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum,
            const DirectX::XMFLOAT3& maximum, int probeIndex = -1);
        // Same graphics queue as rendering. Async skips busy capture resources.
        void UpdateDynamicProbe(const D3D12Device& device, const Scene& scene, bool asynchronous = false);
        void SetDynamicProbeEnabled(bool enabled) { m_DynamicProbeEnabled = enabled; }
        void SetDynamicProbeFrameBudget(float milliseconds) { m_DynamicProbeFrameBudget = std::max(0.f,milliseconds); }
        void SetDepthPrepassReuse(bool enabled) { m_DepthPrepassReuse=enabled; }
        void SetFogBlending(bool enabled) { m_FogBlending=enabled; }
        bool IsDynamicProbeEnabled() const { return m_DynamicProbeEnabled; }
        unsigned GetDynamicProbeUpdates() const { return m_DynamicProbeUpdates; }
        UINT GetDrawCount() const { return m_DrawCount; }
        // Sun cascades re-rendered so far (a cascade is reused while its matrix and the casters are unchanged).
        UINT64 GetCascadeRenders() const { return m_CascadeRenders; }
        UINT GetCulledCount() const { return m_CulledCount; }
        void SetSceneLighting(float environment, float sun);
        void SetExposureEV(float value);
        void SetSsrEnabled(bool enabled) { if (m_SsrEnabled != enabled) ResetTaaHistory(); m_SsrEnabled = enabled; }
        void SetHalfFog(bool enabled) { m_HalfFog = enabled; ResetTaaHistory(); }
        bool IsHalfFog() const { return m_HalfFog; }
        void SetGpuProfiling(bool enabled);
        bool IsGpuProfiling() const { return m_GpuProfiling; }
        // Pass timestamps without the profiling log (graphics.auto_quality reads GetGpuTimes).
        void SetAutoTiming(bool enabled) { m_AutoTiming = enabled; }
        void CompleteGpuProfile();
        const std::array<double,12>& GetGpuTimes() const { return m_GpuTimes; }
        void SetLocalVolumetricEnabled(bool enabled) { m_LocalVolumetricEnabled = enabled; ResetTaaHistory(); }
        bool IsLocalVolumetricEnabled() const { return m_LocalVolumetricEnabled; }
        void SetVolumetricEnabled(bool enabled) { m_VolumetricEnabled = enabled; ResetTaaHistory(); }
        bool IsVolumetricEnabled() const { return m_VolumetricEnabled; }
        void SetFogEnabled(bool enabled) { m_FogEnabled = enabled; ResetTaaHistory(); }
        bool IsFogEnabled() const { return m_FogEnabled; }
        void SetFogDensity(float density);
        void SetFogDistance(float start, float transition);
        float GetFogDensity() const { return m_FogDensity; }
        void SetFogHeight(float height, float falloff);
        void SetFogColor(const DirectX::XMFLOAT3& color);
        void AdvanceWind(float seconds);
        void SetWindEnabled(bool enabled) { m_WindEnabled = enabled; ResetTaaHistory(); }
        bool IsWindEnabled() const { return m_WindEnabled; }
        void SetSubsurfaceEnabled(bool enabled) { m_SubsurfaceEnabled = enabled; ResetTaaHistory(); }
        bool IsSubsurfaceEnabled() const { return m_SubsurfaceEnabled; }
        void SetCascadeDebug(bool enabled) { m_CascadeDebug = enabled; ResetTaaHistory(); }
        bool IsCascadeDebug() const { return m_CascadeDebug; }
        bool IsSsrEnabled() const { return m_SsrEnabled; }
        bool IsHdriEnabled() const { return m_Environment.IsHdriEnabled(); }
        void SetHdriEnabled(bool enabled) { m_Environment.SetHdriEnabled(enabled); ResetTaaHistory(); }
        // Sky panorama for IBL and background (nullptr = built-in); call with the GPU idle.
        void SetEnvironmentImage(const D3D12Device& device, const HdrImage* image) { m_Environment.SetImage(device, image); m_TextureDescriptorsReady = false; ResetTaaHistory(); }
        // Direction towards the sun (shading and cascaded shadows) and its colour (x sun intensity).
        void SetSun(const DirectX::XMFLOAT3& direction, const DirectX::XMFLOAT3& color);
        // Baked diffuse lighting (high preset) replaces the environment irradiance inside its
        // probe grid; nullptr disables it. Call with the GPU idle.
        void SetBakedLighting(const D3D12Device& device, const BakedLighting* lighting);
        bool HasBakedLighting() const { return m_BakedEnabled; }
        void SetTaaEnabled(bool enabled) { if (m_TaaEnabled != enabled) ResetTaaHistory(); m_TaaEnabled = enabled; }
        bool IsTaaEnabled() const { return m_TaaEnabled; }
        void ResetTaaHistory() { m_TaaHistoryValid = false; m_MotionHistoryValid = false; m_TaaFrame = 0; }
        void SetMotionDebug(bool enabled) { m_MotionDebug = enabled; }
        bool IsMotionDebug() const { return m_MotionDebug; }
        void SetSsaoEnabled(bool enabled) { if (m_SsaoEnabled != enabled) ResetTaaHistory(); m_SsaoEnabled = enabled; }
        void SetSsaoDebug(bool enabled) { m_SsaoDebug = enabled; }
        bool IsSsaoDebug() const { return m_SsaoDebug; }
        bool IsSsaoEnabled() const { return m_SsaoEnabled; }
        void SetPrecomputedSsaoKernel(bool enabled) { m_PrecomputedSsaoKernel = enabled; ResetTaaHistory(); }
        void SetSsaoSamples(unsigned count) { m_SsaoSamples = count >= 64 ? 64 : count >= 32 ? 32 : 16; ResetTaaHistory(); }
        void SetSsrSteps(unsigned count) { m_SsrSteps = count >= 72 ? 72 : 48; ResetTaaHistory(); }
        void SetLocalShadowCaching(bool enabled) { m_LocalShadowCaching = enabled; m_LocalShadowCacheValid = false; }
        void SetAutoExposureEnabled(bool enabled) { m_AutoExposure = enabled; }
        bool IsAutoExposureEnabled() const { return m_AutoExposure; }
        void SetExposureDeltaTime(float seconds);
        void CompleteExposure();
        void SetBloomEnabled(bool enabled) { m_BloomEnabled = enabled; }
        bool IsBloomEnabled() const { return m_BloomEnabled; }
        void SetBloomStrength(float value);
        float GetBloomStrength() const { return m_BloomStrength; }
        float GetExposureEV() const { return m_ExposureEV; }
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
        void CpuMark(RasterFrame& f, size_t stage);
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
        bool m_DynamicProbeEnabled = false;
        unsigned m_DynamicProbeUpdates = 0;
        bool m_LodEnabled = true, m_OcclusionCulling = true, m_GtaoEnabled = true;
        bool m_DecalsEnabled = true, m_OitEnabled = true, m_FilmicToneMapping = false;
        UINT m_OcclusionCulled = 0, m_LodCount = 0;
        std::vector<unsigned> m_LodHistory;
        DirectX::XMFLOAT4 m_ColorGrade{0,0,1,1};
        DirectX::XMFLOAT4 m_Filters{0,0,0,0};unsigned m_PostFrame=0;float m_NightStars=1;WeatherState m_Weather;DirectX::XMFLOAT4X4 m_RainMatrix{},m_RainRendered{};bool m_RainCacheValid=false;std::uint64_t m_RainSignature=0;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_PrecipitationState;
        float m_ExposureCompensation = 0;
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
        bool m_ProbeCapture = false;
        DirectX::XMFLOAT3 m_ProbePosition{}, m_ProbeMinimum{}, m_ProbeMaximum{};
        float m_EnvironmentIntensity = 1.0f, m_SunIntensity = 1.0f;
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,3> m_Baked;DirectX::XMFLOAT3 m_BakedMinimum{},m_BakedMaximum{};unsigned m_BakedCells[3]{};bool m_BakedEnabled=false;UINT m_BakedDescriptor=0;
        DirectX::XMFLOAT3 m_SunDirection{-0.3713907f, 0.7427814f, -0.5570860f}, m_SunColor{1, 1, 1}; // normalize(-0.5, 1, -0.75)
        bool m_FrustumCulling = true;
        UINT m_DrawCount = 0, m_CulledCount = 0;
        DirectX::XMFLOAT4X4 m_CascadeMatrices[4]{};
        std::uint64_t m_CascadeSignature[4]{};
        bool m_CascadeCacheValid[4]{};
        UINT64 m_CascadeRenders = 0;
        std::vector<std::shared_ptr<const Texture>> m_CachedTextures;
        bool m_TextureDescriptorsReady = false, m_CachedHdri = false;
        void PrepareTextureDescriptors(const Scene& scene);
        EnvironmentMap m_Environment;
        bool m_HalfFog = true;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_HalfFogTexture;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_HalfFogRtv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_FogHalfState, m_FogComposeState;
        bool m_GpuProfiling = false, m_ProfilePending = false, m_AutoTiming = false;
        float m_DynamicProbeFrameBudget=0;
        bool m_DepthPrepassReuse=true;
        bool m_FogBlending=true;
        UINT64 m_TimestampFrequency = 0;
        Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_TimestampHeap;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_TimestampReadback;
        std::array<double,12> m_GpuTimes{}, m_GpuAccumulated{};
        unsigned m_ProfileFrames = 0;
        std::chrono::steady_clock::time_point m_ProfileStart;
        bool m_LocalVolumetricEnabled = true;
        bool m_VolumetricEnabled = true;
        bool m_FogEnabled = true;
        unsigned m_SsaoSamples = 32;
        unsigned m_SsrSteps = 72;
        bool m_LocalShadowCaching = true, m_LocalShadowCacheValid = false;
        std::uint64_t m_LocalShadowSignature = 0;
        float m_FogDensity = 0.035f, m_FogHeight = 0.0f, m_FogFalloff = 0.25f;
        float m_FogStart = 0.0f, m_FogTransition = 0.0f;
        DirectX::XMFLOAT3 m_FogColor{0.45f,0.55f,0.65f};
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_FogState;
        double m_WindTime = 0;
        double m_PreviousWindTime = 0;
        bool m_WindEnabled = true;
        bool m_SubsurfaceEnabled = true;
        bool m_CascadeDebug = false;
        bool m_SsrEnabled = true;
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
        static constexpr UINT DecalMapDescriptors = 32; // maps of the first 16 decals; later ones draw untextured
        std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, FrameCount> m_DecalConstants;UINT m_DecalDescriptor=0;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_LocalShadowMap;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_LocalShadowDsvHeap;
        static constexpr UINT LocalShadowSize = 1024;
        static constexpr UINT LocalShadowSlices = 48;
        bool m_TaaEnabled = true, m_TaaHistoryValid = false, m_MotionDebug = false;
        bool m_MotionHistoryValid = false;
        const Scene* m_PreviousScene = nullptr;
        UINT m_TaaFrame = 0, m_TaaWrite = 0;
        DirectX::XMFLOAT4X4 m_PreviousViewProjection{}, m_PreviousUnjittered{};
        DirectX::XMFLOAT2 m_PreviousJitterUv{};
        DirectX::XMFLOAT3 m_PreviousCamera{};
        std::vector<DirectX::XMFLOAT4X4> m_PreviousWorlds;
        std::vector<std::array<float,MaxMorphTargets>> m_PreviousMorphs,m_CurrentMorphs;std::vector<const void*> m_PreviousMeshes;std::vector<std::array<DirectX::XMFLOAT4X4,256>> m_PreviousBones;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Motion, m_TaaHistory[2];
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_TaaRtvHeap;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_MotionState, m_MotionDoubleSidedState, m_TaaState;
        bool m_SsaoEnabled = true, m_SsaoDebug = false;
        bool m_PrecomputedSsaoKernel = true;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_AoGeometry, m_Ao[2];
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_AoRtv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_AoState, m_AoBlurState, m_AoDebugState;
        float m_ExposureEV = 0.0f;
        bool m_AutoExposure = true;
        bool m_MeterPending = false;
        float m_ExposureDeltaTime = 0.0f;
        float m_MeterDeltaTime = 0.0f;
        Microsoft::WRL::ComPtr<ID3D12Resource> m_Meter, m_MeterReadback;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_MeterRtv;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_MeterState;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT m_MeterFootprint{};
        UINT64 m_MeterBytes = 0;
        bool m_BloomEnabled = true;
        float m_BloomStrength = 0.2f;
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
        static constexpr UINT ShadowSize = 4096;
        // Prepass geometry for SSAO / SSR (Cube.hlsl PackGeometry): view depth, octahedral normal, object id in 8 bytes.
        static constexpr DXGI_FORMAT AoGeometryFormat = DXGI_FORMAT_R32G32_UINT;
        UINT m_Width;
        UINT m_Height;
    };
}

