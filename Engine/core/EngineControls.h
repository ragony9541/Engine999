#pragma once
#include <cstdint>
#include <string>
#include <array>
#include <map>
#include "Engine/gameplay/GameServices.h"
#include "Engine/core/Gamepad.h"
#include "Engine/renderer/scene/Cinema.h"
namespace e999 {
enum class RendererMode { Raster, RayTracing };
enum class PreviewScene { Gallery, Features, Materials };
struct EngineControls {
 std::map<std::string,GameUiNode> gameUi;std::vector<std::string> uiClicks,uiFonts;std::vector<std::uint64_t> audioFinished;std::vector<AudioCommand> audioCommands;std::map<std::uint64_t,AudioMeter> audioMeters;
 std::array<float,3> audioListener{},audioRight{1,0,0};bool cameraCollision=false;float cameraRadius=.2f;std::uint64_t cameraIgnore=0;
 std::string requestedScene;std::map<std::string,std::string> debugValues;
 RendererMode renderer=RendererMode::Raster;
 PreviewScene scene=PreviewScene::Gallery;
 bool running=true, paused=false, step=false, resetCamera=false, rtAccumulation=true;
 // dlssModel: 0 DLSS 4.5 transformer, 1 DLSS 3 CNN, 2 DLSS 4 transformer, 3 auto (4.5 on RTX 40 / 50, else 4).
 unsigned dlssQuality=0,dlssModel=3,frameMultiplier=1;
 bool rtAdvancedGlass=false,rtAdvancedVolume=false;float rtGlassDispersion=0,rtVolumeHeightFalloff=.1f,rtVolumeNoise=.4f,rtVolumeAnisotropy=.3f;unsigned rtVolumeBounces=3;
 bool rtDof=false,rtMotionBlur=false;float rtFocusDistance=6,rtLensRadius=.03f,rtShutterFraction=.5f;
 bool rtNtc=false;bool rtHairReconstruction=false;bool rtNativeHair=false;bool rtSkinRandomWalk=false;float rtSkinMeanFreePath=.003f,rtSkinAnisotropy=0;unsigned rtSkinSteps=128;
 bool rtCharacter=true,rtCtf=false;unsigned rtTextureFilter=0;
 bool rtGiPtTemporal=true,rtGiMotionSpatial=true;
 bool rtOmm=false;unsigned rtOmmLevel=6;
 bool rtSer=false;bool rtNrc=false;float rtNrcBounds=1024.f,rtNrcThreshold=.1f,rtNrcLearningRate=.01f;unsigned rtNrcIterations=4; bool rtSharc=false;float rtSharcScale=64.f;
 bool rtAutoExposure=false,rtColorGrading=false;float rtAutoExposureSpeed=1.5f,rtSaturation=1,rtContrast=1,rtTemperature=0;bool rtLocalExposure=false;float rtLocalExposureStrength=.4f;
 bool rtSky=false;float rtTimeOfDay=10,rtSunAzimuth=0,rtLatitude=40,rtSunIntensity=1,rtSkyHaze=1,rtSunSize=.53f,rtClouds=0,rtDayOfYear=125,rtStars=1,rtDayLength=0,rtRain=0,rtSnow=0,rtWetness=-1,rtSnowCover=-1,rtPuddles=.6f,rtLightning=0;bool rtMoon=true;
 bool rtHdr=false;float rtHdrPaperWhite=200,rtHdrPeak=1000;
 // graphics.rt.look / film / camera / lens / volumetric clouds (Cinema.h).
 RtCinema rtCinema;
 // Written by the engine every frame for the native game module (read-only there): view camera, frame and GPU times
 // (RT pass timestamps when graphics.gpu_profiling is on), render objects and their triangles.
 struct FrameReport{std::array<float,3> cameraPosition{},cameraForward{0,0,1};double frameMilliseconds=0,gpuMilliseconds=0;std::array<double,12> gpuPasses{};unsigned renderObjects=0,skinnedObjects=0,hiddenObjects=0;};FrameReport frameReport;
 float rtMegaGeometryError=1;
 float rtExposure=0;bool rtGi=true,rtDenoise=true,rtRayReconstruction=false,rtNrd=false,rtReGir=false,rtReStirPt=false,rtMegaGeometry=false,rtReStirDi=false,rtReStirGi=false;unsigned rtBounces=3;
 bool vsync=false, bloom=true, ao=false, gtao=true, ssr=false, taa=true;
 bool fog=true, halfFog=true, sunScattering=false, localScattering=false;
 bool dynamicProbe=false, hdri=true, autoExposure=false, filmic=true;
 bool decals=true, transparency=true, lod=true, culling=true;
 // NVIDIA Flow fluids (graphics.raster.fluid / graphics.rt.fluid): composite on/off and cell size in metres.
 bool fluid=true;float fluidCellSize=.01f,fluidEmission=1;
 // Experimental RTX Neural Shading (graphics.rt.neural_shading): applied when the engine creates its device.
 bool rtNeuralShading=false;
 bool wind=true, transmission=true, normalMaps=true, localShadows=true, pointLight=true, flashlight=true;
 // graphics.raster.hybrid: ray traced shadows, AO and reflections in raster on GPUs with ray tracing hardware.
 bool rasterHybrid=true;
 bool gpuProfiling=false, aoDebug=false, motionDebug=false, cascadeDebug=false;
 // graphics.auto_quality / graphics.target_fps (Run only, see AutoQuality.h): lower quality while the GPU misses the target.
 bool autoQuality=false;float targetFps=60;
 unsigned aoSamples=16, ssrSteps=48;
 unsigned renderWidth=1920,renderHeight=1080; // 0 x 0 = follow the window / viewport (graphics.resolution = :window)
 bool preserveAspect=true;
 bool focusSelection=false;
 std::array<bool,256> inputDown{},inputPressed{};float mouseX=0,mouseY=0;
 // Game UI input since the last Ruby tick: typed UTF-8 text (with \b backspace, \r enter), wheel
 // steps, and the cursor on the 1280x720 UI canvas (negative = outside the window).
 std::string textInput;float mouseWheel=0;
 // IME composition string currently being typed (UTF-8, not yet committed; drawn at the caret).
 std::string textComposition;
 // Environment panorama for both renderers ("" = built-in; Assets/....hdr/.exr), brightness 0..10, rotation 0..360 degrees.
 std::string hdriMap;float hdriIntensity=1,hdriRotation=0;
 // Last script breakpoint hit: "<file>\t<line>\n<name = value lines>" (the editor shows and clears it); Run pauses.
 std::string scriptBreak;
 // Baked lighting (graphics.raster.baked_lighting): raster uses Lighting/<scene>.e999light when present.
 // bakeLighting asks the editor preview to bake it (RT path tracer, progress in status.bakeProgress).
 bool bakedLighting=false,bakeLighting=false;float bakeSpacing=2;
 // A bake is physically dark indoors compared with the flat environment fallback, so it has its own EV.
 float bakedExposure=0.0f;
 // Editor preview: full raster effects (true) or the old fast basic-lighting preview.
 bool fullPreview=true;std::array<float,2> cursorCanvas{-1,-1};
 // Editor: draw gameUi over the edit preview (View > Game UI preview); never hit-tested there.
 bool uiPreview=false;
 // World ray under the game cursor (origin, unit direction) from the game camera; valid only while the cursor is inside.
 std::array<float,6> cursorRay{};bool cursorRayValid=false;
 // XInput pads polled by the application; rumble (low, high 0..1) is set by scripts.
 std::array<GamepadState,GamepadInput::MaxPads> gamepads{};std::array<std::array<float,2>,GamepadInput::MaxPads> rumble{};
 std::uint64_t viewCamera=0;bool cameraScriptOwned=false;float gameFov=0;
 // 2D scenes: camera.size from scripts (half the view height in world units; 0 = the camera node's orthoSize).
 float orthoSize=0;
 // Editor tile painting (2D): pressing and dragging in the viewport sets the cells under the cursor of the selected
 // tilemap to this tile (-1 erases) and saves the .e999tilemap file; -2 = off (clicks select). Each finished stroke is
 // queued in tileStrokes (file as referenced by the node, text before and after) for the editor's undo history.
 int tilePaint=-2;
 struct TileStroke{std::string file,before,after;};std::vector<TileStroke> tileStrokes;
 // Script camera.focus (m, 0 = graphics.rt.focus_distance) and camera.shake: amplitude (m), frequency (Hz), seconds left.
 float gameFocus=0;std::array<float,3> cameraShake{};
 bool gameCamera=false,cameraRequested=false;std::array<float,3> cameraEye{},cameraTarget{};
 float bloomStrength=.09f, exposure=-.3f, fogDensity=.0008f, fogStart=6.f;
 /* Raster filters (graphics.raster.color_grading / saturation / contrast / temperature / tint, vignette, film_grain,
    chromatic_aberration, sharpen): applied in the raster tone-map pass. Grading values act only with color_grading on;
    the lens and film effects are 0 = off. */
 bool rasterGrading=false;float rasterSaturation=1,rasterContrast=1,rasterTemperature=0,rasterTint=0,vignette=0,rasterGrain=0,chromaticAberration=0,sharpen=0;
 float environment=.25f, sun=0.f, normalStrength=.6f;
 float forward=0,right=0,up=0,yaw=0,pitch=0;
 std::uint64_t revision=1;
 void Changed() { ++revision; }
};
struct EngineStatus {
 // 2D scenes: sprites and visible tiles drawn last frame, and the 2D renderer's draw calls.
 unsigned sprites2D=0,tiles2D=0,drawCalls2D=0;
 std::uint64_t rtGiMotionSpatialDispatches=0;
 bool rtSharcActive=false;std::uint64_t rtSharcDispatches=0,rtSharcResets=0;
 std::uint64_t rtNrcFrames=0;
 unsigned rtNtcTextures=0;std::uint64_t rtNtcFrames=0;bool rtHairReconstructionActive=false;std::uint64_t rtHairResolveDispatches=0;unsigned rtNativeHairSegments=0;
 bool rtOmmActive=false;unsigned rtOpacityMicromaps=0;
 bool hybridActive=false; // raster frames trace hybrid rays (graphics.raster.hybrid on a GPU with RT hardware)
 std::uint64_t rtSerDispatches=0;
 RendererMode renderer=RendererMode::Raster;
 std::uint64_t frames=0, appliedRevision=0;
 double simulationSeconds=0;
 unsigned audioVoices=0,gameUiNodes=0;bool physicsGpu=false;unsigned physicsActors=0;
 // Physics stats (Performance panel): contact pairs, cloth particles (on the GPU), joints and the physics step time.
 unsigned physicsContacts=0,physicsJoints=0,clothParticles=0,clothGpuParticles=0;double physicsMilliseconds=0;unsigned fluidEmitters=0,fluidBlocks=0,fluidColliders=0;float bakeProgress=-1;bool bakedLightingActive=false;
 // The loaded bake's probe grid does not cover the scene (the scene grew or moved after baking, or the bake saw a
 // partly loaded model): the editor re-bakes it once.
 bool bakedLightingStale=false;bool rtNeuralShadingActive=false;
 bool rasterBloomEnabled=true,rasterAoEnabled=false,rasterAutoExposure=false;
 // Dedicated video memory used / OS budget (MiB) and textures streamed with fewer mips under pressure.
 unsigned vramUsageMiB=0,vramBudgetMiB=0;std::size_t texturesReduced=0;
 float rasterBloomStrength=0;
 unsigned width=0,height=0,renderWidth=0,renderHeight=0;
 // graphics.auto_quality: current level (0 = script settings .. 5) and the render scale it applies.
 unsigned autoQualityLevel=0;float renderScale=1;
 // Hardware tier of the GPU (AutoQuality.h: 0 high, 1 mid, 2 low, 3 integrated) and the editor preview frame cap (0 = none).
 unsigned hardwareTier=0,previewFpsCap=0;
 double frameMilliseconds=0,gpuMilliseconds=0;std::array<double,12> gpuPassMilliseconds{};bool gpuTimingValid=false;
    bool rtSupported=false, paused=false;
 std::array<float,3> cameraPosition{};std::array<float,16> viewProjection{};std::array<float,3> cameraForward{},cameraUp{};float cameraFov=45;
 bool preserveAspect=true;std::uint64_t selectedBoundsId=0,selectedBoundsRevision=0;std::array<float,3> selectedBoundsCenter{};
 bool hdrSupported=false,hdrActive=false;
 bool dlssSupported=false,frameGenerationSupported=false;unsigned dlssInputWidth=0,dlssInputHeight=0,dlssActiveQuality=0,dlssMaxMultiplier=1,dlssActiveMultiplier=1;std::uint64_t rtNrdDispatches=0,rtPtDispatches=0,rtRegirDispatches=0;unsigned rtMegaClusters=0;std::uint64_t dlssPresentedFrames=0;std::string dlssMessage;
 std::string message;
 std::array<float,9> selectedGizmoAxes{};bool selectedGizmoAxesValid=false;bool rasterResourcesCreated=false;
};
}






