#pragma once
// API-neutral raster renderer (V4 D3D11 plan step 2). RasterRenderer holds the raster settings, their setters and
// the CPU side of a frame (RasterPlan: LOD, CPU visibility, TAA jitter, cascades, light and decal constants);
// a backend (D3D12Pipeline, later D3D11) derives from it, owns the GPU resources and records the passes.
// Shaders are shared by the backends, so the constant layouts here are the shaders' (Cube.hlsl LightConstants).
#include "Engine/renderer/GraphicsDevice.h"
#include "Engine/renderer/scene/Weather.h"
#include "Engine/world/Scene.h"
#include <DirectXMath.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace e999
{
    class Mesh;
    struct HdrImage;
    struct BakedLighting;
    struct Light;
    struct SceneObject;

    // Local light shadow map slices (spot: 1, point: 6 each) in the light constants.
    inline constexpr unsigned RasterLocalShadowSlices = 48;

    // The CPU half of one raster frame. A backend's frame state derives from it.
    struct RasterPlan
    {
        RasterPlan(const Scene& frameScene, const DirectX::XMFLOAT4X4& unjittered, const DirectX::XMFLOAT3& camera)
            : scene(frameScene), unjitteredViewProjection(unjittered), cameraPosition(camera),
              frameObjects(frameScene.GetObjects()), viewProjection(unjittered) {}
        RasterPlan(const RasterPlan&) = delete;
        RasterPlan& operator=(const RasterPlan&) = delete;

        // The light constant buffer (Cube.hlsl LightConstants).
        struct GpuLight { DirectX::XMFLOAT4 positionRange, colorIntensity, directionInner, outerType; };
        struct GpuDecal { DirectX::XMFLOAT4X4 worldToDecal; DirectX::XMFLOAT4 color,settings; };
        struct LightConstants { DirectX::XMFLOAT4 count; GpuLight lights[Scene::MaxRasterLights]; DirectX::XMFLOAT4X4 matrices[RasterLocalShadowSlices]; DirectX::XMFLOAT4X4 cascades[4]; DirectX::XMFLOAT4 splits; DirectX::XMFLOAT4 options; DirectX::XMFLOAT4 fogColorDensity; DirectX::XMFLOAT4 fogHeight; DirectX::XMFLOAT4 fogDistance; DirectX::XMFLOAT4X4 frameViewProjection; DirectX::XMFLOAT4 probePosition, probeMinimum, probeMaximum; DirectX::XMFLOAT4 aoKernelOptions; DirectX::XMFLOAT4 aoKernel[64]; DirectX::XMFLOAT4 decalCount; GpuDecal decals[Scene::MaxDecals]; DirectX::XMFLOAT4 sunLight, sunTint, bakedMinimum, bakedMaximum, bakedCells; DirectX::XMFLOAT4X4 rainMatrix; DirectX::XMFLOAT4 weatherOptions, weatherFall, weatherLight; DirectX::XMFLOAT4 waterOptions, waterArea, waterRipples[16], stainOptions, stains[64], stainColors[64], weatherLightning, hybridOptions; DirectX::XMFLOAT4 probeGridOrigin, probeGridSpacing; DirectX::XMINT4 probeGridBase; DirectX::XMUINT4 probeGridMask; } lightConstants{};
        // Projected decals (same packing as the RT renderer): world -> unit box rows, colour,
        // roughness / metallic / normal strength / fade, map slots (2i albedo, 2i+1 normal), U / V axes.
        struct ProjectedDecal { DirectX::XMFLOAT4 rows[3]; DirectX::XMFLOAT4 color, material; DirectX::XMUINT4 textures; DirectX::XMFLOAT4 axisU, axisV; };
        struct ProjectedDecalConstants { DirectX::XMFLOAT4 count; ProjectedDecal decals[Scene::MaxProjectedDecals]; } projectedDecals{};
        unsigned projectedDecalCount = 0;
        // Bytes of projectedDecals to upload (the count and at least one decal).
        std::size_t ProjectedDecalBytes() const { return 16 + sizeof(ProjectedDecal) * std::max(projectedDecalCount, 1u); }
        // A selected LOD replaces the object's mesh for this frame only, in place (copying the objects cost
        // ~13 ms per frame for 9000 parts); the originals come back when the frame ends, also on an exception.
        struct LodSwap
        {
            std::vector<std::pair<SceneObject*, std::shared_ptr<const Mesh>>> originals;
            ~LodSwap() { for (auto& [object, mesh] : originals) object->mesh = std::move(mesh); }
        };

        const Scene& scene;
        DirectX::XMFLOAT4X4 unjitteredViewProjection;
        DirectX::XMFLOAT3 cameraPosition;
        const std::vector<SceneObject>& frameObjects;
        LodSwap lodSwap;
        std::chrono::steady_clock::time_point cpuLast = std::chrono::steady_clock::now();
        std::vector<bool> hidden;                       // CPU occlusion (box occluders) and hidden objects
        DirectX::XMFLOAT4X4 viewProjection;             // jittered with TAA
        DirectX::XMFLOAT2 jitterUv{};
        std::vector<const Light*> rasterLights;         // the most important lights for this viewpoint
        unsigned shadowPasses = 0;                      // local light shadow slices this frame
        DirectX::XMFLOAT4X4 cascades[4]{};
        DirectX::XMFLOAT4X4 lightViewProjection{};      // cascade 0 (object constants' shadow transform)
        std::vector<DirectX::XMFLOAT4X4> frameWorlds, frameNormals;
        unsigned nextShadowSlice = 0;

        static_assert(sizeof(ProjectedDecal) == 128);
        static_assert(sizeof(LightConstants) == 9280); // the light buffer holds RasterLightBufferBytes
    };
    inline constexpr unsigned RasterLightBufferBytes = (sizeof(RasterPlan::LightConstants) + 255) & ~255u;

    // Reflection probe grid (raster tiers): ProbeGridX x Y x Z probes on a world grid around the camera, ProbeGridSpacing
    // metres apart (layers ProbeGridLift above each multiple of the vertical spacing), in one cube array of ProbeGridSize
    // faces with ProbeGridMips GGX mips. A node's slot is its grid index modulo the grid size, so the window moves without
    // copies; a slot is used only once it holds the node the window assigns to it (probeGridMask).
    inline constexpr int ProbeGridX = 5, ProbeGridY = 3, ProbeGridZ = 5;
    inline constexpr unsigned ProbeGridSlots = ProbeGridX * ProbeGridY * ProbeGridZ, ProbeGridSize = 96, ProbeGridMips = 6;
    inline constexpr float ProbeGridSpacing[3] = {6.f, 3.5f, 6.f}, ProbeGridLift = 1.25f;

    class RasterRenderer
    {
    public:
        virtual ~RasterRenderer() = default;
        RasterRenderer(const RasterRenderer&) = delete;
        RasterRenderer& operator=(const RasterRenderer&) = delete;
        virtual GraphicsBackend Backend() const = 0;

        // Backend work: GPU resources, captures and readbacks.
        // Caller must drain the GPU before replacing size-dependent targets.
        virtual void Resize(unsigned width, unsigned height) = 0;
        virtual void CaptureReflectionProbe(const GraphicsDevice& device, const Scene& scene, const DirectX::XMFLOAT3& position,
            const DirectX::XMFLOAT3& minimum, const DirectX::XMFLOAT3& maximum, int probeIndex = -1) = 0;
        virtual void ConfigureDynamicProbe(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum,
            const DirectX::XMFLOAT3& maximum, int probeIndex = -1) = 0;
        // Same graphics queue as rendering. Async skips busy capture resources.
        virtual void UpdateDynamicProbe(const GraphicsDevice& device, const Scene& scene, bool asynchronous = false) = 0;
        virtual void SetLocalReflectionEnabled(bool enabled) = 0;
        virtual bool IsLocalReflectionEnabled() const = 0;
        virtual bool IsHdriEnabled() const = 0;
        virtual void SetHdriEnabled(bool enabled) = 0;
        // Sky panorama for IBL and background (nullptr = built-in); call with the GPU idle.
        virtual void SetEnvironmentImage(const GraphicsDevice& device, const HdrImage* image) = 0;
        // Baked diffuse lighting (high preset) replaces the environment irradiance inside its
        // probe grid; nullptr disables it. Call with the GPU idle.
        virtual void SetBakedLighting(const GraphicsDevice& device, const BakedLighting* lighting) = 0;
        virtual void CompleteGpuProfile() = 0;
        virtual void CompleteExposure() = 0;

        // Settings (the same for every backend).
        void SetFrustumCulling(bool enabled) { m_FrustumCulling = enabled; }
        void SetLodEnabled(bool enabled) { m_LodEnabled = enabled; ResetTaaHistory(); }
        void SetOcclusionCulling(bool enabled) { m_OcclusionCulling = enabled; }
        unsigned GetOcclusionCulledCount() const { return m_OcclusionCulled; }
        unsigned GetLodCount() const { return m_LodCount; }
        void SetGtaoEnabled(bool enabled) { m_GtaoEnabled = enabled; ResetTaaHistory(); }
        bool IsGtaoEnabled() const { return m_GtaoEnabled; }
        void SetDecalsEnabled(bool enabled) { m_DecalsEnabled = enabled; ResetTaaHistory(); }
        void SetOrderIndependentTransparency(bool enabled) { m_OitEnabled = enabled; ResetTaaHistory(); }
        void SetFilmicToneMapping(bool enabled) { m_FilmicToneMapping = enabled; }
        bool IsFilmicToneMapping() const { return m_FilmicToneMapping; }
        void SetColorGrade(float temperature, float tint, float saturation, float contrast);
        // Raster lens / film filters 0..1 (0 = off): vignette, luminance film grain, chromatic aberration, sharpen.
        void SetFilters(float vignette, float grain, float chromaticAberration, float sharpen);
        // Night stars in the sky pass: strength = night x graphics.stars (0 = none), angle = star field turn (radians).
        // Rain / snow / wet surfaces (Shaders/common/Weather.hlsli); a top-down rain cover map (shadow array slice 4) keeps roofed ground dry.
        void SetWeather(const WeatherState& weather) { m_Weather = weather; }
        void SetNightSky(float strength, float angle) { m_NightStars = strength > 0 ? 2 + std::round(std::min(strength, 2.f) * 1000) + std::fmod(std::max(angle, 0.f) / 6.2831853f, 1.f) * .999f : 1.f; }
        void SetExposureCompensation(float ev);
        void SetDynamicProbeEnabled(bool enabled) { m_DynamicProbeEnabled = enabled; }
        void SetDynamicProbeFrameBudget(float milliseconds) { m_DynamicProbeFrameBudget = std::max(0.f, milliseconds); }
        void SetDepthPrepassReuse(bool enabled) { m_DepthPrepassReuse = enabled; }
        void SetFogBlending(bool enabled) { m_FogBlending = enabled; }
        bool IsDynamicProbeEnabled() const { return m_DynamicProbeEnabled; }
        unsigned GetDynamicProbeUpdates() const { return m_DynamicProbeUpdates; }
        unsigned GetDrawCount() const { return m_DrawCount; }
        // Sun cascades re-rendered so far (a cascade is reused while its matrix and the casters are unchanged).
        std::uint64_t GetCascadeRenders() const { return m_CascadeRenders; }
        unsigned GetCulledCount() const { return m_CulledCount; }
        void SetSceneLighting(float environment, float sun);
        void SetExposureEV(float value);
        void SetSsrEnabled(bool enabled) { if (m_SsrEnabled != enabled) ResetTaaHistory(); m_SsrEnabled = enabled; }
        void SetHalfFog(bool enabled) { m_HalfFog = enabled; ResetTaaHistory(); }
        bool IsHalfFog() const { return m_HalfFog; }
        void SetGpuProfiling(bool enabled);
        bool IsGpuProfiling() const { return m_GpuProfiling; }
        // Pass timestamps without the profiling log (graphics.auto_quality reads GetGpuTimes).
        void SetAutoTiming(bool enabled) { m_AutoTiming = enabled; }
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
        // Direction towards the sun (shading and cascaded shadows) and its colour (x sun intensity).
        void SetSun(const DirectX::XMFLOAT3& direction, const DirectX::XMFLOAT3& color);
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
        void SetBloomEnabled(bool enabled) { m_BloomEnabled = enabled; }
        bool IsBloomEnabled() const { return m_BloomEnabled; }
        void SetBloomStrength(float value);
        float GetBloomStrength() const { return m_BloomStrength; }
        float GetExposureEV() const { return m_ExposureEV; }
        // Hybrid tier (graphics.raster.hybrid): ray traced sun / local light shadows, AO (radius metres, replaces the
        // screen-space kernel while AO is on) and reflections (replace the SSR march while SSR is on). Used only by a
        // backend whose hybrid shaders and acceleration structure are ready (HybridActive); others ignore it.
        void SetHybrid(bool shadows, float aoRadius, bool reflections, bool gi = false) { if (shadows != m_HybridShadows || aoRadius != m_HybridAoRadius || reflections != m_HybridReflections || gi != m_HybridGi) ResetTaaHistory(); m_HybridShadows = shadows; m_HybridAoRadius = std::max(aoRadius, 0.f); m_HybridReflections = reflections; m_HybridGi = gi; }
        virtual bool HybridActive() const { return false; }
        // Screen-space GI (D3D12 raster without the hybrid GI): runs with GTAO and TAA (it reads last frame's TAA output).
        void SetScreenGi(bool enabled) { if (enabled != m_ScreenGi) ResetTaaHistory(); m_ScreenGi = enabled; }
        // The backend renders GI this frame (ray traced or screen-space): the opaque pass reads it.
        virtual bool GiActive() const { return false; }
        virtual bool ScreenGiActive() const { return false; }
        // Reflection probe grid (ProbeGridX..): local reflections around the camera for every raster tier. Off while a room
        // probe (SetLocalReflectionEnabled) is used and in probe captures. UpdateProbeGrid captures a few probe faces per
        // call (nearest uncaptured nodes first, then a slow refresh of the oldest); call it once per frame before rendering,
        // on the rendering queue / context.
        void SetProbeGridEnabled(bool enabled) { if (enabled != m_ProbeGridEnabled) ResetTaaHistory(); m_ProbeGridEnabled = enabled; }
        bool IsProbeGridEnabled() const { return m_ProbeGridEnabled; }
        void UpdateProbeGrid(const GraphicsDevice& device, const Scene& scene, const DirectX::XMFLOAT3& camera);
        // Probes of the current window that are captured, and faces captured so far.
        unsigned GetProbeGridReady() const;
        std::uint64_t GetProbeGridFaces() const { return m_GridFaces; }
        // At most this many faces per UpdateProbeGrid call while filling, and no more once milliseconds of CPU time have
        // passed (0 = no time limit; tests capture a whole window at once).
        void SetProbeGridBudget(unsigned faces, float milliseconds = 2.5f) { m_GridFaceBudget = std::max(faces, 1u); m_GridTimeBudget = std::max(milliseconds, 0.f); }

        static constexpr unsigned ShadowSize = 4096;
        static constexpr unsigned LocalShadowSize = 1024;
        static constexpr unsigned LocalShadowSlices = RasterLocalShadowSlices;
        static constexpr unsigned DecalMapDescriptors = 32; // maps of the first 16 decals; later ones draw untextured

    protected:
        RasterRenderer(unsigned width, unsigned height);
        // CPU frame planning, in DrawScene order: PlanVisibility (LOD swap, CPU occlusion), then PlanView (TAA jitter,
        // lights, cascades, world matrices, rain cover, light and projected decal constants).
        void PlanVisibility(RasterPlan& f);
        void PlanView(RasterPlan& f);
        // E999_FRAME_PROFILE: CPU time of the recording stages (0 lod+occlusion .. 5 history), printed every 2 s.
        void CpuMark(RasterPlan& f, std::size_t stage);
        // Object constants (Cube.hlsl Transform, b0): ObjectConstantBytes, or SkinnedObjectConstantBytes with bones at
        // +768, previous bones at +768+256*64, normal matrices at +768+512*64 (morph weights at 528 / 576).
        static constexpr unsigned ObjectConstantBytes = 768, SkinnedObjectConstantBytes = 50176;
        // Writes one object's constants to destination (safe for different objects in parallel). clothDraw: vertex slot 2
        // holds simulated vertices; materialSlot: the object's first map in a bindless table (0 without one);
        // screenSpace: the SSAO / depth prepass inputs exist (false = shaders use no AO and draw with depth writes).
        void WriteObjectConstants(const RasterPlan& f, const SceneObject& object, std::size_t objectIndex, const DirectX::XMMATRIX& objectWorld,
            const DirectX::XMMATRIX& objectToClip, bool clothDraw, bool objectProbe, unsigned materialSlot, bool screenSpace, unsigned char* destination);
        // The history the next frame reads (motion vectors, TAA): worlds, meshes, bones, morphs, view, jitter.
        void FinishHistory(RasterPlan& f);
        // Hash of everything that changes a shadow depth map (meshes, transforms, alpha masks, wind, skinned poses):
        // a cached cascade or local slice is re-rendered only when it or the map's matrix changed.
        std::uint64_t ShadowCasterSignature(const RasterPlan& f) const;
        // Auto exposure from the 64 x 64 log2 luminance meter (MeterPS): the mean of the middle 80% of the finite
        // samples sets the target EV, approached faster when darkening. samples is reordered.
        void AdaptExposure(float* samples, std::size_t count, float deltaTime);
        // Per-frame vertex streams of simulated cloth and particle clouds (each live particle an octahedron of its
        // radius). One stream per object at offset: vertices x 16 bytes (position, octahedral normal 2 x 16 bits) for
        // vertex slot 2, vertices x 12 bytes of previous positions for slot 1 (motion vectors), then torn cloth's
        // 32-bit indices. vertices 0 = the object has no stream. Plan returns the bytes; Pack writes them.
        struct DeformedStream { std::uint64_t offset = 0; unsigned vertices = 0, indices = 0; };
        static std::uint64_t PlanDeformedStreams(const std::vector<SceneObject>& objects, std::vector<DeformedStream>& streams);
        static void PackDeformedStreams(const std::vector<SceneObject>& objects, const std::vector<DeformedStream>& streams, unsigned char* destination);
        std::vector<DeformedStream> m_DeformedStreams; // this frame's streams
        // Static reflection probe: six captured faces (size x size linear RGB, +X -X +Y -Y +Z -Z) as a 1024 x 512
        // panorama for EnvironmentMap::BuildLocalReflection; the capture view of each face is ProbeFaceView.
        static void CubeFacesToPanorama(const std::array<std::vector<float>, 6>& faces, unsigned size, HdrImage& panorama);
        static DirectX::XMMATRIX ProbeFaceView(const DirectX::XMFLOAT3& position, unsigned face);
        // Probe grid backend work: render one face (0..5, ProbeFaceView order) of the probe at position into the capture
        // staging (face 0 starts a probe: sync the capture renderer's lighting), and after face 5 filter the staging cube
        // into slot's mips of the cube array.
        virtual void CaptureProbeGridFace(const GraphicsDevice& device, const Scene& scene, unsigned face, const DirectX::XMFLOAT3& position) = 0;
        virtual void FilterProbeGrid(unsigned slot) = 0;
        bool ProbeGridActive() const { return m_ProbeGridEnabled && !m_ProbeCapture && !IsLocalReflectionEnabled(); }
        struct ProbeGridSlot { DirectX::XMINT3 node{}; bool valid = false, stale = false; std::uint64_t frame = 0; };
        // What the captures depend on besides the camera: sun, sky and baked light, weather, the scene's object count.
        // A change marks every probe stale; stale probes are recaptured one face every other call (oldest first).
        std::array<float, 14> m_GridLighting{};
        std::size_t m_GridObjects = 0;
        std::array<ProbeGridSlot, ProbeGridSlots> m_GridSlots{};
        DirectX::XMINT3 m_GridBase{}, m_GridNode{};
        bool m_GridPlaced = false, m_ProbeGridEnabled = true;
        bool m_ProbeGridCapture = false; // this renderer captures grid probes: objects hidden from probes are skipped
        // Shadow map sizes of this renderer (probe grid capture renderers use small ones: ProbeCaptureShadowSize).
        unsigned m_ShadowSize = ShadowSize, m_LocalShadowSize = LocalShadowSize;
        static constexpr unsigned ProbeCaptureShadowSize = 1024, ProbeCaptureLocalShadowSize = 256;
        int m_GridSlot = -1; unsigned m_GridFace = 0, m_GridFaceBudget = 3; float m_GridTimeBudget = 2.5f;
        std::uint64_t m_GridFrame = 0, m_GridFaces = 0;
        std::vector<std::array<float,MaxMorphTargets>> m_PreviousMorphs, m_CurrentMorphs;
        std::vector<const void*> m_PreviousMeshes;
        std::vector<std::array<DirectX::XMFLOAT4X4,256>> m_PreviousBones;

        bool m_HybridShadows = false, m_HybridReflections = false, m_HybridGi = false, m_ScreenGi = true;
        float m_HybridAoRadius = 0;
        unsigned m_HybridSerial = 0;
        bool m_DynamicProbeEnabled = false;
        unsigned m_DynamicProbeUpdates = 0;
        bool m_LodEnabled = true, m_OcclusionCulling = true, m_GtaoEnabled = true;
        bool m_DecalsEnabled = true, m_OitEnabled = true, m_FilmicToneMapping = false;
        unsigned m_OcclusionCulled = 0, m_LodCount = 0;
        std::vector<unsigned> m_LodHistory;
        DirectX::XMFLOAT4 m_ColorGrade{0,0,1,1};
        DirectX::XMFLOAT4 m_Filters{0,0,0,0};
        float m_NightStars = 1;
        WeatherState m_Weather;
        DirectX::XMFLOAT4X4 m_RainMatrix{};
        float m_ExposureCompensation = 0;
        bool m_ProbeCapture = false;
        DirectX::XMFLOAT3 m_ProbePosition{}, m_ProbeMinimum{}, m_ProbeMaximum{};
        float m_EnvironmentIntensity = 1.0f, m_SunIntensity = 1.0f;
        DirectX::XMFLOAT3 m_BakedMinimum{}, m_BakedMaximum{};
        unsigned m_BakedCells[3]{};
        bool m_BakedEnabled = false;
        DirectX::XMFLOAT3 m_SunDirection{-0.3713907f, 0.7427814f, -0.5570860f}, m_SunColor{1, 1, 1}; // normalize(-0.5, 1, -0.75)
        bool m_FrustumCulling = true;
        unsigned m_DrawCount = 0, m_CulledCount = 0;
        std::uint64_t m_CascadeRenders = 0;
        bool m_HalfFog = true;
        bool m_GpuProfiling = false, m_AutoTiming = false;
        float m_DynamicProbeFrameBudget = 0;
        bool m_DepthPrepassReuse = true;
        bool m_FogBlending = true;
        std::array<double,12> m_GpuTimes{}, m_GpuAccumulated{};
        unsigned m_ProfileFrames = 0;
        std::chrono::steady_clock::time_point m_ProfileStart;
        bool m_LocalVolumetricEnabled = true;
        bool m_VolumetricEnabled = true;
        bool m_FogEnabled = true;
        unsigned m_SsaoSamples = 32;
        unsigned m_SsrSteps = 72;
        bool m_LocalShadowCaching = true, m_LocalShadowCacheValid = false;
        float m_FogDensity = 0.035f, m_FogHeight = 0.0f, m_FogFalloff = 0.25f;
        float m_FogStart = 0.0f, m_FogTransition = 0.0f;
        DirectX::XMFLOAT3 m_FogColor{0.45f,0.55f,0.65f};
        double m_WindTime = 0;
        double m_PreviousWindTime = 0;
        bool m_WindEnabled = true;
        bool m_SubsurfaceEnabled = true;
        bool m_CascadeDebug = false;
        bool m_SsrEnabled = true;
        bool m_TaaEnabled = true, m_TaaHistoryValid = false, m_MotionDebug = false;
        bool m_MotionHistoryValid = false;
        const Scene* m_PreviousScene = nullptr;
        unsigned m_TaaFrame = 0;
        DirectX::XMFLOAT4X4 m_PreviousViewProjection{}, m_PreviousUnjittered{};
        DirectX::XMFLOAT2 m_PreviousJitterUv{};
        DirectX::XMFLOAT3 m_PreviousCamera{};
        std::vector<DirectX::XMFLOAT4X4> m_PreviousWorlds;
        bool m_SsaoEnabled = true, m_SsaoDebug = false;
        bool m_PrecomputedSsaoKernel = true;
        float m_ExposureEV = 0.0f;
        bool m_AutoExposure = true;
        float m_ExposureDeltaTime = 0.0f;
        bool m_BloomEnabled = true;
        float m_BloomStrength = 0.2f;
        unsigned m_Width;
        unsigned m_Height;
    };
}
