#pragma once
#include <stdexcept>
#include <cmath>
#include "D3D12RaytracingScene.h"
#include "Engine/renderer/scene/Atmosphere.h"
#include "Engine/renderer/scene/Weather.h"
#include "Engine/renderer/scene/Cinema.h"
#include "Engine/renderer/scene/SkyImage.h"
#include "Engine/renderer/resources/HdrImage.h"
#include "Engine/renderer/FluidPass.h"
#include <DirectXMath.h>
#include <array>
#include <unordered_map>
#include <chrono>
#include <vector>

namespace e999 {
class Texture;
class D3D12Nrd;
class D3D12Nrc;
class D3D12Ser;
class D3D12RtRenderer {
public:
    explicit D3D12RtRenderer(const D3D12Device& device,bool omm=false,UINT ommLevel=6);
    bool OmmEnabled()const{return m_Omm;}UINT OmmLevel()const{return m_OmmLevel;}
    UINT OpacityMicromaps()const{return m_Acceleration.OpacityMicromaps();}
    bool NeedsPrepare(const Scene& scene)const; // geometry changed or a decal uses an unregistered map
    UINT PtMotionHistoryFrames()const{return m_PtMotionRing-1;}
    ID3D12Resource* PtRcMotionBuffer()const{return m_PtRcPrevious.Get();}
    ~D3D12RtRenderer();
    // Compiles (and discards) these Shaders/*.cso pipelines concurrently and waits, so the driver
    // cache is warm before an option enables them on the render thread. Thread-safe with respect
    // to the device; call before the renderer is used for frames.
    void WarmPipelines(const std::vector<std::wstring>& files);
    void SetNrdEnabled(D3D12CommandContext&,bool enabled);
    void SetNrcEnabled(D3D12CommandContext&,bool enabled,float bounds=1024.f,float threshold=.1f,unsigned iterations=4,float learningRate=.01f);
    void Submitted(ID3D12CommandQueue*);
    UINT64 NrcFrames()const;
    ID3D12Resource* NrcCounters()const;
    ID3D12Resource* NrcQueryPaths()const;
    void SetSerEnabled(D3D12CommandContext&,bool);
    UINT64 SerDispatches()const;
    void SetSharcEnabled(D3D12CommandContext&,bool enabled,float sceneScale=64.f);
    bool SharcEnabled()const{return m_Sharc;}
    UINT64 SharcDispatchCount()const{return m_SharcDispatches;}
    UINT64 SharcResetCount()const{return m_SharcResets;}
    ID3D12Resource* RadianceImage()const{return m_Radiance.Get();} // Diagnostic readback; caller must drain.
    ID3D12Resource* FilteredImage()const{return m_Filtered.Get();} // Denoised (NRD / built-in filter) HDR before upscale; diagnostic readback.
    ID3D12Resource* UpscaledImage()const{return m_Upscaled.Get();} // DLSS SR/RR output HDR (null without DLSS); diagnostic readback.
    // Volumetric fluids composite into the post input each frame while set (forces the tone pass).
    void SetFluidPass(FluidPass pass){m_FluidPass=std::move(pass);}
    // Path-traced fluids: the prepass runs at the start of every Record (simulation + volume resample
    // on this list); the volume (R16G16 3D, smoke/temperature) and its bounds/fire-light texture are
    // read by camera, shadow and lighting rays. Null volume disables it.
    void SetFluidPrepass(std::function<void(ID3D12GraphicsCommandList*)> prepass){m_FluidPrepass=std::move(prepass);}
    void SetFluidVolume(ID3D12Resource* volume,ID3D12Resource* bounds,float cellMetres,float emission=1);
    // Experimental RTX Neural Shading (learned Disney BRDF for local lights; preview runtime device only).
    void SetNeuralShading(D3D12CommandContext& context,bool enabled);
    bool NeuralShadingEnabled()const{return bool(m_NeuralState);}
    std::uint64_t NeuralDispatchCount()const{return m_NeuralDispatches;}
    ID3D12Resource* MotionImage()const{return m_Motion.Get();} // Diagnostic readback; caller must drain.
    ID3D12Resource* ResolvedImage()const{return m_Upscaled.Get();} // Diagnostic readback; caller must drain.
    ID3D12Resource* OutputImage()const{return m_Output.Get();} // RGBA8 tone-mapped output (UAV state); caller must drain.
    ID3D12Resource* ExposureState()const{return m_ExposureBuffer.Get();} // float4 {exposure, EV, luminance, valid} (UAV state).
    ID3D12Resource* SharcStatsBuffer()const{return m_SharcBuffers[4].Get();} // Drain before diagnostic readback.
    UINT64 NrdDispatchCount()const;
    // DI denoiser (NRD path): direct light filtered apart from NRD so shadows stay sharp. E999_DI_DENOISE=0 turns it off.
    bool DiDenoiserActive()const{return m_UseNrd&&m_DiDenoise;}
    UINT64 DiDenoiseDispatchCount()const{return m_DiDispatches;}
    // All replacement operations require the calling context to drain first.
    void Prepare(const D3D12Device& device,D3D12CommandContext& context,const Scene& scene);
    void Resize(UINT width,UINT height);
    void Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,const Scene& scene,
        const DirectX::XMFLOAT4X4& vp,const DirectX::XMFLOAT3& eye,UINT slot);
    const Scene* Source() const { return m_Source; }
    UINT64 GetDispatchCount() const { return m_DispatchCount; }
    UINT GetInstanceCount() const { return m_Acceleration.GetInstanceCount(); }
    double GetGpuMilliseconds() const { return m_GpuMilliseconds; }
    // GPU time per section of the last completed frame: 0 setup / acceleration / uploads, 1 radiance caches
    // (SHaRC / NRC update), 2 primary trace (+ NRC query), 3 ReSTIR GI spatial, 4 ReSTIR PT, 5 denoise
    // (spatial filter / NRD / hair), 6 DLSS SR / RR, 7 post (fluid, blur, exposure, bloom, tone), 8 output copy.
    static constexpr UINT RtTimingMarks=10;
    const std::array<double,RtTimingMarks-1>& GetPassMilliseconds() const { return m_PassMilliseconds; }
    void Complete(UINT slot);
    bool cinemaGuides=false;
    ID3D12Resource* CinemaDepth()const{return m_Depth.Get();}
    ID3D12Resource* CinemaNormal()const{return m_NormalId.Get();}
    bool cinemaResolve=false;
    void BeginCinemaFrame(){m_OfflineFrame=true;m_Samples=0;m_HasHistory=false;m_Serial=0;}
    ID3D12Resource* CinemaReconstructed()const{return m_Upscaled.Get();}
    ID3D12Resource* CinemaLinear()const{return m_History.Get();}
    void SetAccumulationEnabled(bool enabled) { if(m_Accumulate!=enabled) { m_Accumulate=enabled; m_HasHistory=false; } }
        // Frames averaged into the current still image (0 while the camera, lights or objects change).
        UINT AccumulatedSamples() const { return m_Samples; }
    void SetExposureEV(float ev);
    // GPU auto exposure: centre-weighted log-average luminance, adapted at `speed` (0.1..10 /s).
    // SetExposureEV becomes the compensation. Grading: saturation 0..2, contrast 0.5..2,
    // temperature -1 (cool) .. 1 (warm), applied in the tone pass.
    void SetAutoExposure(bool enabled,float speed);
    void SetColorGrading(bool enabled,float saturation,float contrast,float temperature);
    // Local exposure 0..1: shrinks local contrast below middle grey by the strength (shade lifts) and above it by half.
    void SetLocalExposure(bool enabled,float strength);
    // Physical sky + sun (B-6). Disabled keeps the original gradient sky. Changing the time of
    // day recomputes the sky LUT on the CPU (about 1 ms) and restarts accumulation only.
    // Rain / snow / wet surfaces (Shaders/common/Weather.hlsli); set every frame while the weather is active.
    void SetWeather(const WeatherState& weather){m_Weather=weather;}const AtmosphereState& GetAtmosphere()const{return m_Atmosphere;}
    void SetAtmosphere(const AtmosphereSettings& settings);
// Same, and resizes the sky texture when clouds (graphics.rt.clouds > 0) need the 1024x512 sky (waits for the GPU then).
void SetAtmosphere(D3D12CommandContext& context,const AtmosphereSettings& settings);
// Equirect HDRI sky (lighting + background) while the physical sky is off; nullptr = gradient.
// Resampled into a 1024x512 sky LUT on the CPU; waits for the GPU when the texture changes size.
void SetHdri(D3D12CommandContext& context,std::shared_ptr<const HdrImage> image,float intensity=1,float rotation=0);
bool HdriActive()const{return m_Hdri&&!m_AtmosphereSettings.enabled;}
    // HDR output (C-5): the tone pass writes linear scRGB (1.0 = 80 nits) into an FP16 output
    // instead of sRGB 8-bit. paperWhite 80..500 nits (SDR white), peak 400..10000 nits.
    void SetHdr(bool enabled,float paperWhite,float peak);bool IsHdr()const{return m_Hdr;}
    const AtmosphereState& Atmosphere()const{return m_Atmosphere;}
    UINT64 AtmosphereUpdates()const{return m_AtmosphereUpdates;}
    // True when the prepared scene uses clear coat / sheen and the base path runs PureRtLobes.
    bool LobesActive()const{return m_SceneLobes&&m_LobesState;}
    // Cluster LOD screen error in pixels (C-8, MegaGeometry only); 0 keeps full resolution.
    void SetMegaGeometryError(float pixels){if(!std::isfinite(pixels)||pixels<0||pixels>16)throw std::invalid_argument("MegaGeometry LOD error must be 0..16 pixels.");m_MegaGeometryError=pixels;}
    UINT LodInstances()const{return m_Acceleration.LodInstances();}UINT LodTriangles()const{return m_Acceleration.LodTriangles();}UINT64 LodRebuilds()const{return m_Acceleration.LodRebuilds();}
    UINT64 ExposureDispatches()const{return m_ExposureDispatches;}
    void AdvanceWind(float seconds);
    void SetWindEnabled(bool enabled){if(m_WindEnabled!=enabled){m_WindEnabled=enabled;m_HasHistory=false;}}
    void SetBloom(bool enabled,float strength);
    void SetFog(bool enabled,float density,float start);
    void SetReStirEnabled(const D3D12Device&,D3D12CommandContext&,bool enabled);
    void SetAdvancedGlass(bool enabled,float dispersion);
    void SetAdvancedVolume(bool enabled,float heightFalloff,float noiseAmount,float anisotropy,unsigned bounces);
    void SetDepthOfField(bool enabled,float focusDistance,float lensRadius);
    // Looks, film, physical camera, lens character and volumetric clouds (Cinema.h). The camera replaces the lens radius
    // (focal length / 2N), the shutter fraction (shutter x 60 fps) and, without auto exposure, the manual exposure.
    // Volumetric clouds replace the clouds painted into the sky texture, so toggling them rebuilds the sky (context: its size may change).
    void SetCinema(D3D12CommandContext& context,const RtCinema& cinema){cinema.Validate();const bool skyChange=cinema.volumetricClouds!=m_Cinema.volumetricClouds;m_Cinema=cinema;
        if(skyChange&&m_AtmosphereSettings.enabled&&m_AtmosphereSettings.clouds>0){EnsureSkySize(&context);m_CloudLut=CloudyAtmosphere()?CloudySkyLut(m_Atmosphere,m_AtmosphereSettings.clouds,m_SkyWidth,m_SkyHeight):std::vector<DirectX::XMFLOAT4>{};++m_AtmosphereUpdates;m_Samples=0;}}
    const RtCinema& Cinema()const{return m_Cinema;}
    void SetMotionBlur(D3D12CommandContext&,bool enabled,float shutterFraction);
    void SetMegaGeometryEnabled(D3D12CommandContext&,bool);
    UINT MegaGeometryClusters()const{return m_Acceleration.MegaGeometryClusters();}
    void SetReStirPtEnabled(D3D12CommandContext&,bool);
    UINT64 ReStirPtDispatchCount()const{return m_PtDispatches;}
    ID3D12Resource* PtReservoirBuffer()const{return m_PtReservoirs.Get();}
    UINT PtReservoirSide()const{return UINT((m_Serial-1)%2);}
    void SetReGirEnabled(D3D12CommandContext&,bool);
    UINT64 ReGirDispatchCount()const{return m_ReGirDispatches;}
    ID3D12Resource* ReGirBuffer()const{return m_ReGirRis.Get();}
    // Light grid (RtSceneLimits.h): on by default, built each frame the scene has more than RT_FULL_LIGHT_LOOP lights.
    // Turning it off (comparison tests only) samples every light at every point as before.
    void SetLightGridEnabled(bool enabled){m_LightGridEnabled=enabled;}
    UINT64 LightGridBuildCount()const{return m_LightGridBuilds;}
    ID3D12Resource* LightGridBuffer()const{return m_LightGrid.Get();}
    void SetReStirGiEnabled(D3D12CommandContext&,bool enabled);
    ID3D12Resource* GiReservoirBuffer()const{return m_GiReservoirs.Get();} // Optional diagnostic readback; caller must drain.
    UINT GiReservoirSide()const{return UINT((m_Serial-1)%2);}
    bool ReStirGiEnabled()const{return m_ReStirGi;}
    bool ReStirEnabled()const{return m_ReStir;}
    std::array<DirectX::XMFLOAT4,4> ProbeHistorySurface(D3D12CommandContext&); // Synchronous diagnostic of actual current/previous shading.
    void SetGiPtTemporalEnabled(bool enabled){if(m_GiPtTemporal!=enabled){m_GiPtTemporal=enabled;m_HasHistory=false;m_Samples=0;}}
    void SetNativeHairEnabled(D3D12CommandContext&,bool);
    void SetNtcEnabled(D3D12CommandContext&,bool);
    UINT NtcTextures()const{return m_NtcTextures;}
    UINT64 NtcFrames()const{return m_NtcFrames;}
    std::array<UINT,4> ReadNtcStats(D3D12CommandContext&);
    void EnableNtcDiagnostics(bool enabled){m_NtcDiagnostics=enabled;}
    void SetHairReconstruction(D3D12CommandContext&,bool);
    UINT64 HairResolveDispatches()const{return m_HairResolveDispatches;}
    bool HairReconstructionActive()const{return m_NativeHair&&m_HairReconstruction;}
    UINT NativeHairSegments()const{return m_Acceleration.NativeCurveSegments();}
    void SetCharacterEnabled(bool enabled){if(m_Character!=enabled){m_Character=enabled;m_HasHistory=false;m_Samples=0;}}
    void SetSkinRandomWalk(bool enabled,float meanFreePath=.003f,float anisotropy=0,unsigned steps=128){
        if(enabled&&m_ReStirPt)throw std::invalid_argument("Skin random walk requires ReSTIR PT disabled.");
        if(!std::isfinite(meanFreePath)||meanFreePath<.0001f||meanFreePath>1||!std::isfinite(anisotropy)||anisotropy<-.9f||anisotropy>.9f||steps<16||steps>256)throw std::invalid_argument("Invalid skin random walk settings");
        if(m_SkinRandomWalk!=enabled||m_SkinMeanFreePath!=meanFreePath||m_SkinAnisotropy!=anisotropy||m_SkinSteps!=steps){m_SkinRandomWalk=enabled;m_SkinMeanFreePath=meanFreePath;m_SkinAnisotropy=anisotropy;m_SkinSteps=steps;m_HasHistory=false;m_Samples=0;}
    }
    void SetCtfEnabled(bool enabled){if(m_Ctf!=enabled){m_Ctf=enabled;m_HasHistory=false;m_Samples=0;}}
    void SetTextureFilter(unsigned filter){if(filter>3)throw std::invalid_argument("RT texture filter must be 0..3.");if(m_TextureFilter!=filter){m_TextureFilter=filter;m_HasHistory=false;m_Samples=0;}}
    void SetGiMotionSpatialEnabled(bool enabled){if(m_GiMotionSpatial!=enabled){m_GiMotionSpatial=enabled;m_HasHistory=false;m_Samples=0;}}
    UINT64 GiMotionSpatialDispatchCount()const{return m_GiSpatialDispatches;}
    void SetPathOptions(bool diffuseGi,unsigned bounces,bool denoise=true);
    void SetDlssOptions(const D3D12Device&,D3D12CommandContext&,unsigned quality,unsigned model,unsigned multiplier,bool reconstruction=false);
    // Call once per frame before rendering: re-sizes after a failed DLSS evaluation (RR / SR fell back).
    void RecoverDlss(D3D12CommandContext&);
    // hudless / ui: pre-UI copy and UI layer from a frame overlay (game UI), when present.
    void TagGeneration(ID3D12GraphicsCommandList*,ID3D12Resource*,bool preserveAspect,ID3D12Resource* hudless=nullptr,ID3D12Resource* ui=nullptr);
    bool FrameGenerationRequested()const{return m_Dlss&&m_Multiplier>1;}
    D3D12Dlss* Dlss()const{return m_Dlss;}UINT InputWidth()const{return m_InputWidth;}UINT InputHeight()const{return m_InputHeight;}unsigned DlssQuality()const{return m_ActiveQuality;}
private:
    Microsoft::WRL::ComPtr<ID3D12Resource> m_PtMotionPaths,m_PtRcPrevious;
    UINT m_PtMotionRing=2;
    bool m_Omm=false;UINT m_OmmLevel=6;
    std::unique_ptr<D3D12Ser> m_Ser;
    Microsoft::WRL::ComPtr<ID3DBlob> m_RootBlob;
    std::unique_ptr<D3D12Nrc> m_Nrc;
    std::array<Microsoft::WRL::ComPtr<ID3D12PipelineState>,3> m_NrcStates;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_NrcFrames;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_NrcFactors;
    float m_NrcBounds=1024.f,m_NrcThreshold=.1f,m_NrcLearningRate=.01f;unsigned m_NrcIterations=4;
    UINT m_LastRecordedSlot=0;
    bool m_NativeHair=false;
    bool m_NtcEnabled=false,m_NtcDiagnostics=false;UINT m_NtcTextures=0;UINT64 m_NtcFrames=0;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_NtcStats,m_NtcStatsZero;
    bool m_SkinRandomWalk=false;float m_SkinMeanFreePath=.003f,m_SkinAnisotropy=0;unsigned m_SkinSteps=128;
    bool m_Character=true,m_Ctf=false;unsigned m_TextureFilter=0;
    bool m_GiPtTemporal=true,m_GiMotionSpatial=true;UINT64 m_GiSpatialDispatches=0;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_GiSpatialState;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_GiWeights;
    bool m_Sharc=false;float m_SharcScale=64.f;
    static constexpr UINT SharcCapacity=262144;
    UINT64 m_SharcDispatches=0,m_SharcResets=0;
    std::array<Microsoft::WRL::ComPtr<ID3D12PipelineState>,4> m_SharcStates;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,5> m_SharcBuffers;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_SharcFrames;
    Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_Root;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_State,m_NtcState,m_ToneState,m_DenoiseState,m_BloomState,m_NrdCompositeState,m_ReGirState,m_MotionBlurState;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_MotionBlurImage;
    bool m_AdvancedGlass=false;float m_GlassDispersion=0;
    bool m_AdvancedVolume=false;float m_VolumeHeightFalloff=.1f,m_VolumeNoise=.4f,m_VolumeAnisotropy=.3f;unsigned m_VolumeBounces=3;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_VolumeHistory;
    bool m_Dof=false,m_MotionBlur=false;float m_FocusDistance=6,m_LensRadius=.03f,m_ShutterFraction=.5f;RtCinema m_Cinema;
    std::array<Microsoft::WRL::ComPtr<ID3D12PipelineState>,4> m_PtStates;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_PtReservoirs;bool m_ReStirPt=false,m_MegaGeometry=false;UINT64 m_PtDispatches=0;
    std::unique_ptr<D3D12Nrd> m_Nrd;bool m_UseNrd=false;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,6> m_NrdTextures;
    // u36..u46: DI input (diffuse, specular), history pair, scratch A pair, scratch B pair, previous guide, previous / current moments.
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,11> m_DiTextures;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_DiTemporalState,m_DiAtrousState;
    bool m_DiDenoise=true;UINT64 m_DiDispatches=0;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,6> m_BloomLevels;bool m_Bloom=false;float m_BloomStrength=.09f;
    bool m_Fog=false;float m_FogDensity=.0008f,m_FogStart=6.f;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_Radiance,m_Depth,m_Motion,m_Upscaled,m_NormalId,m_Filtered;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_NeuralState;Microsoft::WRL::ComPtr<ID3D12Resource> m_NeuralWeights;std::uint64_t m_NeuralDispatches=0;
    FluidPass m_FluidPass;std::function<void(ID3D12GraphicsCommandList*)> m_FluidPrepass;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_FluidVolume,m_FluidBounds;float m_FluidCellSize=.01f,m_FluidEmission=1;bool m_FluidDescriptors=false;
    float m_PixelsPerMetre=1;bool m_ToonOutline=false; // RT toon outline pass (ToneMain): any toon object with an outline
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_HairResolveState;
    bool m_HairReconstruction=false;UINT64 m_HairResolveDispatches=0;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,4> m_RrGuides;bool m_RrRead=false,m_Reconstruction=false;
    D3D12Dlss* m_Dlss=nullptr;UINT m_InputWidth=0,m_InputHeight=0;unsigned m_Quality=0,m_Model=0,m_Multiplier=1,m_ActiveQuality=0;
    DirectX::XMFLOAT3 m_PreviousEye{};bool m_GuideRead=false,m_FilterRead=false;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_Heap;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_Output,m_History,m_EmissiveObjects,m_MeshStrides;UINT m_EmissiveCount=0,m_EmissiveTriangleCount=0;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_DiReservoirs,m_DiSurfaces,m_DiNeighbors,m_EmissiveTriangles,m_EmissiveCache;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_EmissiveCacheState;bool m_ReStir=false,m_ReStirGi=false;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_GiReservoirs,m_ReGirRis;bool m_ReGir=false;UINT64 m_ReGirDispatches=0;
    Microsoft::WRL::ComPtr<ID3D12Resource> m_LightGrid;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_LightGridState,m_ToonOutlineState;bool m_LightGridEnabled=true,m_LightGridActive=false;UINT64 m_LightGridBuilds=0;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_Objects;std::vector<unsigned char> m_ObjectData;std::vector<DirectX::XMFLOAT4X4> m_PreviousTransforms;
    // Persistently mapped per-slot object buffers; only objects changed since the slot's last
    // use are copied (A-6). Static large scenes no longer re-upload every object each frame.
    std::array<void*,2> m_ObjectMapped{};std::array<std::vector<UINT>,2> m_ObjectDirty;std::array<std::vector<unsigned char>,2> m_ObjectDirtyFlag;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_Frames,m_Times;
    WeatherState m_Weather;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_SkyLut;Microsoft::WRL::ComPtr<ID3D12Resource> m_SkyTexture;D3D12_RESOURCE_STATES m_SkyTextureState=D3D12_RESOURCE_STATE_COMMON;UINT64 m_SkyTextureVersion=0;AtmosphereSettings m_AtmosphereSettings;AtmosphereState m_Atmosphere;UINT64 m_AtmosphereUpdates=0;std::shared_ptr<const HdrImage> m_Hdri;float m_HdriIntensity=1,m_HdriRotation=0;std::vector<DirectX::XMFLOAT4> m_HdriLut,m_SkyUpload;UINT m_SkyWidth=AtmosphereState::LutWidth,m_SkyHeight=AtmosphereState::LutHeight;void CreateSkyResources(UINT width,UINT height);std::vector<DirectX::XMFLOAT4> m_CloudLut;/* Large sky LUT: the flat cloud deck (without volumetric clouds) or the night sky (stars need the resolution). */bool CloudyAtmosphere()const{return m_AtmosphereSettings.enabled&&((m_AtmosphereSettings.clouds>0&&!m_Cinema.volumetricClouds)||(m_AtmosphereSettings.stars>0&&SunDirection(m_AtmosphereSettings.timeOfDay,m_AtmosphereSettings.azimuth,m_AtmosphereSettings.latitude,m_AtmosphereSettings.dayOfYear).y<.02f));} /* from the settings, not m_Atmosphere: SetAtmosphere(context, ...) sizes the texture before the new state exists */void EnsureSkySize(D3D12CommandContext* context);
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_DecalBuffers;std::unordered_map<const Texture*,UINT> m_DecalSlots;
    float m_MegaGeometryError=1;bool m_Hdr=false;float m_HdrPaperWhite=200,m_HdrPeak=1000;
    bool m_SceneLobes=false;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_LobesState;
    // Per frame slot: up to RT_MAX_LIGHTS current / previous local lights (root SRVs 24/25).
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> m_LightBuffers,m_PreviousLightBuffers;
    std::array<bool,2> m_Pending{};
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> m_Queries;
    D3D12RaytracingScene m_Acceleration;
    const Scene* m_Source=nullptr;
    UINT m_Width=0,m_Height=0,m_Stride=0,m_Samples=0;
    UINT64 m_Serial=0,m_DispatchCount=0,m_Frequency=0;
    double m_GpuMilliseconds=0;std::array<double,RtTimingMarks-1> m_PassMilliseconds{};
    DirectX::XMFLOAT4X4 m_LastVp{};
    std::vector<DirectX::XMFLOAT4> m_LastLights; // four float4 per light, as uploaded
    bool m_HasHistory=false;std::uint64_t m_PrepareSignature=0;
    bool m_Accumulate=true,m_OfflineFrame=false;
    bool m_AutoExposure=false,m_ExposureReset=true,m_ColorGrading=false,m_LocalExposure=false;float m_LocalExposureStrength=.4f;float m_AutoExposureSpeed=1.5f,m_Saturation=1,m_Contrast=1,m_Temperature=0;UINT64 m_ExposureDispatches=0;
    std::chrono::steady_clock::time_point m_LastExposureTime{};Microsoft::WRL::ComPtr<ID3D12Resource> m_ExposureBuffer;Microsoft::WRL::ComPtr<ID3D12PipelineState> m_ExposurePso;
    bool m_WindEnabled=true;float m_WindTime=0;float m_ExposureEV=0;bool m_DiffuseGi=true,m_Denoise=true;unsigned m_Bounces=3;
};
}




