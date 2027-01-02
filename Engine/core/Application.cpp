#include <cmath>
#include <iostream>
//core
#include "Application.h"
#include "Engine/renderer/D3D12/D3D12Dlss.h"
#include "Engine/renderer/D3D12/D3D12Omm.h"
#include "AutoQuality.h"
#include "HardwareProbe.h"
#include <numeric>
#include "Engine/physics/PhysicsWorld.h"
#include "Engine/fluid/FluidSimulation.h"
#include "Engine/gameplay/GameUiRenderer.h"
#include "Engine/authoring/AuthoredScene.h"
#include "Engine/authoring/Hierarchy.h"
#include "Engine/authoring/AssetBounds.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/assets/Terrain.h"
#include <optional>
#include <d3d12sdklayers.h>
#include "Engine/assets/ModelLoader.h"
#include "Time.h"
#include "BackgroundMode.h"
#include <functional>
#include <future>
#include <map>
#include "Window.h"
#include "Input.h"
#include "Log.h"

//renderer
#include "Engine/renderer/D3D12/D3D12Device.h"
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/RtSceneLimits.h"
#include "Engine/renderer/D3D12/D3D12DisplayScaler.h"
#include "Engine/renderer/D3D12/D3D12SwapChain.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D11/D3D11Context.h"
#include "Engine/renderer/D3D11/D3D11DisplayScaler.h"
#include "Engine/renderer/D3D11/D3D11Pipeline.h"
#include "Engine/render2d/Scene2D.h"
#include <fstream>
#include "Engine/render2d/D3D11Renderer2D.h"
#include "Engine/render2d/D3D12Renderer2D.h"
#include "Engine/renderer/D3D11/D3D11SwapChain.h"
#include "Engine/renderer/GraphicsDeviceFactory.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/resources/SphereMesh.h"
#include "Engine/renderer/resources/LeafMesh.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/renderer/scene/GalleryScene.h"
#include "Engine/renderer/scene/SkyImage.h"
#include "Engine/renderer/D3D12/D3D12LightBaker.h"
#include "Engine/renderer/resources/HdrImage.h"
#include "Engine/physics/Cloth.h"
#include <algorithm>
#include <stdexcept>
#include <string>
#include <sstream>

namespace e999
{
    // Development: E999_HYBRID_OFF=gi,reflections,ao,shadows,ssgi turns single hybrid raster features off (A/B captures).
    static bool HybridPart(const char* part)
    {
        static const std::string off = [] { const char* v = std::getenv("E999_HYBRID_OFF"); return std::string(v ? v : ""); }();
        return off.find(part) == std::string::npos;
    }

    void Application::Run(const ApplicationHost& host)
    {
        const auto startup=std::chrono::steady_clock::now();
        auto mark=[&](const char* stage){ const auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-startup).count(); std::ostringstream message;message<<"Startup "<<stage<<": "<<seconds<<" s"; Log::Info(message.str().c_str()); };
        Input::Reset();
        EngineControls defaults;
        auto& control=host.controls?*host.controls:defaults;
        EngineStatus status;
        PhysicsWorld physics;GameAudio audio;
        std::uint64_t applied=0;
        PreviewScene selected=PreviewScene::Gallery;
        std::unique_ptr<Window> ownedWindow;if(!host.window)ownedWindow=std::make_unique<Window>(1280, 720, L"Engine999",host.viewportParent);
        Window& window=host.window?*host.window:*ownedWindow;
        // Callbacks capture this frame's locals; a borrowed window outlives them.
        struct WindowCallbacks {Window& window;~WindowCallbacks(){window.pick=nullptr;window.wheel=nullptr;window.character=nullptr;window.composition=nullptr;window.filter=nullptr;window.pointer=nullptr;}} windowCallbacks{window};
        struct ViewportLifetime {const ApplicationHost& host;~ViewportLifetime(){if(host.viewportClosing)host.viewportClosing();}} viewportLifetime{host};
        window.filter=host.filter;window.pointer=host.pointer;
        if(host.viewportReady) host.viewportReady(window.GetNativeHandle());
        std::unique_ptr<GraphicsDevice> ownedDevice;// Experimental RTX Neural Shading needs its device from the preview runtime, chosen here at startup.
        const bool neuralDevice=!host.renderDevice&&!host.previewOnly&&control.renderer==RendererMode::RayTracing&&control.rtNeuralShading;
        // E999_D3D12_DEBUG=1 (development): D3D12 debug layer with every warning / error printed to stderr as it
        // happens, so a "GPU device removed" can be traced to the call that caused it.
        const bool d3dDebug=!host.renderDevice&&GetEnvironmentVariableW(L"E999_D3D12_DEBUG",nullptr,0)>0;
        if(d3dDebug&&!GraphicsApiForcedD3D11()){Microsoft::WRL::ComPtr<ID3D12Debug> debug;if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))debug->EnableDebugLayer();}
        // D3D12 first; GPUs without D3D12 feature level 12_0 (or E999_GRAPHICS_API=d3d11) run the D3D11 raster renderer.
        std::string backendNote;GraphicsDeviceOptions deviceOptions;deviceOptions.dlss=control.renderer==RendererMode::RayTracing||host.previewOnly;deviceOptions.neuralPreview=neuralDevice;
        if(!host.renderDevice)ownedDevice=CreateGraphicsDevice(deviceOptions,&backendNote);GraphicsDevice& device=host.renderDevice?*host.renderDevice:*ownedDevice;
        // D3D12-only features (RT, DLSS, Flow fluids, GPU cloth, light baking) go through dx12 and are off on D3D11.
        D3D12Device* const dx12=device.Backend()==GraphicsBackend::D3D12?&static_cast<D3D12Device&>(device):nullptr;
        D3D11Device* const dx11=device.Backend()==GraphicsBackend::D3D11?&static_cast<D3D11Device&>(device):nullptr;
        auto dlss=[dx12]()->D3D12Dlss*{return dx12?dx12->Dlss():nullptr;};
        if(d3dDebug&&dx12){Microsoft::WRL::ComPtr<ID3D12InfoQueue1> queue;DWORD cookie=0;if(SUCCEEDED(dx12->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue))))queue->RegisterMessageCallback([](D3D12_MESSAGE_CATEGORY,D3D12_MESSAGE_SEVERITY severity,D3D12_MESSAGE_ID id,LPCSTR text,void*){if(severity<=D3D12_MESSAGE_SEVERITY_WARNING)std::cerr<<"[D3D12 "<<(severity<=D3D12_MESSAGE_SEVERITY_ERROR?"error":"warning")<<" "<<int(id)<<"] "<<text<<std::endl;},D3D12_MESSAGE_CALLBACK_FLAG_NONE,nullptr,&cookie);}
        struct ClothDeviceScope{~ClothDeviceScope(){ClothSolver::SetGpuDevice(nullptr);}} clothDevice;ClothSolver::SetGpuDevice(dx12?dx12->GetDevice():nullptr); // GPU cloth uses this device (D3D12 only)
        physics.SetAdapterLuid(device.Adapter().luid); status.rtSupported=dx12&&dx12->GetRaytracingTier()>=D3D12_RAYTRACING_TIER_1_1;
        if(!backendNote.empty())status.message=backendNote;

        // Swap chain of either backend (D3D11 never uses HDR: HDR output follows RT, which needs D3D12).
        struct SwapChains{std::unique_ptr<D3D12SwapChain> s12;std::unique_ptr<D3D11SwapChain> s11;struct Size{UINT64 Width;UINT Height;};
         Size BackSize()const{if(s12){const auto d=s12->GetCurrentBackBuffer()->GetDesc();return {d.Width,d.Height};}return {s11->Width(),s11->Height()};}
         void Resize(D3D12Device* d,UINT w,UINT h){if(s12)s12->Resize(*d,w,h);else s11->Resize(w,h);}
         void Present(){if(s12)s12->Present();else s11->Present();}void SetVsync(bool v){if(s12)s12->SetVsync(v);else s11->SetVsync(v);}
         bool DisplayHdr(float* peak)const{return s12?s12->DisplayHdr(peak):s11->DisplayHdr(peak);}bool IsHdr()const{return s12?s12->IsHdr():s11->IsHdr();}
         void SetHdr(D3D12Device* d,bool e){if(s12)s12->SetHdr(*d,e);else s11->SetHdr(e);}} swapChain;
        if(dx12)swapChain.s12=std::make_unique<D3D12SwapChain>(*dx12,window.GetNativeHandle(),host.previewOnly);else swapChain.s11=std::make_unique<D3D11SwapChain>(*dx11,window.GetNativeHandle());

        std::unique_ptr<D3D12CommandContext> commandContext12;std::unique_ptr<D3D11Context> context11;
        if(dx12)commandContext12=std::make_unique<D3D12CommandContext>(*dx12);else context11=std::make_unique<D3D11Context>(*dx11);
        GraphicsContext& context=commandContext12?static_cast<GraphicsContext&>(*commandContext12):static_cast<GraphicsContext&>(*context11);
        // GPU game UI layer; frames in flight must finish before it is destroyed.
        auto gameUiOwned=dx12?std::make_unique<GameUiRenderer>(*dx12,commandContext12->Queue()):std::make_unique<GameUiRenderer>(*dx11);GameUiRenderer& gameUi=*gameUiOwned;if(commandContext12)commandContext12->SetFrameOverlay(&gameUi);
        struct OverlayRelease{GraphicsContext& context;D3D12CommandContext* context12;~OverlayRelease(){if(context12)context12->SetFrameOverlay(nullptr);try{context.WaitForGpu();}catch(...){}}} overlayRelease{context,commandContext12.get()};


        context.WaitForGpu();
        Log::Info("GPU fence wait completed.");

        const auto cubeMesh = std::make_shared<Mesh>(device, context,
            std::vector<MeshVertex>(CubeMesh::Vertices.begin(), CubeMesh::Vertices.end()),
            std::vector<std::uint16_t>(CubeMesh::Indices.begin(), CubeMesh::Indices.end()));
        wchar_t executablePath[32768]{};
        const DWORD pathLength = GetModuleFileNameW(nullptr, executablePath, 32768);
        if (pathLength == 0 || pathLength >= 32768)
            throw std::runtime_error("Executable path query failed.");
        const auto checkerPath = std::filesystem::path(executablePath).parent_path()
            / L"Assets" / L"Textures" / L"Checker.png";
        const auto checker = Texture::LoadFromFile(device, context, checkerPath, TextureColorSpace::SRGB);
        Log::Info("Checker.png loaded with sRGB mipmaps and 16x anisotropic filtering.");
        const auto textureDirectory = checkerPath.parent_path();
        const auto normalMap = Texture::LoadFromFile(device, context,
            textureDirectory / L"RippleNormal.png", TextureColorSpace::Linear);
        const auto roughnessMap = Texture::LoadFromFile(device, context,
            textureDirectory / L"Roughness.png", TextureColorSpace::Linear);
        const auto metallicMap = Texture::LoadFromFile(device, context,
            textureDirectory / L"Metallic.png", TextureColorSpace::Linear);
        const auto sphereMesh = SphereMesh::Create(device, context);
        Scene scene;
        SceneObject redCube;
        redCube.mesh = sphereMesh;
        redCube.material.roughness = 0.85f;
        redCube.material.baseColor = { 1.0f, 0.15f, 0.12f, 1.0f };
        redCube.transform.position = { -1.5f, -0.25f, 0.0f };
        const auto redId = scene.Add(redCube);

        SceneObject greenCube;
        greenCube.mesh = sphereMesh;
        greenCube.material.roughness = 0.18f;
        greenCube.material.normalTexture = normalMap;
        greenCube.material.normalStrength = 0.6f;
        greenCube.material.albedoTexture = checker;
        greenCube.material.baseColor = { 0.15f, 1.0f, 0.2f, 1.0f };
        greenCube.transform.position = { 0.0f, 0.0f, 0.0f };
        greenCube.transform.scale = { 0.8f, 1.5f, 0.8f };
        const auto greenId = scene.Add(greenCube);

        SceneObject blueCube;
        blueCube.mesh = sphereMesh;
        blueCube.material.roughness = 0.22f;
        blueCube.material.normalTexture = normalMap;
        blueCube.material.normalStrength = 0.6f;
        blueCube.material.metallic = 1.0f;
        blueCube.material.metallicTexture = metallicMap;
        blueCube.material.baseColor = { 0.15f, 0.35f, 1.0f, 1.0f };
        blueCube.transform.position = { 1.5f, -0.4f, 0.0f };
        blueCube.transform.scale = { 0.7f, 0.7f, 0.7f };
        const auto blueId = scene.Add(blueCube);

        SceneObject floor;
        floor.mesh = cubeMesh;
        floor.material.albedoTexture = checker;
        floor.material.roughness = 0.22f;
        floor.material.metallic = 0.35f;
        floor.material.roughnessTexture = roughnessMap;
        floor.material.uvScale = { 24.0f, 40.0f };
        floor.material.baseColor = { 0.55f, 0.55f, 0.55f, 1.0f };
        floor.transform.position = { 0.0f, -0.8f, 0.0f };
        floor.transform.scale = { 48.0f, 0.1f, 80.0f };
        scene.Add(floor);
        for (int i = 0; i < 4; ++i)
        {
            SceneObject marker;
            marker.mesh = cubeMesh;
            marker.material.baseColor = {0.65f,0.32f,0.12f,1};
            marker.transform.position = {-4.0f,-0.05f,8.0f+i*8.0f};
            marker.transform.scale = {1.5f,1.5f,1.5f};
            scene.Add(marker);
        }
        for (int i = 0; i < 7; ++i)
        {
            SceneObject slat;
            slat.mesh = cubeMesh;
            slat.material.baseColor = {0.25f,0.18f,0.1f,1};
            slat.transform.position = {-3.0f,3.0f,3.0f+i*0.9f};
            slat.transform.scale = {5.0f,0.15f,0.4f};
            scene.Add(slat);
        }
        const auto leafTexture = Texture::LoadFromFile(device, context,
            textureDirectory / L"Leaf.png", TextureColorSpace::SRGB, 0.5f);
        const auto leafMesh = LeafMesh::Create(device, context);
        for (int i = 0; i < 3; ++i)
        {
            SceneObject leaf;
            leaf.mesh = leafMesh;
            leaf.material.albedoTexture = leafTexture;
            leaf.material.alphaMasked = true;
            leaf.material.doubleSided = true;
            leaf.material.alphaCutoff = 0.5f;
            leaf.material.roughness = 0.8f;
            leaf.material.subsurfaceColor = {0.65f,1.0f,0.25f};
            leaf.material.subsurfaceStrength = 0.8f;
            leaf.material.windStrength = 0.12f;
            leaf.material.windPhase = i * 2.1f;
            leaf.transform.position = { (i - 1) * 1.4f, 0.15f, 1.5f };
            leaf.transform.scale = { 1.2f, 1.8f, 1.0f };
            leaf.transform.rotation.y = (i - 1) * 0.7f;
            scene.Add(leaf);
        }
        SceneObject glassSphere;
        glassSphere.mesh = sphereMesh;
        glassSphere.material.glass = true;
        glassSphere.material.baseColor = { 0.85f, 0.97f, 1.0f, 1.0f };
        glassSphere.material.roughness = 0.06f;
        glassSphere.material.indexOfRefraction = 1.5f;
        glassSphere.material.transmission = 0.98f;
        glassSphere.material.thickness = 0.65f;
        glassSphere.castsShadow = false;
        glassSphere.transform.position = { 0.0f, 0.1f, -0.9f };
        glassSphere.transform.scale = { 1.3f, 1.3f, 1.3f };
        scene.Add(glassSphere);
        Log::Info("Glass sphere added: screen-space refraction and Fresnel environment reflection.");

        const auto modelScene = ModelLoader::Load(device, context,
            textureDirectory.parent_path() / L"DemoCube.E999");
        for (const auto& object : modelScene.GetObjects()) scene.Add(object);
        Log::Info("DemoCube.E999 loaded: mesh, material, texture and transform ready.");

        SceneObject glow;
        glow.mesh = sphereMesh;
        glow.material.baseColor = {1.0f, 0.25f, 0.03f, 1.0f};
        glow.material.emissiveColor = {25.0f, 6.0f, 0.5f};
        glow.transform.position = {-1.5f, 0.8f, 0.0f};
        glow.transform.scale = {0.3f, 0.3f, 0.3f};
        glow.castsShadow = false;
        scene.Add(glow);
        Light point;
        point.position = glow.transform.position;
        point.color = {1.0f, 0.55f, 0.18f};
        point.intensity = 12.0f;
        point.range = 5.0f;
        const auto pointLightId = scene.AddLight(point);
        Light flashlight;
        flashlight.type = LightType::Spot;
        flashlight.color = {0.85f, 0.93f, 1.0f};
        flashlight.intensity = 30.0f;
        flashlight.range = 12.0f;
        const auto spotLightId = scene.AddLight(flashlight);

        auto backBufferDescription = swapChain.BackSize();
        mark("scene assets");
        // renderWidth/Height 0 (graphics.resolution = :window) follow the back buffer: the window or editor viewport.
        // graphics.auto_quality (Run only): user = the script's values for the fields the controller lowers,
        // written = what the controller last stored in control (a different value later means the script changed it).
        // Opacity micromap caps mark Ada and newer (RTX 40 / 50); RTX 20 / 30 and other vendors lack them.
        // E999_FORCE_HARDWARE_TIER=0..4 tries another class of PC (Ruby's :auto preset reads the same override).
        // D3D11 because the GPU has no D3D12 feature level 12_0 is the legacy tier; D3D11 forced by E999_GRAPHICS_API keeps the GPU's tier.
        const int hardwareTier=ForcedHardwareTier()>=0?ForcedHardwareTier():HardwareTier({device.Adapter().dedicatedBytes,device.Adapter().uma,dx12&&D3D12Omm::Supported(dx12->GetDevice()),dx12||GraphicsApiForcedD3D11()});
        /* graphics.dlss_model = :auto (3): DLSS 4.5 on Ada or newer (RTX 40 / 50, FP8), DLSS 4 transformer K on RTX 20 / 30. */
        const bool modernGpu=ForcedHardwareTier()>=0?ForcedHardwareTier()==0:dx12&&D3D12Omm::Supported(dx12->GetDevice());
        auto dlssModelFor=[modernGpu](unsigned model)->unsigned{return model==3?(modernGpu?0u:2u):model;};
        Log::Info((std::string("Hardware tier: ")+HardwareTierName(hardwareTier)+" ("+std::to_string(device.Adapter().dedicatedBytes>>20)+" MiB dedicated"+(device.Adapter().uma?", integrated":"")+").").c_str());
        auto previewFrameStart=std::chrono::steady_clock::now();
        AutoQuality autoQuality;AutoQualityFields autoUser,autoWritten;bool autoActive=false,autoDirty=false,autoForce=false;std::uint64_t autoRevision=0;float autoScale=1;
        auto requestedSize=[&control,&autoScale](UINT outputWidth,UINT outputHeight){const bool window=control.renderWidth==0||control.renderHeight==0;
            const UINT w=window?outputWidth:UINT(control.renderWidth),h=window?outputHeight:UINT(control.renderHeight);
            return std::pair<UINT,UINT>{std::clamp(UINT(w*autoScale+.5f),64u,7680u),std::clamp(UINT(h*autoScale+.5f),64u,4320u)};};
        const auto initialSize=requestedSize(UINT(backBufferDescription.Width),backBufferDescription.Height);UINT renderWidth=initialSize.first,renderHeight=initialSize.second;
        // Display scaler of either backend: the render target, upscaling and the editor overlay.
        struct DisplayScalers{std::unique_ptr<D3D12DisplayScaler> d12;std::unique_ptr<D3D11DisplayScaler> d11;
         void Resize(UINT rw,UINT rh,UINT dw,UINT dh){if(d12)d12->Resize(rw,rh,dw,dh);else d11->Resize(rw,rh,dw,dh);}
         void ResizeDisplay(UINT w,UINT h){if(d12)d12->ResizeDisplay(w,h);else d11->ResizeDisplay(w,h);}
         void SetHdr(bool e,float paper){if(d12)d12->SetHdr(e,paper);else d11->SetHdr(e,paper);}bool IsHdr()const{return d12?d12->IsHdr():d11->IsHdr();}
         void SetOverlay(ViewportOverlay o){if(d12)d12->SetOverlay(std::move(o));else d11->SetOverlay(std::move(o));}
         void SetPreserveAspect(bool v){if(d12)d12->preserveAspect=v;else d11->preserveAspect=v;}} display;
        if(dx12)display.d12=std::make_unique<D3D12DisplayScaler>(*dx12);else display.d11=std::make_unique<D3D11DisplayScaler>(*dx11);
        display.Resize(renderWidth,renderHeight,static_cast<UINT>(backBufferDescription.Width),backBufferDescription.Height);
        // Raster renderer behind the API-neutral interface; d3d12Raster() is for the D3D12-only hooks (frame recording, Flow fluids).
        std::unique_ptr<RasterRenderer> pipeline;
        const auto d3d12Raster=[&]()->D3D12Pipeline&{return static_cast<D3D12Pipeline&>(*pipeline);};
        mark("display resources");
        std::unique_ptr<D3D12RtRenderer> rtRenderer;
        // NVIDIA Flow smoke/fire for script emitters (Run only); created on the first emitter.
        std::unique_ptr<FluidSimulation> fluid;bool fluidFailed=false;std::map<std::uint64_t,DirectX::XMFLOAT3> fluidColliderPositions;
        // Smoke obstacles from models / terrain, cached per asset path (files are read once).
        std::map<std::string,std::optional<AssetBounds>> modelBoundsCache;std::map<std::string,std::vector<DirectX::XMFLOAT4X4>> terrainBoxCache;
        auto fluidModelBounds=[&](const std::string& model)->const AssetBounds*{auto found=modelBoundsCache.find(model);if(found==modelBoundsCache.end()){std::optional<AssetBounds> bounds;try{bounds=AssetBounds::Load(host.authoring->assetRoot/std::filesystem::u8path(model));}catch(const std::exception&){}found=modelBoundsCache.emplace(model,bounds).first;}return found->second?&*found->second:nullptr;};
        auto fluidTerrainBoxes=[&](const std::string& model)->const std::vector<DirectX::XMFLOAT4X4>&{
            auto found=terrainBoxCache.find(model);if(found!=terrainBoxCache.end())return found->second;std::vector<DirectX::XMFLOAT4X4> boxes;
            try{const auto terrain=LoadTerrain(host.authoring->assetRoot/std::filesystem::u8path(model));const auto& d=terrain->description;constexpr unsigned cells=8;
             for(unsigned i=0;i<cells;++i)for(unsigned j=0;j<cells;++j){const unsigned r0=i*(terrain->rows-1)/cells,r1=(i+1)*(terrain->rows-1)/cells,c0=j*(terrain->columns-1)/cells,c1=(j+1)*(terrain->columns-1)/cells;
              const unsigned step=std::max(1u,(r1-r0)/64);float top=0;for(unsigned r=r0;r<=r1;r+=step)for(unsigned c=c0;c<=c1;c+=step)top=std::max(top,terrain->Sample(r,c));
              const float x0=-d.sizeX*.5f+r0*terrain->RowSpacing(),x1=-d.sizeX*.5f+r1*terrain->RowSpacing(),z0=-d.sizeZ*.5f+c0*terrain->ColumnSpacing(),z1=-d.sizeZ*.5f+c1*terrain->ColumnSpacing(),bottom=-1.f;
              DirectX::XMFLOAT4X4 box;DirectX::XMStoreFloat4x4(&box,DirectX::XMMatrixScaling(x1-x0,top-bottom,z1-z0)*DirectX::XMMatrixTranslation((x0+x1)*.5f,(top+bottom)*.5f,(z0+z1)*.5f));boxes.push_back(box);}}
            catch(const std::exception&){}
            return terrainBoxCache.emplace(model,std::move(boxes)).first->second;};
        bool rtMode=false,previewRtFailed=false,runRtFailed=false;std::uint64_t previewFailedControl=0,previewFailedScene=0;
        // Drain before scene/pipeline resources are destroyed, including on exceptions.
        struct GpuDrain
        {
            GraphicsContext& context;
            ~GpuDrain() { try { context.WaitForGpu(); } catch (...) {} }
        } gpuDrain{context};
        Scene gallery = CreateGalleryScene(device,context);
        bool galleryMode = true;
        Camera camera;
        SetGalleryCamera(camera);
        // One loading-screen frame: title, a hint line and a bar (fraction < 0 = moving bar).
        // Events keep flowing, so the window never shows as hung.
        const auto loadingBegin=std::chrono::steady_clock::now();
        auto drawLoading=[&](const std::string& title,const std::string& hintText,float fraction){
            window.PollEvents();
            if(window.ShouldClose()||!control.running)return;
            RECT client{};GetClientRect(window.GetNativeHandle(),&client);const UINT w=UINT(client.right),h=UINT(client.bottom);
            const auto back=swapChain.BackSize();if(!w||!h||back.Width!=w||back.Height!=h)return;
            const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-loadingBegin).count();
            std::map<std::string,GameUiNode> nodes;
            GameUiNode panel;panel.kind="panel";panel.rect={-6000,-6000,14000,14000};panel.color={.02f,.02f,.03f,1};nodes["loading0"]=panel;
            GameUiNode text;text.order=1;text.kind="label";text.text=title;text.rect={0,300,1280,44};text.color={0,0,0,0};text.align=1;text.fontSize=28;nodes["loading1"]=text;
            GameUiNode hint=text;hint.order=2;hint.text=hintText;hint.rect={0,348,1280,30};hint.fontSize=17;hint.textColor={.66f,.66f,.7f,1};nodes["loading2"]=hint;
            GameUiNode bar;bar.order=3;bar.kind="progress";bar.rect={440,392,400,6};bar.color={.45f,.62f,1,1};bar.value=fraction>=0?std::min(fraction,1.f):float(std::fmod(seconds,1.6)/1.6);nodes["loading3"]=bar;
            gameUi.Prepare(nodes,w,h,{},{});
            if(commandContext12)commandContext12->RenderOverlay(swapChain.s12->GetCurrentBackBuffer());else gameUi.Composite(swapChain.s11->GetRtv(),swapChain.s11->IsHdr());swapChain.Present();
        };
        // Loading screen while a worker thread compiles RT or raster pipelines (cold driver cache: first launch
        // after a driver or game update). Shown only when the job takes longer than 0.3 s.
        auto waitWithLoadingScreen=[&](auto& job,const char* title){
            const auto begin=std::chrono::steady_clock::now();
            while(job.wait_for(std::chrono::milliseconds(33))!=std::future_status::ready){
                if(window.ShouldClose()||!control.running){window.PollEvents();continue;} // finish the job; the frame loop then quits
                const double waited=std::chrono::duration<double>(std::chrono::steady_clock::now()-begin).count();
                if(waited<.3){window.PollEvents();continue;}
                drawLoading(title,"First launch after a driver or game update ("+std::to_string(int(waited))+" s)",-1);
            }
            return job.get();
        };
        auto initializeRaster=[&]{if(pipeline)return;
        // Raster shaders and pipeline states are built on a worker thread behind the loading screen (the first launch
        // after a driver or engine update compiles every PSO; the window used to sit frozen without a message).
        if(dx11)pipeline=std::make_unique<D3D11Pipeline>(*dx11,renderWidth,renderHeight); // precompiled shaders; one immediate context
        else{auto job=std::async(std::launch::async,[&]()->std::unique_ptr<RasterRenderer>{return std::make_unique<D3D12Pipeline>(*dx12,renderWidth,renderHeight,nullptr,true);});pipeline=waitWithLoadingScreen(job,"Preparing raster shaders...");}
        pipeline->SetExposureEV(-0.3f);
        pipeline->SetSceneLighting(0.25f,0.0f);
        if(!host.authoring && !host.previewOnly) pipeline->CaptureReflectionProbe(device,gallery,{0,2,0},{-8,0,-7},{8,7,9});
        if(!host.authoring && !host.previewOnly) pipeline->CaptureReflectionProbe(device,gallery,{0,2.65f,1},{-8,0,-7},{8,7,9},0);
        if(!host.authoring && !host.previewOnly) pipeline->CaptureReflectionProbe(device,gallery,{-4,1.45f,4},{-8,0,-7},{8,7,9},1);
        if(!host.authoring && !host.previewOnly) pipeline->CaptureReflectionProbe(device,gallery,{4,1.45f,4},{-8,0,-7},{8,7,9},2);
        pipeline->SetFogDensity(0.0008f);
        pipeline->SetFogDistance(6.0f,6.0f);
        pipeline->SetFogColor({0.12f,0.16f,0.2f});
        pipeline->SetVolumetricEnabled(false);
        pipeline->SetLocalVolumetricEnabled(false);
        pipeline->SetSsaoSamples(16);
        pipeline->SetSsrSteps(48);
        pipeline->SetSsrEnabled(false);
        pipeline->SetSsaoEnabled(false);
        pipeline->SetBloomStrength(0.09f);
        pipeline->SetFilmicToneMapping(true);
        pipeline->ConfigureDynamicProbe({0,2.65f,1},{-8,0,-7},{8,7,9},0);
        pipeline->SetLocalReflectionEnabled(!host.authoring&&galleryMode);};
        // A 2D scene draws with the 2D renderer only: the raster pipeline (render targets, PSOs, probes) is created
        // when a 3D scene first needs it and released when the scene becomes 2D.
        if(control.renderer==RendererMode::Raster&&!(host.authoring&&host.authoring->scene2D))initializeRaster();
        mark("reflection probes");
        Scene features=CreateRasterFeatureScene(device,context,gallery);
        bool featureMode=false;
        GamepadInput gamepads; // stops any rumble when Run ends
        AuthoredScene authoredBuilder;if(host.renderDevice&&host.residentAssets)authoredBuilder.SetResident(host.residentAssets);const Scene& authored=authoredBuilder.Get();std::uint64_t failedAuthoredRevision=0,authoredStructure=0;
        // 2D pipeline (V4): a 2D scene draws its sprite and tilemap nodes with the 2D renderer and an orthographic camera
        // (the camera node, the script camera in Run, or the editor's own 2D view in the preview) instead of raster / RT.
        Scene2DBuilder builder2D;std::vector<Sprite2D> sprites2D,occluders2D;Sprite2DFrame frame2D;Camera2D editorCamera2D,camera2D;
        std::unique_ptr<D3D12Renderer2D> renderer2D12;std::unique_ptr<D3D11Renderer2D> renderer2D11;std::string error2D;
        auto is2D=[&]{return host.authoring&&host.authoring->scene2D;};bool applied2D=false,appliedNrd=false;
        // Tile painting stroke (editor preview): press to release paints every cell the cursor crosses into the selected
        // tilemap, saving the file as it changes; the whole stroke reaches the editor as one undo step (control.tileStrokes).
        struct TileStroke2D{bool active=false;std::uint64_t node=0;std::string file,before;std::filesystem::path path;TilemapData map;std::array<float,2> last{};} stroke2D;
        auto finishStroke=[&]{if(!stroke2D.active)return;stroke2D.active=false;auto after=stroke2D.map.Serialize();
            if(after!=stroke2D.before&&control.tileStrokes.size()<256)control.tileStrokes.push_back({stroke2D.file,stroke2D.before,std::move(after)});};
        auto paintTile=[&](float wx,float wy){
            try{
                if(!stroke2D.active){auto* node=hierarchy::WorldTable(host.authoring->objects).Node(host.authoring->selected);
                    if(!node||node->primitive!=10||node->tilemap.empty()||!ProjectDocument::AssetPath(node->tilemap))return;
                    stroke2D.path=host.authoring->assetRoot/std::filesystem::u8path(node->tilemap);
                    std::ifstream in(stroke2D.path,std::ios::binary);if(!in)throw std::runtime_error("Cannot read "+node->tilemap+".");
                    stroke2D.before.assign(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
                    stroke2D.map=TilemapData::Parse(stroke2D.before);stroke2D.node=node->id;stroke2D.file=node->tilemap;stroke2D.active=true;}
                if(!hierarchy::WorldTable(host.authoring->objects).Node(stroke2D.node)){stroke2D.active=false;return;}
                const auto inverse=DirectX::XMMatrixInverse(nullptr,hierarchy::World(host.authoring->objects,stroke2D.node));
                // Cells along the drag since the last frame (quarter-tile steps), so a fast drag leaves no gaps.
                const float dx=wx-stroke2D.last[0],dy=wy-stroke2D.last[1];const int steps=std::clamp(int(std::ceil(std::hypot(dx,dy)*4)),1,4096);bool changed=false;
                for(int s=1;s<=steps;++s){const float t=float(s)/float(steps);DirectX::XMFLOAT3 local;
                    DirectX::XMStoreFloat3(&local,DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(stroke2D.last[0]+dx*t,stroke2D.last[1]+dy*t,0,1),inverse));
                    const int column=int(std::floor(local.x)),row=int(std::floor(-local.y));auto& map=stroke2D.map;
                    if(column>=0&&row>=0&&unsigned(column)<map.columns&&unsigned(row)<map.rows&&map.tiles[std::size_t(row)*map.columns+column]!=control.tilePaint){map.tiles[std::size_t(row)*map.columns+column]=control.tilePaint;changed=true;}}
                stroke2D.last={wx,wy};
                if(changed){auto temporary=stroke2D.path;temporary+=L".tmp";{std::ofstream out(temporary,std::ios::binary);out<<stroke2D.map.Serialize();if(!out)throw std::runtime_error("Cannot write the tilemap.");}
                    if(!MoveFileExW(temporary.c_str(),stroke2D.path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot save the tilemap.");}
            }catch(const std::exception& error){stroke2D.active=false;status.message=std::string("Tile painting: ")+error.what();}};
        if(host.authoring) { camera.LookAt({6,4,-7},{0,1,0}); }
        float probeTimer=0;
        float angle = 0.0f;

        if(host.authoring) window.pick=[&](int x,int y) {
            RECT rect{};GetClientRect(window.GetNativeHandle(),&rect);float vw=float(rect.right),vh=float(rect.bottom),fw=vw,fh=vh;
            if(control.preserveAspect){float factor=std::min(vw/renderWidth,vh/renderHeight);fw=renderWidth*factor;fh=renderHeight*factor;}
            float u=(x-(vw-fw)*.5f)/fw,v=(y-(vh-fh)*.5f)/fh;if(u<0||u>1||v<0||v>1)return;
            if(is2D()){float wx=0,wy=0;camera2D.ScreenToWorld(float(renderWidth)/renderHeight,u,v,wx,wy);
                // Tile painting (editor): the press starts a stroke; the frame loop paints while the button is held.
                if(host.previewOnly&&control.tilePaint>=-1){stroke2D.last={wx,wy};paintTile(wx,wy);return;}
                host.authoring->selected=builder2D.Pick(wx,wy);return;}
            using namespace DirectX;auto matrix=camera.GetViewProjection(float(renderWidth)/renderHeight);auto inverse=XMMatrixInverse(nullptr,XMLoadFloat4x4(&matrix));auto eye=XMLoadFloat3(&camera.GetPosition());auto farPoint=XMVector3TransformCoord(XMVectorSet(u*2-1,1-v*2,1,1),inverse);auto direction=XMVector3Normalize(farPoint-eye);std::uint64_t selected=0;
            selected=authoredBuilder.Pick(eye,direction);
            host.authoring->selected=selected;
        };
        if(host.previewOnly)window.wheel=[&](float steps){if(is2D()){editorCamera2D.halfHeight=std::clamp(editorCamera2D.halfHeight*std::pow(.85f,steps),.05f,100000.f);return;}if(!control.gameCamera)camera.Move(steps,0,0,1.f);};
        else{
            // Game UI text fields and scroll lists (Ruby ui.text_input / ui.scroll_list).
            window.wheel=[&](float steps){control.mouseWheel=std::clamp(control.mouseWheel+steps,-100.f,100.f);};
            window.composition=[&](const std::wstring& text){std::string utf8;if(!text.empty()){const int n=WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);utf8.resize(size_t(std::max(n,0)));if(n>0)WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),utf8.data(),n,nullptr,nullptr);}control.textComposition=utf8.substr(0,256);};
window.character=[&,high=wchar_t(0)](wchar_t unit)mutable{
                if(control.textInput.size()>=1024)return;
                if(unit>=0xD800&&unit<0xDC00){high=unit;return;}
                char32_t code=unit;if(unit>=0xDC00&&unit<0xE000){if(!high)return;code=0x10000+((char32_t(high)-0xD800)<<10)+(unit-0xDC00);}high=0;
                if(code<0x20&&code!=0x08&&code!=0x0D)return;if(code==0x7F)return;
                auto& out=control.textInput;
                if(code<0x80)out+=char(code);
                else if(code<0x800){out+=char(0xC0|(code>>6));out+=char(0x80|(code&0x3F));}
                else if(code<0x10000){out+=char(0xE0|(code>>12));out+=char(0x80|((code>>6)&0x3F));out+=char(0x80|(code&0x3F));}
                else{out+=char(0xF0|(code>>18));out+=char(0x80|((code>>12)&0x3F));out+=char(0x80|((code>>6)&0x3F));out+=char(0x80|(code&0x3F));}
            };
        }
        // Project environment panorama (graphics.*.hdri_map), loaded once per path for both renderers.
        std::shared_ptr<HdrImage> hdriImage;std::string hdriPath,hdriFailed;
        auto projectHdri=[&]()->std::shared_ptr<HdrImage>{
            if(control.hdriMap.empty()||!host.authoring)return {};
            if(control.hdriMap==hdriPath)return hdriImage;if(control.hdriMap==hdriFailed)return {};
            try{hdriImage=std::make_shared<HdrImage>(HdrImage::Load(host.authoring->assetRoot/std::filesystem::u8path(control.hdriMap)));hdriPath=control.hdriMap;return hdriImage;}
            catch(const std::exception& error){hdriFailed=control.hdriMap;hdriImage.reset();hdriPath.clear();status.message="HDRI "+control.hdriMap+" unavailable: "+error.what();return {};}
        };
        // Raster sky (graphics.raster.sky + time of day) or HDRI as the IBL / background panorama and
        // the sun direction / colour. Rebuilt (~0.1 s on the CPU) at most twice a second while it animates.
        /* Sky clock (graphics.day_length minutes per game day, 0 = still): time_of_day runs on from the value the script set,
           and every 24 game hours the day of the year (season, moon phase) moves on. */
        auto skyClockStart=std::chrono::steady_clock::now();float skyClockTime=-1,skyClockLength=-1,skyClockDay=-1;auto rtSkyTime=std::chrono::steady_clock::now();
        auto skySettings=[&]{AtmosphereSettings sky;sky.enabled=control.rtSky;sky.azimuth=control.rtSunAzimuth;sky.latitude=control.rtLatitude;sky.sunIntensity=control.rtSunIntensity;sky.haze=control.rtSkyHaze;sky.sunSize=control.rtSunSize;sky.clouds=control.rtClouds;sky.moon=control.rtMoon;sky.stars=control.rtStars;
            if(skyClockTime!=control.rtTimeOfDay||skyClockLength!=control.rtDayLength||skyClockDay!=control.rtDayOfYear){skyClockTime=control.rtTimeOfDay;skyClockLength=control.rtDayLength;skyClockDay=control.rtDayOfYear;skyClockStart=std::chrono::steady_clock::now();}
            double hours=control.rtTimeOfDay,day=control.rtDayOfYear;
            if(control.rtDayLength>0){hours+=(host.cinemaWrite?status.simulationSeconds:std::chrono::duration<double>(std::chrono::steady_clock::now()-skyClockStart).count())/(control.rtDayLength*60.)*24.;hours=std::round(hours*60)/60;/* whole game minutes */const double days=std::floor(hours/24);hours-=days*24;day=std::fmod(day-1+days,365.)+1;}
            sky.timeOfDay=float(std::clamp(hours,0.,24.));sky.dayOfYear=float(day);return sky;};
        float rasterNightEv=0; // night eye adaptation for the fixed raster exposure (RT does it in its meter)
        /* Weather: graphics.rain / snow fall at once; the ground gets wet in ~25 s and dries in ~3 min, snow settles in ~1 min
           and melts in ~4 min (graphics.wetness / snow_cover >= 0 set the surface directly). The streak light follows the sky. */
        WeatherState weather;float weatherWet=-1,weatherSnow=-1;
        /* Storm lightning (graphics.lightning 0..1): strikes at random, every ~28 s at 0.05 down to ~5 s at 1. A strike is two or
           three flickers over ~0.4 s; about one in four is a flash inside the clouds without a visible bolt. */
        struct{double next=-1,start=-1e9;float azimuth=0,seed=0,strength=0;int pulses=2;bool bolt=true;std::uint32_t random=0x9E3779B9u;
            float Next(){random=random*1664525u+1013904223u;return float(random>>8)/16777216.f;}}strike;DirectX::XMFLOAT3 weatherSkyLight{.25f,.25f,.27f};
        const auto weatherStart=std::chrono::steady_clock::now();auto weatherClock=weatherStart;
        auto skyLightOf=[](const AtmosphereState& state){const auto& lut=state.lut;if(lut.empty())return DirectX::XMFLOAT3{.25f,.25f,.27f};
            const auto& top=lut[lut.size()-AtmosphereState::LutWidth/2];const auto& side=lut[size_t(AtmosphereState::LutHeight/2+4)*AtmosphereState::LutWidth];
            return DirectX::XMFLOAT3{(top.x+side.x)*1.2f+state.sunIrradiance.x*.05f,(top.y+side.y)*1.2f+state.sunIrradiance.y*.05f,(top.z+side.z)*1.2f+state.sunIrradiance.z*.05f};};
        auto updateWeather=[&](bool rt){const auto now=std::chrono::steady_clock::now();const float dt=host.cinemaWrite?float(host.cinemaStep):std::clamp(std::chrono::duration<float>(now-weatherClock).count(),0.f,.25f);weatherClock=now;
            const float wetTarget=control.rtWetness>=0?control.rtWetness:control.rtRain,snowTarget=control.rtSnowCover>=0?control.rtSnowCover:control.rtSnow;
            if(weatherWet<0){weatherWet=wetTarget;weatherSnow=snowTarget;}
            else{weatherWet+=std::clamp(wetTarget-weatherWet,-dt/180,dt/25);weatherSnow+=std::clamp(snowTarget-weatherSnow,-dt/240,dt/60);}
            if(control.rtWetness>=0)weatherWet=control.rtWetness;if(control.rtSnowCover>=0)weatherSnow=control.rtSnowCover;
            weather.wetness=std::clamp(weatherWet,0.f,1.f);weather.snowCover=std::clamp(weatherSnow,0.f,1.f);weather.rain=control.rtRain;weather.snow=control.rtSnow;weather.puddles=control.rtPuddles;
            weather.time=float(std::fmod((host.cinemaWrite?status.simulationSeconds:std::chrono::duration<double>(now-weatherStart).count()),3600.));
            weather.light=control.rtSky?(rt&&rtRenderer?skyLightOf(rtRenderer->GetAtmosphere()):weatherSkyLight):DirectX::XMFLOAT3{.25f,.25f,.27f};
            if(!rt){const float k=std::max(1.f,control.environment);weather.light={weather.light.x*k,weather.light.y*k,weather.light.z*k};} // raster scales its sky light by graphics.raster.environment
            {const double t=(host.cinemaWrite?status.simulationSeconds:std::chrono::duration<double>(now-weatherStart).count());const float amount=std::clamp(control.rtLightning,0.f,1.f);weather.lightning={0,0,0,0};
             if(amount<=0)strike.next=-1;
             else{const double mean=28.0+(5.0-28.0)*amount;if(strike.next<0)strike.next=t+mean*(.15+.35*strike.Next());
              if(t>=strike.next){strike.start=t;strike.azimuth=strike.Next()*6.2831853f;strike.seed=strike.Next()*97;strike.strength=.45f+.55f*strike.Next();strike.pulses=strike.Next()<.5f?2:3;strike.bolt=strike.Next()<.75f;strike.next=t+mean*(.35+1.3*strike.Next());}
              const float age=float(t-strike.start);float envelope=0;const float at[3]{0,.09f,.23f},peak[3]{1,.7f,.85f};
              for(int i=0;i<strike.pulses;++i)if(age>=at[i])envelope=std::max(envelope,peak[i]*std::exp(-(age-at[i])/.05f));
              if(age<.6f)envelope=std::max(envelope,.12f*(1-age/.6f)); // faint afterglow between flickers
              weather.lightning={strike.azimuth,strike.seed,strike.bolt?envelope:0.f,envelope*strike.strength};}}
            if(rt&&rtRenderer)rtRenderer->SetWeather(weather);if(!rt&&pipeline)pipeline->SetWeather(weather);};
        std::string rasterSkyKey;const RasterRenderer* rasterSkyPipeline=nullptr;auto rasterSkyTime=std::chrono::steady_clock::now()-std::chrono::seconds(10);
        auto updateRasterSky=[&]{
            std::ostringstream key;key<<control.rtSky<<'|'<<control.hdri<<'|'<<control.hdriMap<<'|'<<control.hdriIntensity<<'|'<<control.hdriRotation;
            if(control.rtSky){const auto now=skySettings();key<<'|'<<now.timeOfDay<<'|'<<now.dayOfYear<<'|'<<now.moon<<'|'<<now.stars<<'|'<<control.rtSunAzimuth<<'|'<<control.rtLatitude<<'|'<<control.rtSkyHaze<<'|'<<control.rtClouds;}
            if(pipeline.get()!=rasterSkyPipeline){rasterSkyPipeline=pipeline.get();rasterSkyKey=!control.rtSky&&(!control.hdri||control.hdriMap.empty())?key.str():std::string();} // a new pipeline starts with the built-in sky
            if(key.str()==rasterSkyKey)return;const auto now=std::chrono::steady_clock::now();if(control.rtSky&&rasterSkyKey.rfind("1|",0)==0&&now-rasterSkyTime<std::chrono::milliseconds(500))return;
            rasterSkyKey=key.str();rasterSkyTime=now;context.WaitForGpu();
            const DirectX::XMFLOAT3 defaultSun{-0.3713907f,0.7427814f,-0.5570860f};
            if(control.rtSky){
                AtmosphereSettings sky=skySettings();{const AtmosphereSettings defaults;sky.enabled=true;sky.sunIntensity=defaults.sunIntensity;sky.sunSize=defaults.sunSize;}
                const auto state=ComputeAtmosphere(sky);const auto image=AtmosphereEquirect(state,state.night>0?1024:512,sky.clouds);pipeline->SetEnvironmentImage(device,&image);
                // Sun colour relative to the same sky's overhead sun: 1 at noon, red at sunset, 0 at night.
                AtmosphereSettings zenith=sky;zenith.latitude=0;zenith.timeOfDay=12;zenith.dayOfYear=125;zenith.clouds=0;const auto reference=ComputeAtmosphere(zenith).sunIrradiance;const float scale=1/std::max(1e-6f,(reference.x+reference.y+reference.z)/3);
                pipeline->SetSun(state.sunDirection,{state.sunIrradiance.x*scale,state.sunIrradiance.y*scale,state.sunIrradiance.z*scale});pipeline->SetNightSky(state.night*state.stars,state.starAngle);weatherSkyLight=skyLightOf(state);rasterNightEv=1.8f*state.night;
            }else{
                std::shared_ptr<HdrImage> source=control.hdri?projectHdri():nullptr;
                if(source){const auto image=TransformHdri(*source,control.hdriIntensity,control.hdriRotation);pipeline->SetEnvironmentImage(device,&image);}else pipeline->SetEnvironmentImage(device,nullptr);
                pipeline->SetSun(defaultSun,{1,1,1});pipeline->SetNightSky(0,0);rasterNightEv=0;
            }
        };
        // Baked lighting (graphics.raster.baked_lighting): Lighting/<scene>.e999light under the project,
        // reloaded when the file changes; the editor bakes it on request a few probes per frame.
        std::unique_ptr<D3D12LightBaker> baker;std::filesystem::path bakedFile;std::filesystem::file_time_type bakedTime{},bakedFailed{};
        auto bakedPath=[&]{auto name=std::filesystem::u8path(host.authoring->sceneName.empty()?std::string("Scene"):host.authoring->sceneName).filename();name.replace_extension(".e999light");return host.authoring->assetRoot/"Lighting"/name;};
        // A bake whose grid (probe centres plus the one-cell margin the shader accepts) misses part of the current
        // scene lit that part with the open sky (2026-12-05: Zero Day hall half washed out; the bake covered z -6.7..-0.4
        // of a hall reaching past z 1). Checked once per loaded bake after every model has loaded.
        BakedLighting bakedGrid; // bounds and probe counts of the loaded bake (no probe data)
        bool coverageChecked=true;
        auto checkBakedCoverage=[&]{
            if(coverageChecked||!pipeline->HasBakedLighting()||authoredBuilder.PendingModels())return;coverageChecked=true;
            DirectX::XMFLOAT3 lo,hi;try{D3D12LightBaker::SceneBounds(authored,lo,hi);}catch(const std::exception&){return;}
            if(!BakeCoversScene(bakedGrid,lo,hi)){status.bakedLightingStale=true;
                status.message="Baked lighting "+bakedFile.filename().u8string()+" does not cover the whole scene (baked before the scene moved or grew).";}};
        auto updateBakedLighting=[&]{
            if(!host.authoring||!pipeline)return;
            auto disable=[&]{if(pipeline->HasBakedLighting()){context.WaitForGpu();pipeline->SetBakedLighting(device,nullptr);}};
            if(!control.bakedLighting){disable();return;}
            const auto file=bakedPath();std::error_code missing;const auto time=std::filesystem::last_write_time(file,missing);
            if(missing){disable();status.bakedLightingStale=false;return;}
            if((pipeline->HasBakedLighting()&&file==bakedFile&&time==bakedTime)||time==bakedFailed){checkBakedCoverage();return;}
            try{auto lighting=BakedLighting::Load(file);RepairBuriedProbes(lighting);/* bakes made before the median buried test */context.WaitForGpu();pipeline->SetBakedLighting(device,&lighting);bakedFile=file;bakedTime=time;
                bakedGrid.minimum=lighting.minimum;bakedGrid.maximum=lighting.maximum;bakedGrid.nx=lighting.nx;bakedGrid.ny=lighting.ny;bakedGrid.nz=lighting.nz;coverageChecked=false;status.bakedLightingStale=false;checkBakedCoverage();}
            catch(const std::exception& error){bakedFailed=time;status.message="Baked lighting "+file.filename().u8string()+" unavailable: "+error.what();}
        };
        auto stepLightBake=[&]{
            // A bake taken while models or textures still stream would bake untextured (white) walls: wait.
            if(control.bakeLighting&&!baker&&(authoredBuilder.PendingModels()||authoredBuilder.PendingTextures())){
                status.bakeProgress=0;status.message="Light baking starts when the scene's textures finish loading.";return;}
            if(control.bakeLighting){control.bakeLighting=false;
                if(!host.authoring)status.message="Light baking needs a project scene.";
                else if(!status.rtSupported)status.message="Light baking needs a DXR 1.1 GPU (the result works on any GPU).";
                else try{D3D12LightBaker::Settings settings;settings.spacing=std::clamp(control.bakeSpacing,.25f,16.f);
                    if(control.rtSky){settings.sky=skySettings();settings.sky.enabled=true;}
                    else{settings.hdri=projectHdri();settings.hdriIntensity=control.hdriIntensity;settings.hdriRotation=control.hdriRotation;}
                    baker=std::make_unique<D3D12LightBaker>(*dx12,*commandContext12,authored,settings);status.message="Baking lighting...";}
                catch(const std::exception& error){baker.reset();status.message=std::string("Light baking failed: ")+error.what();}}
            if(!baker){status.bakeProgress=-1;return;}
            // 12 ms a frame keeps the viewport usable (~35 FPS on Zero Day) while it bakes.
            try{if(baker->Step(*commandContext12,12)){const auto file=bakedPath();baker->Result().Save(file);const auto& r=baker->Result();
                    status.message="Baked lighting saved: Lighting/"+file.filename().u8string()+" ("+std::to_string(r.nx)+"x"+std::to_string(r.ny)+"x"+std::to_string(r.nz)+" probes)";baker.reset();bakedTime={};bakedFailed={};status.bakeProgress=1;return;}
                status.bakeProgress=baker->Progress();}
            catch(const std::exception& error){baker.reset();status.bakeProgress=-1;status.message=std::string("Light baking failed: ")+error.what();}
        };
        mark("ready");
        m_Running = true;

        Time::Update();

        const float clearColor[4] = { 0.08f, 0.18f, 0.35f, 1.0f };
        double d3d11RecordMilliseconds=0;

        // E999_FRAME_PROFILE=1: average CPU milliseconds per main-loop section, printed every 2 s.
        struct FrameProfile{bool on=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"E999_FRAME_PROFILE",v,4)>0&&v[0]!=L'0';}();std::array<double,10> sum{};unsigned frames=0;std::chrono::steady_clock::time_point last=std::chrono::steady_clock::now(),start=last;
         void Mark(int i){if(!on)return;const auto now=std::chrono::steady_clock::now();sum[size_t(i)]+=std::chrono::duration<double,std::milli>(now-last).count();last=now;}
         double gpu=0,commands=0;std::array<double,12> passes{};unsigned gpuFrames=0;
         void End(const EngineStatus& s){if(!on)return;++frames;if(s.gpuTimingValid){gpu+=s.gpuMilliseconds;for(size_t i=0;i<passes.size();++i)passes[i]+=s.gpuPassMilliseconds[i];++gpuFrames;}const auto now=std::chrono::steady_clock::now();if(now-start<std::chrono::seconds(2))return;static const char* names[10]={"events","script","physics","scene","settings","animation","prepare","record","present","status"};
          std::cout<<"[frame profile] "<<frames<<" frames:";for(size_t i=0;i<sum.size();++i)std::cout<<' '<<names[i]<<' '<<sum[i]/frames;std::cout<<" ms (record: commands "<<commands/frames<<" ms, the rest waits for a free frame slot)";
          // GPU total and per pass (RT: timestamps between passes) when the renderer measured them.
          if(gpuFrames){std::cout<<" | gpu "<<gpu/gpuFrames<<" ms, passes";for(double p:passes)std::cout<<' '<<p/gpuFrames;}std::cout<<'\n';sum={};frames=0;gpu=0;commands=0;passes={};gpuFrames=0;start=now;}} profile;
        std::shared_ptr<Texture> cinemaScreen;
        std::filesystem::path cinemaScreenPath;
        while (m_Running)
        {
            Input::BeginFrame();

            window.PollEvents();profile.Mark(0);
            if(!host.escapeQuits && Input::IsKeyPressed(VK_ESCAPE) && host.escape) host.escape();
            status.paused=control.paused;
            bool dlssFrameBegun=false;if(dlss()&&!host.previewOnly&&control.renderer==RendererMode::RayTracing){dlss()->Begin(unsigned(status.frames));dlssFrameBegun=true;}
            if(host.update) host.update(status);
            profile.Mark(1);

            if (!control.running || window.ShouldClose() || (host.escapeQuits && Input::IsKeyDown(VK_ESCAPE)))
            {
                Quit();
                break;
            }

            Time::Update();

            if (IsIconic(host.viewportParent?GetAncestor(host.viewportParent,GA_ROOT):window.GetNativeHandle()))
            {
                if(pipeline)pipeline->ResetTaaHistory();
                Sleep(16);
                continue;
            }

            RECT client{};
            if (!GetClientRect(window.GetNativeHandle(), &client))
                throw std::runtime_error("Window size query failed.");
            const UINT width = static_cast<UINT>(client.right - client.left);
            const UINT height = static_cast<UINT>(client.bottom - client.top);
            if (!width || !height) { Sleep(16); continue; }
            if (backBufferDescription.Width != width || backBufferDescription.Height != height)
            {
                context.WaitForGpu();
                swapChain.Resize(dx12, width, height);
                display.ResizeDisplay(width,height);
                backBufferDescription = swapChain.BackSize();
                Log::Info("Window and render targets resized.");
            }

            if(host.authoring&&!host.previewOnly){const auto physicsStart=std::chrono::steady_clock::now();physics.Step(*host.authoring,host.cinemaWrite?host.cinemaStep:control.paused?(control.step?1.0/60:0):std::clamp(Time::DeltaTime(),0.0,.1));status.physicsMilliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-physicsStart).count();}status.physicsGpu=physics.UsesGpu();status.physicsActors=physics.ActorCount();{const auto stats=physics.Statistics();status.physicsContacts=stats.contacts;status.physicsJoints=stats.joints;status.clothParticles=stats.clothParticles;status.clothGpuParticles=stats.clothGpuParticles;}
            profile.Mark(2);
            bool authoredDirty=false,authoredRebuilt=false; // rebuilt: meshes/textures changed (RT Prepare); dirty also covers moves
            if(host.authoring&&failedAuthoredRevision!=host.authoring->revision){try{authoredDirty=authoredBuilder.Update(device,context,*host.authoring,cubeMesh,sphereMesh);authoredRebuilt=authoredDirty&&authoredBuilder.LastUpdateRebuilt();if(authoredStructure!=host.authoring->structure){/* Play starts textured: wait for the first scene's streamed textures. Editing keeps streaming. */if(profile.on&&authoredStructure==0)std::cout<<"[load] scene built "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-loadingBegin).count()<<" s, textures pending "<<authoredBuilder.PendingTextures()<<"\n"<<std::flush;if(!host.previewOnly&&authoredStructure==0&&authoredBuilder.FlushTextures(device,context,[&](std::size_t done,std::size_t total){drawLoading("Loading textures...",std::to_string(done)+" / "+std::to_string(total),total?float(done)/float(total):-1.f);}))authoredDirty=authoredRebuilt=true;if(pipeline)pipeline->ResetTaaHistory();if(profile.on&&authoredStructure==0)std::cout<<"[load] textures flushed "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-loadingBegin).count()<<" s\n"<<std::flush;authoredStructure=host.authoring->structure;}}catch(const std::exception& error){if(!host.previewOnly)throw;failedAuthoredRevision=host.authoring->revision;status.message=std::string("Asset error: ")+error.what();}}
            profile.Mark(3);
            if(control.focusSelection&&host.authoring){DirectX::XMFLOAT3 center;float radius=0;if(authoredBuilder.Bounds(host.authoring->selected,center,radius)){const auto forward=camera.GetForward();float distance=radius*3.f+1;camera.LookAt({center.x-forward.x*distance,center.y-forward.y*distance,center.z-forward.z*distance},center);if(pipeline)pipeline->ResetTaaHistory();}control.focusSelection=false;}
            if(host.authoring&&!host.previewOnly&&rtMode&&authored.GetObjects().empty())throw std::runtime_error("Standalone RT scene has no traceable geometry. Stop Run and add a mesh.");
            // V4 tier ladder (user decision 2026-12-14: PT is NVIDIA only). On an NVIDIA RTX GPU PT runs with DLSS Ray
            // Reconstruction when it is available, otherwise (RR off, DLSS off, every RR model failed) with NRD for indirect
            // light and the DI denoiser for direct light (shadows stay sharp). Other DXR 1.1 GPUs (and GeForce GTX, DXR on
            // shader cores, or NRD switched off) run the hybrid raster tier. E999_PT_WITHOUT_RR=1 forces PT on any GPU (development).
            static const bool ptWithoutRr=[]{const char* v=std::getenv("E999_PT_WITHOUT_RR");return v&&*v=='1';}();
            const bool rrReady=dlss()&&dlss()->RayReconstructionSupported()&&!dlss()->RayReconstructionBroken()&&control.rtRayReconstruction&&control.dlssQuality>0;
            const bool nvidiaRtx=device.Adapter().vendorId==0x10DE&&device.Adapter().name.find("GTX")==std::string::npos;
            const bool ptReady=ptWithoutRr||rrReady||nvidiaRtx;
            // PT without RR always runs NRD (indirect) + the DI denoiser (direct): the plain filter left it noisy. An RR failure
            // during Run switches NRD on in place.
            const bool nrdWanted=!host.cinemaWrite&&(control.rtNrd||!rrReady);
            const bool rrFallback=control.renderer==RendererMode::RayTracing&&status.rtSupported&&!ptReady;
            {const bool wanted=control.autoQuality,preview=host.previewOnly;const bool rtPath=control.renderer==RendererMode::RayTracing&&status.rtSupported&&!runRtFailed&&ptReady;
             // DLSS SR is the resolution lever when it can run (hair reconstruction needs DLSS off).
             const bool dlssLever=!preview&&dlss()&&dlss()->SuperResolutionSupported()&&!(control.rtHairReconstruction&&control.rtNativeHair);
             if(wanted&&!autoActive){autoActive=true;autoUser=autoWritten=AutoQualityFields::From(control);autoRevision=control.revision;
              // The hardware tier picks the starting level (integrated graphics start low); measurement moves it from there.
              autoQuality.Reset(preview?PreviewStartLevel(hardwareTier):StartLevel(hardwareTier,rtPath,dlssLever));autoDirty=true;}
             // The editor preview only scales its resolution; it never rewrites the scene's graphics settings.
             if(wanted&&!preview&&control.revision!=autoRevision){autoUser.Merge(control,autoWritten);autoRevision=control.revision;autoDirty=true;}
             if(wanted&&autoDirty){float scale=PreviewScale(autoQuality.Level());if(!preview){const auto next=ReduceQuality(autoUser,autoQuality.Level(),rtPath,dlssLever,scale);next.To(control);autoWritten=next;}autoScale=scale;autoDirty=false;autoForce=true;}
             if(!wanted&&autoActive){if(!preview){autoUser.Merge(control,autoWritten);autoUser.To(control);}autoActive=false;autoScale=1;autoForce=true;}
             status.autoQualityLevel=autoActive?unsigned(autoQuality.Level()):0;status.renderScale=autoScale;status.hardwareTier=unsigned(hardwareTier);}
            const auto requested=requestedSize(width,height);const UINT requestedWidth=requested.first,requestedHeight=requested.second;
            if(renderWidth!=requestedWidth||renderHeight!=requestedHeight) {
                context.WaitForGpu(); display.Resize(requestedWidth,requestedHeight,width,height);
                if(rtMode) rtRenderer->Resize(requestedWidth,requestedHeight);else if(pipeline)pipeline->Resize(requestedWidth,requestedHeight);
                renderWidth=requestedWidth;renderHeight=requestedHeight;
            }
            display.SetPreserveAspect(control.preserveAspect);
            bool previewReady=status.rtSupported&&galleryMode;
            // The editor RT preview takes any scene Run can trace (it was capped at 256 render parts, so a single
            // imported level such as Sponza, 405 parts, silently fell back to the basic raster preview).
            const char* previewBlockReason=nullptr;
            if(host.authoring){const auto& parts=authored.GetObjects();if(parts.empty())previewBlockReason="the scene has no mesh";else if(parts.size()>RT_MAX_OBJECTS)previewBlockReason="the scene has more render parts than RT supports";
             else for(auto& part:parts)if(part.material.windStrength!=0){previewBlockReason="wind-animated objects are only ray traced in Run";break;}
             previewReady=previewReady&&!previewBlockReason;}
            const auto sceneRevision=host.authoring?host.authoring->revision:0;
            const bool previewBlocked=previewRtFailed&&previewFailedControl==control.revision&&previewFailedScene==sceneRevision;
            // A GPU without DXR 1.1 runs the game on the raster renderer instead of failing to start.
            const bool desiredRt=control.renderer==RendererMode::RayTracing&&status.rtSupported&&!runRtFailed&&ptReady&&!(host.authoring&&host.authoring->scene2D)&&(!host.previewOnly||(previewReady&&!previewBlocked));
            if(host.previewOnly&&control.renderer==RendererMode::RayTracing&&!previewReady)status.message=std::string("RT preview unavailable (")+(previewBlockReason?previewBlockReason:status.rtSupported?"this preview scene":"no DXR 1.1 GPU")+"); basic editing preview active. Run still uses RT.";
            if(!host.previewOnly&&control.renderer==RendererMode::RayTracing&&!status.rtSupported)status.message="This GPU does not support DXR 1.1 ray tracing; running with the raster renderer.";
            const bool now2D=is2D();
            if(applied!=control.revision||desiredRt!=rtMode||autoForce||now2D!=applied2D||(desiredRt&&nrdWanted!=appliedNrd))
            {
                autoForce=false;
                if(now2D!=applied2D){applied2D=now2D;if(now2D&&pipeline){context.WaitForGpu();if(fluid)d3d12Raster().SetFluidPass({});pipeline.reset();Log::Info("2D scene: raster renderer released.");}}
                if(selected!=control.scene)
                {
                    context.WaitForGpu();
                    selected=control.scene;
                    galleryMode=selected!=PreviewScene::Materials;
                    featureMode=selected==PreviewScene::Features;
                    if(pipeline)pipeline->SetLocalReflectionEnabled(galleryMode);
                    camera=Camera(); if(galleryMode) SetGalleryCamera(camera);
                    if(pipeline)pipeline->ResetTaaHistory();
                }
                const bool requestedRt=desiredRt;
                if(requestedRt!=rtMode || (rtMode&&(rtRenderer->OmmEnabled()!=control.rtOmm||(control.rtOmm&&rtRenderer->OmmLevel()!=control.rtOmmLevel))) || (rtMode && rtRenderer->Source()!=(host.authoring?&authored:featureMode?&features:&gallery)))
                {
                    context.WaitForGpu();
                    if(requestedRt && !galleryMode)throw std::runtime_error("Standalone RT requires a supported gallery or authored scene.");
                    if(requestedRt)
                    {
                        pipeline.reset();
                        try {
                            if(!rtRenderer||rtRenderer->OmmEnabled()!=control.rtOmm||(control.rtOmm&&rtRenderer->OmmLevel()!=control.rtOmmLevel)){
                                // OMM is fixed at renderer creation; an unsupported OMM keeps RT running without it.
                                // Created on a worker thread with the enabled options' pipelines warmed, behind a loading screen.
                                rtRenderer.reset();
                                std::vector<std::wstring> warm;
                                if(control.rtReStirPt)warm.insert(warm.end(),{L"PureRtPtInitial.cso",L"PureRtPtTemporal.cso",L"PureRtPtSpatial.cso",L"PureRtPtFinal.cso"});
                                if(control.rtNrc)warm.insert(warm.end(),{L"PureRtNrcUpdate.cso",L"PureRtNrcQuery.cso",L"PureRtNrcComposite.cso"});
                                if(control.rtSharc)warm.insert(warm.end(),{L"PureRtSharcClear.cso",L"PureRtSharcUpdate.cso",L"PureRtSharcResolve.cso",L"PureRtSharcQuery.cso"});
                                if(control.rtNtc)warm.push_back(L"PureRtNtc.cso");
                                struct Created{std::unique_ptr<D3D12RtRenderer> renderer;std::string ommError;};
                                auto job=std::async(std::launch::async,[dx12,omm=control.rtOmm,level=control.rtOmmLevel,fallback=!host.previewOnly&&control.rtOmm,warm]{
                                    Created created;
                                    try{created.renderer=std::make_unique<D3D12RtRenderer>(*dx12,omm,level);}
                                    catch(const std::exception& error){if(!fallback)throw;created.ommError=error.what();created.renderer=std::make_unique<D3D12RtRenderer>(*dx12,false,level);}
                                    created.renderer->WarmPipelines(warm);return created;});
                                auto created=waitWithLoadingScreen(job,"Preparing ray tracing shaders...");
                                rtRenderer=std::move(created.renderer);
                                if(!created.ommError.empty()){control.rtOmm=false;status.message="OMM unavailable and disabled: "+created.ommError;}
                            }
                            // Huge levels build thousands of BLAS here (Zero Day: 3 s): say so instead of a frozen frame.
                            if(host.authoring&&authored.GetObjects().size()>=1000)drawLoading("Building the ray tracing scene...",std::to_string(authored.GetObjects().size())+" objects",-1);
                            rtRenderer->Prepare(*dx12,*commandContext12,host.authoring?authored:featureMode?features:gallery);
                            rtRenderer->Resize(renderWidth,renderHeight); rtMode=true;
                            previewRtFailed=false;status.message=host.previewOnly?"RT preview active (game simulation stopped).":"Standalone RT active: no raster passes.";
                        } catch(const std::exception& error) {
                            if(!host.previewOnly){rtRenderer.reset();rtMode=false;runRtFailed=true;initializeRaster();pipeline->Resize(renderWidth,renderHeight);status.message=std::string("Standalone RT initialization failed; running with the raster renderer: ")+error.what();}
                            else{
                            previewRtFailed=true;previewFailedControl=control.revision;previewFailedScene=sceneRevision;rtRenderer.reset();rtMode=false;initializeRaster();pipeline->Resize(renderWidth,renderHeight);status.message=std::string("RT preview unavailable: ")+error.what();}
                        }
                    }
                    else {
                        if(dlss()){dlss()->DisableGeneration();dlss()->FreeSuperResolution();}rtRenderer.reset();rtMode=false;if(!host.previewOnly&&!now2D)control.renderer=RendererMode::Raster;
                        if(!now2D){initializeRaster();pipeline->Resize(renderWidth,renderHeight);pipeline->ResetTaaHistory();}
                        status.message=requestedRt?"RT requires a static gallery scene.":rrFallback?"Path tracing needs an NVIDIA RTX GPU (or DLSS Ray Reconstruction): hybrid raster active (ray traced shadows, AO and reflections).":"Raster active.";
                    }
                }
                if(rtMode&&rtRenderer)try {
                    // During Run a hardware-dependent SDK path that fails (unsupported GPU/driver or an
                    // invalid combination) is switched off for this session instead of ending the game.
                    // The editor preview keeps its existing fallback to the raster preview.
                    auto optional=[&](const char* name,bool& enabled,const std::function<void()>& apply){try{apply();}catch(const std::exception& error){if(host.previewOnly||!enabled)throw;context.WaitForGpu();enabled=false;apply();status.message=std::string(name)+" unavailable and disabled: "+error.what();}};
                    if(!control.rtNrc)rtRenderer->SetNrcEnabled(*commandContext12,false);if(!control.rtSharc)rtRenderer->SetSharcEnabled(*commandContext12,false,control.rtSharcScale);if(!control.rtHairReconstruction||!control.rtNativeHair)rtRenderer->SetHairReconstruction(*commandContext12,false);try{rtRenderer->SetDlssOptions(*dx12,*commandContext12,control.dlssQuality,dlssModelFor(control.dlssModel),host.previewOnly?1:control.frameMultiplier,control.rtRayReconstruction);}catch(const std::exception& error){if(host.previewOnly||(!control.dlssQuality&&control.frameMultiplier<=1&&!control.rtRayReconstruction))throw;context.WaitForGpu();control.dlssQuality=0;control.frameMultiplier=1;control.rtRayReconstruction=false;rtRenderer->SetDlssOptions(*dx12,*commandContext12,0,dlssModelFor(control.dlssModel),1,false);status.message=std::string("DLSS unavailable and disabled: ")+error.what();}rtRenderer->SetReStirEnabled(*dx12,*commandContext12,control.rtReStirDi);rtRenderer->SetReStirGiEnabled(*commandContext12,control.rtReStirGi);rtRenderer->SetNrdEnabled(*commandContext12,nrdWanted);appliedNrd=nrdWanted;rtRenderer->SetReGirEnabled(*commandContext12,control.rtReGir);if(!control.rtSkinRandomWalk)rtRenderer->SetSkinRandomWalk(false,control.rtSkinMeanFreePath,control.rtSkinAnisotropy,control.rtSkinSteps);optional("ReSTIR PT",control.rtReStirPt,[&]{rtRenderer->SetReStirPtEnabled(*commandContext12,control.rtReStirPt);});optional("SHaRC",control.rtSharc,[&]{rtRenderer->SetSharcEnabled(*commandContext12,control.rtSharc,control.rtSharcScale);});optional("SER",control.rtSer,[&]{rtRenderer->SetSerEnabled(*commandContext12,control.rtSer);});optional("NRC",control.rtNrc,[&]{rtRenderer->SetNrcEnabled(*commandContext12,control.rtNrc,control.rtNrcBounds,control.rtNrcThreshold,control.rtNrcIterations,control.rtNrcLearningRate);});rtRenderer->SetMegaGeometryError(std::clamp(control.rtMegaGeometryError,0.f,16.f));optional("Mega Geometry",control.rtMegaGeometry,[&]{rtRenderer->SetMegaGeometryEnabled(*commandContext12,control.rtMegaGeometry);});{const bool neuralReady=dx12->NeuralPreview();if(control.rtNeuralShading&&!neuralReady&&!host.previewOnly)status.message=host.renderDevice?"RTX Neural Shading starts with the game (GameLauncher / Engine.exe); the editor keeps its device.":"RTX Neural Shading unavailable: "+dx12->NeuralMessage();optional("Neural Shading",control.rtNeuralShading,[&]{rtRenderer->SetNeuralShading(*commandContext12,control.rtNeuralShading&&neuralReady);});}rtRenderer->SetAdvancedGlass(control.rtAdvancedGlass,control.rtGlassDispersion);rtRenderer->SetAdvancedVolume(control.rtAdvancedVolume,control.rtVolumeHeightFalloff,control.rtVolumeNoise,control.rtVolumeAnisotropy,control.rtVolumeBounces);rtRenderer->SetDepthOfField(control.rtDof,control.rtFocusDistance,control.rtLensRadius);rtRenderer->SetCinema(*commandContext12,control.rtCinema);rtRenderer->SetMotionBlur(*commandContext12,control.rtMotionBlur,control.rtShutterFraction);rtRenderer->SetWindEnabled(control.wind);rtRenderer->SetAccumulationEnabled(control.rtAccumulation); rtRenderer->SetExposureEV(control.rtExposure);rtRenderer->SetAutoExposure(control.rtAutoExposure,control.rtAutoExposureSpeed);rtRenderer->SetColorGrading(control.rtColorGrading,control.rtSaturation,control.rtContrast,control.rtTemperature);rtRenderer->SetLocalExposure(control.rtLocalExposure,control.rtLocalExposureStrength);{rtRenderer->SetAtmosphere(*commandContext12,skySettings());rtSkyTime=std::chrono::steady_clock::now();}rtRenderer->SetHdri(*commandContext12,projectHdri(),control.hdriIntensity,control.hdriRotation);rtRenderer->SetBloom(control.bloom,control.bloomStrength);rtRenderer->SetFog(control.fog,control.fogDensity,control.fogStart);rtRenderer->SetCharacterEnabled(control.rtCharacter);optional("Native hair",control.rtNativeHair,[&]{rtRenderer->SetNativeHairEnabled(*commandContext12,control.rtNativeHair);});optional("Hair reconstruction",control.rtHairReconstruction,[&]{rtRenderer->SetHairReconstruction(*commandContext12,control.rtHairReconstruction);});optional("NTC",control.rtNtc,[&]{rtRenderer->SetNtcEnabled(*commandContext12,control.rtNtc);});rtRenderer->SetTextureFilter(control.rtTextureFilter);rtRenderer->SetCtfEnabled(control.rtCtf);rtRenderer->SetSkinRandomWalk(control.rtSkinRandomWalk,control.rtSkinMeanFreePath,control.rtSkinAnisotropy,control.rtSkinSteps);rtRenderer->SetGiPtTemporalEnabled(control.rtGiPtTemporal);rtRenderer->SetGiMotionSpatialEnabled(control.rtGiMotionSpatial);rtRenderer->SetPathOptions(control.rtGi,control.rtBounces,control.rtDenoise); }catch(const std::exception& error){
                    // A game whose RT settings this GPU cannot run continues with the raster renderer.
                    context.WaitForGpu();if(dlss()){dlss()->DisableGeneration();dlss()->FreeSuperResolution();}rtRenderer.reset();rtMode=false;
                    if(host.previewOnly){previewRtFailed=true;previewFailedControl=control.revision;previewFailedScene=sceneRevision;initializeRaster();status.message=std::string("RT preview unavailable: ")+error.what();}
                    else{runRtFailed=true;initializeRaster();pipeline->Resize(renderWidth,renderHeight);status.message=std::string("RT settings unsupported on this GPU; running with the raster renderer: ")+error.what();}}
                status.renderer=rtMode?RendererMode::RayTracing:RendererMode::Raster;
                swapChain.SetVsync(!host.previewOnly&&control.vsync);
            // HDR (C-5): scRGB swap chain + FP16 display/RT output while RT runs on an HDR monitor.
            {float peak=0;status.hdrSupported=swapChain.DisplayHdr(&peak);const bool wanted=rtMode&&rtRenderer&&control.rtHdr&&status.hdrSupported;const float paper=std::clamp(control.rtHdrPaperWhite,80.f,500.f),limit=std::clamp(std::max(control.rtHdrPeak,paper),400.f,10000.f);
             if(wanted!=swapChain.IsHdr()||wanted!=display.IsHdr()||(rtRenderer&&wanted!=rtRenderer->IsHdr())){context.WaitForGpu();
              try{Log::Info(wanted?"HDR output: switching to scRGB.":"HDR output: switching to SDR.");swapChain.SetHdr(dx12,wanted);display.SetHdr(wanted,paper/80);if(rtRenderer)rtRenderer->SetHdr(wanted,paper,limit);}
              catch(const std::exception& error){context.WaitForGpu();swapChain.SetHdr(dx12,false);display.SetHdr(false,paper/80);if(rtRenderer)rtRenderer->SetHdr(false,paper,limit);status.message=std::string("HDR output unavailable: ")+error.what();}}
             if(rtRenderer)rtRenderer->SetHdr(rtRenderer->IsHdr(),paper,limit);display.SetHdr(display.IsHdr(),paper/80);gameUi.SetPaperWhiteScale(paper/80);status.hdrActive=swapChain.IsHdr();}
                if(!rtMode&&!now2D){initializeRaster();
                pipeline->SetBloomEnabled(control.bloom); pipeline->SetBloomStrength(control.bloomStrength);
                // graphics.raster.gtao = true turns ambient occlusion on by itself (GTAO); ssao = true alone gives the
                // older SSAO kernel. Before 2026-12-05 GTAO only picked the kernel and AO stayed off with the standard
                // ssao:false / gtao:true, so raster had no AO at all.
                /* Raster filters (graphics.raster.color_grading and friends). */pipeline->SetColorGrade(control.rasterGrading?control.rasterTemperature:0.f,control.rasterGrading?control.rasterTint:0.f,control.rasterGrading?control.rasterSaturation:1.f,control.rasterGrading?control.rasterContrast:1.f);pipeline->SetFilters(control.vignette,control.rasterGrain,control.chromaticAberration,control.sharpen);pipeline->SetSsaoEnabled(control.ao||control.gtao); pipeline->SetGtaoEnabled(control.gtao);
                pipeline->SetSsaoSamples(control.aoSamples); pipeline->SetSsaoDebug(control.aoDebug);
                pipeline->SetSsrEnabled(control.ssr); pipeline->SetSsrSteps(control.ssrSteps);
                pipeline->SetTaaEnabled(control.taa); pipeline->SetMotionDebug(control.motionDebug);
                pipeline->SetFogEnabled(control.fog); pipeline->SetHalfFog(control.halfFog);
                pipeline->SetFogDensity(control.fogDensity); pipeline->SetFogDistance(control.fogStart,6.f);
                pipeline->SetVolumetricEnabled(control.sunScattering); pipeline->SetLocalVolumetricEnabled(control.localScattering);
                pipeline->SetDynamicProbeEnabled(control.dynamicProbe); pipeline->SetDynamicProbeFrameBudget(3.4f);
                pipeline->SetHdriEnabled(control.hdri||control.rtSky);
                pipeline->SetExposureEV(control.exposure); pipeline->SetAutoExposureEnabled(control.autoExposure); pipeline->SetFilmicToneMapping(control.filmic);
                pipeline->SetSceneLighting(control.environment,control.sun);
                pipeline->SetDecalsEnabled(control.decals); pipeline->SetOrderIndependentTransparency(control.transparency);
                pipeline->SetLodEnabled(control.lod); pipeline->SetOcclusionCulling(control.culling);
                pipeline->SetWindEnabled(control.wind); pipeline->SetSubsurfaceEnabled(control.transmission);
                 // Hybrid tier (graphics.raster.hybrid): rays replace the opaque shadow casters, the AO kernel (1 m) and the SSR march.
                 pipeline->SetHybrid(control.rasterHybrid&&HybridPart("shadows"),control.rasterHybrid&&HybridPart("ao")?1.f:0.f,control.rasterHybrid&&HybridPart("reflections"),control.rasterHybrid&&HybridPart("gi"));
                 pipeline->SetScreenGi(HybridPart("ssgi")); // screen-space GI with GTAO (D3D12 raster)
                 pipeline->SetProbeGridEnabled(HybridPart("probes")); // reflection probe grid around the camera
                if(host.previewOnly&&!control.fullPreview){
                    pipeline->SetBloomEnabled(false);pipeline->SetSsaoEnabled(false);pipeline->SetGtaoEnabled(false);pipeline->SetSsaoDebug(false);
                    pipeline->SetSsrEnabled(false);pipeline->SetTaaEnabled(false);pipeline->SetMotionDebug(false);pipeline->SetFogEnabled(false);
                    pipeline->SetVolumetricEnabled(false);pipeline->SetLocalVolumetricEnabled(false);pipeline->SetDynamicProbeEnabled(false);pipeline->SetLocalReflectionEnabled(false);pipeline->SetProbeGridEnabled(false);
                    pipeline->SetAutoExposureEnabled(false);pipeline->SetWindEnabled(false);pipeline->SetSubsurfaceEnabled(false);
                }
                pipeline->SetGpuProfiling(control.gpuProfiling||profile.on); pipeline->SetAutoTiming(autoActive); pipeline->SetCascadeDebug(control.cascadeDebug);
                }
                for(const auto id:{greenId,blueId}) scene.ObjectAt(id).material.normalStrength=control.normalMaps?control.normalStrength:0.f;
                scene.LightAt(pointLightId).enabled=control.pointLight;
                scene.LightAt(spotLightId).enabled=control.flashlight;
                scene.LightAt(pointLightId).castsShadow=control.localShadows;
                scene.LightAt(spotLightId).castsShadow=control.localShadows;
                applied=control.revision; status.appliedRevision=applied;
            }
            if(control.resetCamera) { camera=Camera(); if(host.authoring) camera.LookAt({6,4,-7},{0,1,0});else if(galleryMode) SetGalleryCamera(camera); control.resetCamera=false; if(pipeline)pipeline->ResetTaaHistory(); }
            profile.Mark(4);
            const float deltaTime = host.cinemaWrite ? float(host.cinemaStep) : control.paused ? (control.step ? 1.f/60 : 0.f) : std::clamp(static_cast<float>(Time::DeltaTime()), 0.0f, 0.1f);
            control.step=false; status.simulationSeconds+=deltaTime;if(host.authoring)authoredBuilder.AdvanceAnimations(*host.authoring,host.previewOnly?std::clamp(Time::DeltaTime(),0.0,.1):deltaTime,host.previewOnly?nullptr:&physics);
            if(host.authoring)authoredBuilder.Update(device,context,*host.authoring,cubeMesh,sphereMesh);
            profile.Mark(5);
            if(pipeline){pipeline->SetExposureDeltaTime(deltaTime);pipeline->AdvanceWind(deltaTime);}if(rtRenderer)rtRenderer->AdvanceWind(deltaTime);
            if(host.authoring&&!control.cameraScriptOwned){const AuthoringObject* chosen=nullptr;for(auto& node:host.authoring->objects)if(node.primitive==6&&node.enabled&&(host.previewOnly?node.id==control.viewCamera:node.primaryCamera)){chosen=&node;break;}if(chosen){auto world=hierarchy::World(host.authoring->objects,chosen->id);DirectX::XMFLOAT4X4 matrix;DirectX::XMStoreFloat4x4(&matrix,world);DirectX::XMFLOAT3 forward;DirectX::XMStoreFloat3(&forward,DirectX::XMVector3Normalize(DirectX::XMVector3TransformNormal(DirectX::XMVectorSet(0,0,1,0),world)));DirectX::XMFLOAT3 up;DirectX::XMStoreFloat3(&up,DirectX::XMVector3Normalize(DirectX::XMVector3TransformNormal(DirectX::XMVectorSet(0,1,0,0),world)));camera.LookDirection({matrix._41,matrix._42,matrix._43},forward,up);control.gameCamera=true;float fov=control.gameFov>0?control.gameFov:chosen->cameraFov;if(camera.GetFov()!=fov){camera.SetFov(fov);if(pipeline)pipeline->ResetTaaHistory();}}else control.gameCamera=false;}if(control.gameFov>0&&camera.GetFov()!=control.gameFov){camera.SetFov(control.gameFov);if(pipeline)pipeline->ResetTaaHistory();}
            if(host.authoring&&!host.previewOnly&&control.gameFov==0)for(auto& node:host.authoring->objects)if(node.primitive==6&&node.primaryCamera&&node.enabled){if(camera.GetFov()!=node.cameraFov){camera.SetFov(node.cameraFov);if(pipeline)pipeline->ResetTaaHistory();}break;}
            const float cameraDelta=host.cinemaWrite?deltaTime:std::clamp(static_cast<float>(Time::DeltaTime()),0.f,.1f);
            // Background validation never takes focus; Input only records messages sent to this window.
            const bool inputFocus=GetFocus()==window.GetNativeHandle()||BackgroundMode();
            if(!control.gameCamera&&inputFocus) {
                if(host.previewOnly&&Input::IsKeyDown(VK_MBUTTON)){auto up=camera.GetUp();auto forward=camera.GetForward();using namespace DirectX;XMFLOAT3 right;XMStoreFloat3(&right,XMVector3Normalize(XMVector3Cross(XMLoadFloat3(&up),XMLoadFloat3(&forward))));auto position=camera.GetPosition();float factor=.01f;position.x+=(-right.x*Input::MouseDeltaX()+up.x*Input::MouseDeltaY())*factor;position.y+=(-right.y*Input::MouseDeltaX()+up.y*Input::MouseDeltaY())*factor;position.z+=(-right.z*Input::MouseDeltaX()+up.z*Input::MouseDeltaY())*factor;camera.LookDirection(position,forward,up);}
                const bool looking=Input::IsKeyDown(VK_RBUTTON);
                if(looking) camera.Rotate(static_cast<float>(Input::MouseDeltaX()),static_cast<float>(Input::MouseDeltaY()));
                // Editor scenes fly like Unity: WASD / QE only while the right button (or, in the editor, V) is held, so
                // W / E / R stay free for the gizmo tools. Without an authoring scene (gallery, benchmarks) the keys always fly.
                if(looking||(host.previewOnly&&Input::IsKeyDown('V'))||!host.authoring){
                    const float forward=float(Input::IsKeyDown('W'))-float(Input::IsKeyDown('S'));
                    const float right=float(Input::IsKeyDown('D'))-float(Input::IsKeyDown('A'));
                    const float up=float(Input::IsKeyDown('E'))-float(Input::IsKeyDown('Q'));
                    camera.Move(forward,right,up,cameraDelta*(Input::IsKeyDown(VK_SHIFT)?8.f:2.5f));
                }
            }
            camera.Rotate(control.yaw,control.pitch);
            camera.Move(control.forward,control.right,control.up,1.f);
            control.forward=control.right=control.up=control.yaw=control.pitch=0.f;
            if(control.cameraRequested){if(control.cameraCollision)control.cameraEye=physics.ResolveCamera(control.cameraTarget,control.cameraEye,control.cameraRadius,control.cameraIgnore);camera.LookAt({control.cameraEye[0],control.cameraEye[1],control.cameraEye[2]},{control.cameraTarget[0],control.cameraTarget[1],control.cameraTarget[2]});control.cameraRequested=false;}
             /* camera.shake: smooth noise offsets of the script camera pose that fade out over the remaining time; the pose is
                re-applied without the offset when it ends. */
             {static auto shakeClock=std::chrono::steady_clock::now();const auto shakeNow=std::chrono::steady_clock::now();const float shakeDt=host.cinemaWrite?deltaTime:std::clamp(std::chrono::duration<float>(shakeNow-shakeClock).count(),0.f,.1f);shakeClock=shakeNow;static float shakeTime=0;static bool shaking=false;
              auto& s=control.cameraShake;if(s[2]>0&&control.gameCamera){shakeTime+=shakeDt;s[2]=std::max(0.f,s[2]-shakeDt);const float fade=std::min(1.f,s[2]*2)*s[0],w=6.2831853f*s[1]*shakeTime;
               const float ox=(std::sin(w)*.6f+std::sin(w*2.31f+1.7f)*.4f)*fade,oy=(std::sin(w*1.13f+.4f)*.6f+std::sin(w*2.77f+2.9f)*.4f)*fade,oz=(std::sin(w*.93f+2.2f)*.6f+std::sin(w*2.03f+.3f)*.4f)*fade*.5f;
               camera.LookAt({control.cameraEye[0]+ox,control.cameraEye[1]+oy,control.cameraEye[2]+oz},{control.cameraTarget[0]+ox*.3f,control.cameraTarget[1]+oy*.3f,control.cameraTarget[2]+oz*.3f});shaking=true;}
              else if(shaking){shaking=false;s={};if(control.gameCamera)camera.LookAt({control.cameraEye[0],control.cameraEye[1],control.cameraEye[2]},{control.cameraTarget[0],control.cameraTarget[1],control.cameraTarget[2]});}}
             {static float lastFocus=0;if(rtRenderer&&(control.gameFocus>0||lastFocus>0))rtRenderer->SetDepthOfField(control.rtDof,control.gameFocus>0?control.gameFocus:control.rtFocusDistance,control.rtLensRadius);lastFocus=control.gameFocus;} // camera.focus overrides graphics.rt.focus_distance
            for(int key=0;key<256;++key){control.inputDown[key]=inputFocus&&Input::IsKeyDown(key);control.inputPressed[key]=inputFocus&&Input::IsKeyPressed(key);}
            // Clicks on visible UI nodes go to the UI (buttons raise ui.clicked?), not to the game.
            {POINT cursor{};GetCursorPos(&cursor);ScreenToClient(window.GetNativeHandle(),&cursor);const bool inside=inputFocus&&cursor.x>=0&&cursor.y>=0&&UINT(cursor.x)<width&&UINT(cursor.y)<height;
             control.cursorCanvas=inside?GameUiRenderer::CanvasPoint(float(cursor.x),float(cursor.y),width,height):std::array<float,2>{-1,-1};
             /* world ray under the cursor for mouse picking (cloth.grab_mouse) */control.cursorRayValid=false;if(inside&&width&&height){const auto viewProjection=camera.GetViewProjection(float(width)/float(height));const auto inverse=DirectX::XMMatrixInverse(nullptr,DirectX::XMLoadFloat4x4(&viewProjection));const float x=(float(cursor.x)+.5f)/float(width)*2-1,y=1-(float(cursor.y)+.5f)/float(height)*2;const auto nearPoint=DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(x,y,0,1),inverse),farPoint=DirectX::XMVector3TransformCoord(DirectX::XMVectorSet(x,y,1,1),inverse);DirectX::XMFLOAT3 origin,direction;DirectX::XMStoreFloat3(&origin,nearPoint);DirectX::XMStoreFloat3(&direction,DirectX::XMVector3Normalize(DirectX::XMVectorSubtract(farPoint,nearPoint)));control.cursorRay={origin.x,origin.y,origin.z,direction.x,direction.y,direction.z};control.cursorRayValid=std::isfinite(direction.x)&&std::isfinite(direction.y)&&std::isfinite(direction.z);}}
            if(inputFocus&&!host.previewOnly&&control.inputPressed[VK_LBUTTON]){POINT cursor{};GetCursorPos(&cursor);ScreenToClient(window.GetNativeHandle(),&cursor);const auto hit=gameUi.HitTest(float(cursor.x),float(cursor.y));if(hit.consumed){control.inputPressed[VK_LBUTTON]=control.inputDown[VK_LBUTTON]=false;if(!hit.button.empty()&&control.uiClicks.size()<128)control.uiClicks.push_back(hit.button);}}control.mouseX=inputFocus?float(Input::MouseDeltaX()):0;control.mouseY=inputFocus?float(Input::MouseDeltaY()):0;
            gamepads.Poll(control.gamepads,inputFocus);for(unsigned pad=0;pad<GamepadInput::MaxPads;++pad)gamepads.Rumble(pad,inputFocus?control.rumble[pad][0]:0.f,inputFocus?control.rumble[pad][1]:0.f);
            // 2D camera: the preview views through a chosen camera node or pans (right / middle drag) and zooms (wheel) its
            // own view; Run uses the primary camera node, moved by the script camera (look_at / follow) and camera.size.
            // The 3D camera is put at the 2D view (z -10, looking along +Z) so gizmos, audio and cursor rays line up.
            const bool mode2D=is2D();
            if(mode2D){const float aspect=float(renderWidth)/float(renderHeight);Camera2D chosen=editorCamera2D;
             if(host.previewOnly){if(!(control.viewCamera&&Scene2DBuilder::SceneCamera(*host.authoring,control.viewCamera,chosen))&&inputFocus&&(Input::IsKeyDown(VK_RBUTTON)||Input::IsKeyDown(VK_MBUTTON))){const float perPixel=2*editorCamera2D.halfHeight/float(std::max(height,1u));editorCamera2D.x-=float(Input::MouseDeltaX())*perPixel;editorCamera2D.y+=float(Input::MouseDeltaY())*perPixel;chosen=editorCamera2D;}}
             else{const auto shake=camera.GetPosition();const bool found=Scene2DBuilder::SceneCamera(*host.authoring,0,chosen);if(control.cameraScriptOwned&&control.gameCamera){chosen.x=control.cameraTarget[0];chosen.y=control.cameraTarget[1];if(control.cameraShake[2]>0){chosen.x+=shake.x-control.cameraEye[0];chosen.y+=shake.y-control.cameraEye[1];}}else if(!found)chosen=editorCamera2D;if(control.orthoSize>0)chosen.halfHeight=control.orthoSize;}
             camera2D=chosen;camera.LookDirection({camera2D.x,camera2D.y,-10},{0,0,1},{-std::sin(camera2D.rotation),std::cos(camera2D.rotation),0});
             POINT cursor{};GetCursorPos(&cursor);ScreenToClient(window.GetNativeHandle(),&cursor);if(width&&height){float wx=0,wy=0;camera2D.ScreenToWorld(aspect,(float(cursor.x)+.5f)/float(width),(float(cursor.y)+.5f)/float(height),wx,wy);control.cursorRay={wx,wy,-100,0,0,1};control.cursorRayValid=control.cursorRayValid&&std::isfinite(wx)&&std::isfinite(wy);}}
            if(stroke2D.active){
                if(host.previewOnly&&mode2D&&control.tilePaint>=-1&&Input::IsKeyDown(VK_LBUTTON)&&width&&height){
                    POINT cursor{};GetCursorPos(&cursor);ScreenToClient(window.GetNativeHandle(),&cursor);float fw=float(width),fh=float(height);
                    if(control.preserveAspect){const float factor=std::min(float(width)/renderWidth,float(height)/renderHeight);fw=renderWidth*factor;fh=renderHeight*factor;}
                    float wx=0,wy=0;camera2D.ScreenToWorld(float(renderWidth)/renderHeight,(float(cursor.x)-(float(width)-fw)*.5f)/fw,(float(cursor.y)-(float(height)-fh)*.5f)/fh,wx,wy);
                    if(std::isfinite(wx)&&std::isfinite(wy))paintTile(wx,wy);}
                else finishStroke();}
            const auto facing = camera.GetForward();
            const float horizontal = std::max(.001f,std::sqrt(facing.x*facing.x+facing.z*facing.z));
            const auto eye = camera.GetPosition();
            scene.LightAt(spotLightId).position = {eye.x + 0.35f*facing.z/horizontal,
                eye.y-0.2f, eye.z-0.35f*facing.x/horizontal};
            scene.LightAt(spotLightId).direction = facing;
            const auto viewProjection = mode2D ? camera2D.ViewProjection(static_cast<float>(renderWidth) / static_cast<float>(renderHeight)) : camera.GetViewProjection(
                static_cast<float>(renderWidth) / static_cast<float>(renderHeight));
            angle += deltaTime * 0.6f;
            scene.ObjectAt(redId).transform.rotation.y = angle;
            scene.ObjectAt(greenId).transform.rotation.y = -angle * 0.7f;
            scene.ObjectAt(blueId).transform.rotation.y = angle * 1.3f;
            {
                // Fluids: Run only, while the active profile enables them; emitters come from scripts.
                const bool wantFluid=dx12&&host.authoring&&!host.previewOnly&&control.fluid&&!fluidFailed&&(fluid||!host.authoring->fluidEmitters.empty());
                if(!wantFluid&&fluid){context.WaitForGpu();if(pipeline)d3d12Raster().SetFluidPass({});if(rtRenderer){rtRenderer->SetFluidPass({});rtRenderer->SetFluidPrepass({});rtRenderer->SetFluidVolume(nullptr,nullptr,control.fluidCellSize);}fluid.reset();}
                if(wantFluid&&!fluid){
                    try{std::string reason;if(!FluidSimulation::Available(&reason))throw std::runtime_error(reason);fluid=std::make_unique<FluidSimulation>(dx12->GetDevice(),commandContext12->Queue());}
                    catch(const std::exception& error){fluidFailed=true;status.message=std::string("NVIDIA Flow fluids unavailable and disabled: ")+error.what();}
                }
                if(fluid){
                    fluid->SetEmitters(host.authoring->fluidEmitters);fluid->SetCellSize(std::clamp(control.fluidCellSize,FluidSimulation::MinCellSize,FluidSimulation::MaxCellSize));fluid->SetEmissionScale(control.fluidEmission);
                    // Scene cubes/spheres with a physics body are obstacles (velocity from the last frame).
                    {std::vector<FluidCollider> colliders;hierarchy::WorldTable worlds(host.authoring->objects);std::map<std::uint64_t,DirectX::XMFLOAT3> positions;
                     for(auto& node:host.authoring->objects){if(!node.enabled)continue;if(colliders.size()>=FluidCollider::MaxColliders)break;
                      const bool model=node.primitive==2&&ProjectDocument::AssetPath(node.model);
                      // Terrain always collides (static heightfield in physics): 8x8 boxes up to each cell's highest sample.
                      if(model&&IsTerrainFile(std::filesystem::u8path(node.model))){for(size_t k=0;k<fluidTerrainBoxes(node.model).size()&&colliders.size()<FluidCollider::MaxColliders;++k){FluidCollider c;c.id=(std::uint64_t(1)<<63)|(node.id<<8)|k;
                        DirectX::XMStoreFloat4x4(&c.world,DirectX::XMLoadFloat4x4(&fluidTerrainBoxes(node.model)[k])*worlds.World(node.id));colliders.push_back(c);}continue;}
                      if(node.body==BodyType::None||(node.primitive!=0&&node.primitive!=1&&!model))continue;
                      // Bodied models collide as their bounding box.
                      DirectX::XMMATRIX local=DirectX::XMMatrixIdentity();if(model){const auto* bounds=fluidModelBounds(node.model);if(!bounds)continue;local=DirectX::XMMatrixScaling(std::max(2*bounds->extent[0],.01f),std::max(2*bounds->extent[1],.01f),std::max(2*bounds->extent[2],.01f))*DirectX::XMMatrixTranslation(bounds->center[0],bounds->center[1],bounds->center[2]);}
                      FluidCollider c;c.id=node.id;c.sphere=node.primitive==1;DirectX::XMStoreFloat4x4(&c.world,local*worlds.World(node.id));const DirectX::XMFLOAT3 position{c.world._41,c.world._42,c.world._43};
                      auto previous=fluidColliderPositions.find(node.id);if(previous!=fluidColliderPositions.end()&&deltaTime>0)c.velocity={(position.x-previous->second.x)/deltaTime,(position.y-previous->second.y)/deltaTime,(position.z-previous->second.z)/deltaTime};
                      for(float& v:c.velocity)v=std::clamp(v,-1000.f,1000.f);positions[node.id]=position;colliders.push_back(c);}
                     fluidColliderPositions=std::move(positions);fluid->SetColliders(colliders);}
                    if(host.authoring->fluidReset){fluid->Reset();host.authoring->fluidReset=false;}
                    const float aspect=static_cast<float>(renderWidth)/static_cast<float>(renderHeight);
                    fluid->SetFrame(camera.GetView(),camera.GetProjection(aspect),deltaTime);
                    FluidPass pass=[simulation=fluid.get()](ID3D12GraphicsCommandList* list,const FluidPassTarget& target){simulation->Record(list,target);};
                    // Raster composites Flow's ray march; RT path-traces the resampled volume (shadows, fire light).
                    if(pipeline)d3d12Raster().SetFluidPass(rtMode?FluidPass{}:pass);
                    if(rtRenderer){rtRenderer->SetFluidPass({});rtRenderer->SetFluidPrepass([simulation=fluid.get()](ID3D12GraphicsCommandList* list){simulation->RecordVolume(list);});rtRenderer->SetFluidVolume(fluid->VolumeTexture(),fluid->VolumeBounds(),fluid->CellSize(),fluid->EmissionScale());}
                }
                status.fluidEmitters=fluid?fluid->EmitterCount():0;status.fluidBlocks=fluid?fluid->ActiveBlocks():0;status.fluidColliders=fluid?fluid->ColliderCount():0;
            }
            if(!mode2D){updateWeather(rtMode);/* RT sky clock: a running day re-lights the RT sky twice a second. */if(rtMode&&rtRenderer&&control.rtSky&&control.rtDayLength>0&&(host.cinemaWrite||std::chrono::steady_clock::now()-rtSkyTime>std::chrono::milliseconds(500))){rtRenderer->SetAtmosphere(*commandContext12,skySettings());rtSkyTime=std::chrono::steady_clock::now();}if(!rtMode&&pipeline){updateRasterSky();updateBakedLighting();if(!control.autoExposure)pipeline->SetExposureEV((pipeline->HasBakedLighting()?control.bakedExposure:control.exposure)+rasterNightEv);}stepLightBake();}status.bakedLightingActive=!mode2D&&!rtMode&&pipeline&&pipeline->HasBakedLighting();
            const Scene& activeScene=host.authoring?authored:featureMode?features:galleryMode?gallery:scene;
            if (featureMode) features.LightAt(0).position.x=-3+std::sin(angle)*2;
            probeTimer+=deltaTime;
            if (!mode2D && !rtMode && pipeline->IsDynamicProbeEnabled() && probeTimer>=1.f/40)
            {
                probeTimer=0; pipeline->UpdateDynamicProbe(device,activeScene,true);
            }
            if (!mode2D && !rtMode && pipeline) pipeline->UpdateProbeGrid(device,activeScene,eye);
            if(host.previewOnly&&host.overlay){auto snapshot=status;snapshot.width=width;snapshot.height=height;snapshot.renderWidth=renderWidth;snapshot.renderHeight=renderHeight;snapshot.preserveAspect=control.preserveAspect;snapshot.cameraPosition={eye.x,eye.y,eye.z};snapshot.cameraForward={facing.x,facing.y,facing.z};auto up=camera.GetUp();snapshot.cameraUp={up.x,up.y,up.z};snapshot.cameraFov=camera.GetFov();for(int a=0;a<4;++a)for(int b=0;b<4;++b)snapshot.viewProjection[a*4+b]=viewProjection.m[a][b];snapshot.selectedBoundsId=0;snapshot.selectedGizmoAxesValid=false;if(host.authoring&&host.authoring->selected){DirectX::XMFLOAT3 center;float radius;if(authoredBuilder.Bounds(host.authoring->selected,center,radius)){snapshot.selectedBoundsId=host.authoring->selected;snapshot.selectedBoundsRevision=host.authoring->revision;snapshot.selectedBoundsCenter={center.x,center.y,center.z};snapshot.selectedGizmoAxesValid=authoredBuilder.GizmoAxes(host.authoring->selected,snapshot.selectedGizmoAxes);}}display.SetOverlay(host.overlay(snapshot));}
            if(host.authoring&&(!host.previewOnly||control.uiPreview))gameUi.Prepare(control.gameUi,width,height,host.authoring->assetRoot,control.uiFonts);else gameUi.Prepare({},0,0,{},{});
            if(rtMode&&dlss()&&!dlssFrameBegun)dlss()->Begin(unsigned(status.frames));
            profile.Mark(6);
            if(mode2D){
                // 2D frame: sprites and visible tiles, sorted and batched, into the display source; then the display scaler,
                // editor overlay and game UI as for 3D. HDR output scales 1.0 to paper white.
                const auto recordStart=std::chrono::steady_clock::now();const float aspect=float(renderWidth)/float(renderHeight);
                std::array<float,4> view{};camera2D.Bounds(aspect,view[0],view[1],view[2],view[3]);sprites2D.clear();
                builder2D.Build(device,context,*host.authoring,view,host.authoring->effects->time+(host.previewOnly?float(status.simulationSeconds):0.f),sprites2D,&frame2D,&occluders2D);
                const bool hdr=display.IsHdr();const float paper=hdr?std::clamp(control.rtHdrPaperWhite,80.f,500.f)/80:1.f;
                for(int i=0;i<3;++i)frame2D.clear[i]=SrgbToLinear(host.authoring->background[i])*paper;frame2D.clear[3]=1;frame2D.outputScale=paper;
                frame2D.viewProjection=camera2D.ViewProjection(aspect);frame2D.Build(sprites2D,&occluders2D);
                if(dx11){if(!renderer2D11)renderer2D11=std::make_unique<D3D11Renderer2D>(*dx11,context);renderer2D11->Draw(display.d11->Source(),renderWidth,renderHeight,frame2D);
                    display.d11->Present(swapChain.s11->GetBackBuffer());gameUi.Composite(swapChain.s11->GetRtv(),swapChain.s11->IsHdr());status.drawCalls2D=renderer2D11->LastDrawCalls();
                    d3d11RecordMilliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-recordStart).count();}
                else{if(!renderer2D12)renderer2D12=std::make_unique<D3D12Renderer2D>(*dx12,context);
                    commandContext12->RenderCustom(display.d12->Source(),[&](ID3D12GraphicsCommandList* list,unsigned slot){renderer2D12->Record(list,slot,display.d12->Rtv(),hdr,renderWidth,renderHeight,frame2D);},true,display.d12.get(),swapChain.s12->GetCurrentBackBuffer());
                    status.drawCalls2D=renderer2D12->LastDrawCalls();}
                status.sprites2D=builder2D.LastStats().sprites;status.tiles2D=builder2D.LastStats().tiles;
                if(builder2D.LastError()!=error2D){error2D=builder2D.LastError();if(!error2D.empty()){status.message=error2D;Log::Info(error2D.c_str());}}
            }
            else if(rtMode)
            {
                if(host.cinemaPlane){
                    if(cinemaScreenPath!=host.cinemaTexture){
                        auto next=Texture::LoadFromFile(device,context,host.cinemaTexture);
                        next->EnableComputeRead(*commandContext12);
                        if(!cinemaScreen){
                            cinemaScreen=next;
                            authoredRebuilt=true;
                        }else{
                            // Keep the SRV and previous transforms stable while replacing all mip levels.
                            if(next->Width()!=cinemaScreen->Width()||next->Height()!=cinemaScreen->Height()||
                               next->GetViewFormat()!=cinemaScreen->GetViewFormat()||next->GetMipCount()!=cinemaScreen->GetMipCount())
                                throw std::runtime_error("Cinema screen frames need matching dimensions and format.");
                            commandContext12->ExecuteCompute([&](ID3D12GraphicsCommandList* list){
                                const auto readable=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                                D3D12_RESOURCE_BARRIER barriers[2]{};
                                barriers[0].Transition={next->GetResource(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,readable,D3D12_RESOURCE_STATE_COPY_SOURCE};
                                barriers[1].Transition={cinemaScreen->GetResource(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,readable,D3D12_RESOURCE_STATE_COPY_DEST};
                                list->ResourceBarrier(2,barriers);
                                list->CopyResource(cinemaScreen->GetResource(),next->GetResource());
                                for(auto& b:barriers)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
                                list->ResourceBarrier(2,barriers);
                            });
                        }
                        cinemaScreenPath=host.cinemaTexture;
                    }
                    if(!authoredBuilder.SetCinemaTexture(host.cinemaPlane,cinemaScreen))
                        throw std::runtime_error("Cinema screen must be a mesh.");
                }
                /* Moved nodes, material values and lights are refit/uploaded by Record every frame. A full Prepare waits for the GPU and drops RT history (ReSTIR reuse, accumulation, NRC training), so it runs only for new meshes or textures. */if(rtRenderer->Source()!=&activeScene || authoredRebuilt || rtRenderer->NeedsPrepare(activeScene)) rtRenderer->Prepare(*dx12,*commandContext12,activeScene);rtRenderer->RecoverDlss(*commandContext12);
                auto renderSample=[&]{commandContext12->RenderRt(display.d12->Source(),*rtRenderer,activeScene,camera.GetViewProjection(float(renderWidth)/float(renderHeight),RT_FAR_PLANE),camera.GetPosition(),true,display.d12.get(),swapChain.s12->GetCurrentBackBuffer());};
                if(host.cinemaGuides){
                    rtRenderer->cinemaGuides=true;
                    renderSample();
                    rtRenderer->cinemaGuides=false;
                    host.cinemaGuides(*commandContext12,rtRenderer->CinemaLinear(),rtRenderer->CinemaDepth(),rtRenderer->CinemaNormal(),rtRenderer->MotionImage());
                }
                if(host.cinemaRR&&(!rtRenderer->Dlss()||!rtRenderer->Dlss()->RayReconstructionActive()||rtRenderer->DlssQuality()!=1))
                    throw std::runtime_error("NVIDIA Ray Reconstruction unavailable. Check RTX driver and DLSS RR runtime or disable RR.");
                const bool cinemaDlaa=host.cinemaWrite&&host.controls&&host.controls->dlssQuality==1;
                if(cinemaDlaa&&(rtRenderer->DlssQuality()!=1||rtRenderer->InputWidth()!=renderWidth||rtRenderer->InputHeight()!=renderHeight))
                    throw std::runtime_error("NVIDIA DLAA unavailable at native resolution. Disable DLAA and retry.");
                if(host.cinemaWrite)rtRenderer->BeginCinemaFrame();
                for(unsigned pass=0;pass<std::max(1u,host.cinemaSamples);++pass){
                    if(host.cinemaWrite)rtRenderer->cinemaResolve=pass+1==host.cinemaSamples;
                    if(pass%8==7){window.PollEvents();if(window.ShouldClose()||Input::IsKeyDown(VK_ESCAPE))return;}
                    renderSample();
                    if(cinemaDlaa&&rtRenderer->cinemaResolve&&(rtRenderer->Dlss()->EvaluateFailed()||(host.cinemaRR&&!rtRenderer->Dlss()->RayReconstructionActive())))
                        throw std::runtime_error(std::string(host.cinemaRR?"Cinema RR failed: ":"Cinema DLAA failed: ")+rtRenderer->Dlss()->Message());
                }
                if(host.cinemaWrite){
                    if(rtRenderer->AccumulatedSamples()!=std::max(1u,host.cinemaSamples))throw std::runtime_error("PT accumulation reset within a cinema frame.");
                    host.cinemaWrite(*commandContext12,display.d12->Source(),host.cinemaRR?rtRenderer->CinemaReconstructed():rtRenderer->CinemaLinear());
                }
            }
            else if(dx11){
                // D3D11: the frame runs on the immediate context; the driver queues it (no frame slots to wait for).
                const auto recordStart=std::chrono::steady_clock::now();
                static_cast<D3D11Pipeline&>(*pipeline).DrawScene(display.d11->Source(),activeScene,viewProjection,camera.GetPosition());
                display.d11->Present(swapChain.s11->GetBackBuffer());gameUi.Composite(swapChain.s11->GetRtv(),swapChain.s11->IsHdr());
                d3d11RecordMilliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-recordStart).count();
            }
            else{
             /* Hybrid tier: the acceleration structure follows the scene (rebuilt for new objects or meshes, refit by DrawScene). */
             {auto& raster=d3d12Raster();if(raster.HybridShaders()&&control.rasterHybrid)raster.PrepareHybrid(*dx12,*commandContext12,activeScene);else raster.ReleaseHybrid();status.hybridActive=raster.HybridActive();}
             commandContext12->RenderScene(
                display.d12->Source(),
                display.d12->Rtv(),
                clearColor, d3d12Raster(), activeScene, viewProjection, camera.GetPosition(), true,display.d12.get(),swapChain.s12->GetCurrentBackBuffer()
            );}
            if(host.cinemaWrite&&!rtMode)throw std::runtime_error("Cinema export requires D3D12 path tracing.");
            if(fluid)fluid->Submitted();
            profile.commands+=commandContext12?commandContext12->GetLastCpuRecordMilliseconds():d3d11RecordMilliseconds;profile.Mark(7);
            if(dlss()&&rtMode)dlss()->Present(false);swapChain.Present();if(dlss()&&rtMode)dlss()->Present(true);
            profile.Mark(8);
            if(!rtMode){status.rtNtcTextures=0;status.rtNtcFrames=0;status.rtHairReconstructionActive=false;status.rtHairResolveDispatches=0;status.rtNativeHairSegments=0;status.rtOmmActive=false;status.rtOpacityMicromaps=0;status.rtSerDispatches=0;status.rtNrcFrames=0;status.rtGiMotionSpatialDispatches=0;status.rtSharcActive=false;status.rtSharcDispatches=status.rtSharcResets=0;status.rtNrdDispatches=status.rtPtDispatches=status.rtRegirDispatches=0;status.rtMegaClusters=0;status.dlssInputWidth=status.dlssInputHeight=status.dlssActiveQuality=0;}if(rtMode&&rtRenderer){status.rtNtcTextures=rtRenderer->NtcTextures();status.rtNtcFrames=rtRenderer->NtcFrames();status.rtHairReconstructionActive=rtRenderer->HairReconstructionActive();status.rtHairResolveDispatches=status.rtHairReconstructionActive?rtRenderer->HairResolveDispatches():0;status.rtNativeHairSegments=rtRenderer->NativeHairSegments();status.rtOmmActive=rtRenderer->OmmEnabled()&&rtRenderer->GetDispatchCount()>0;status.rtOpacityMicromaps=rtRenderer->OpacityMicromaps();status.rtSerDispatches=rtRenderer->SerDispatches();status.rtNrcFrames=rtRenderer->NrcFrames();status.rtGiMotionSpatialDispatches=rtRenderer->GiMotionSpatialDispatchCount();status.rtSharcActive=rtRenderer->SharcEnabled()&&control.rtGi&&control.rtBounces>1;status.rtSharcDispatches=rtRenderer->SharcDispatchCount();status.rtSharcResets=rtRenderer->SharcResetCount();status.rtNrdDispatches=rtRenderer->NrdDispatchCount();status.rtPtDispatches=rtRenderer->ReStirPtDispatchCount();status.rtRegirDispatches=rtRenderer->ReGirDispatchCount();status.rtMegaClusters=rtRenderer->MegaGeometryClusters();status.rtNeuralShadingActive=rtRenderer->NeuralShadingEnabled();status.dlssInputWidth=rtRenderer->InputWidth();status.dlssInputHeight=rtRenderer->InputHeight();status.dlssActiveQuality=rtRenderer->DlssQuality();}if(auto* sdk=dlss()){status.dlssSupported=sdk->SuperResolutionSupported();status.frameGenerationSupported=sdk->GenerationSupported();status.dlssMaxMultiplier=sdk->MaxMultiplier();status.dlssActiveMultiplier=sdk->ActiveMultiplier();status.dlssPresentedFrames=sdk->PresentedFrames();status.dlssMessage=sdk->Message();}
            if(host.authoring&&!host.previewOnly){control.audioListener={eye.x,eye.y,eye.z};control.audioRight={facing.z/horizontal,0,-facing.x/horizontal};audio.Update(host.authoring->assetRoot,control.audioCommands,control.audioListener,control.audioRight,control.paused,&control.audioFinished,&control.audioMeters,[&](const std::array<float,3>& from,const std::array<float,3>& to){const auto hit=physics.ResolveCamera(from,to,.05f,0);float d=0;for(int i=0;i<3;++i)d+=(hit[i]-to[i])*(hit[i]-to[i]);return d>.0625f;});status.audioVoices=audio.Voices();}status.gameUiNodes=gameUi.Count();
            ++status.frames; status.width=width; status.height=height;
            status.renderWidth=renderWidth; status.renderHeight=renderHeight;
            status.preserveAspect=control.preserveAspect;status.selectedBoundsId=0;status.selectedGizmoAxesValid=false;
            // Selection bounds / gizmo axes feed the editor overlay only (frameReady); the standalone game skips them.
            if(host.frameReady&&host.authoring&&host.authoring->selected){DirectX::XMFLOAT3 center;float radius;if(authoredBuilder.Bounds(host.authoring->selected,center,radius)){status.selectedBoundsId=host.authoring->selected;status.selectedBoundsRevision=host.authoring->revision;status.selectedBoundsCenter={center.x,center.y,center.z};status.selectedGizmoAxesValid=authoredBuilder.GizmoAxes(host.authoring->selected,status.selectedGizmoAxes);}}
            status.cameraPosition={eye.x,eye.y,eye.z};status.cameraForward={facing.x,facing.y,facing.z};auto cameraUp=camera.GetUp();status.cameraUp={cameraUp.x,cameraUp.y,cameraUp.z};status.cameraFov=camera.GetFov();for(int a=0;a<4;++a)for(int b=0;b<4;++b)status.viewProjection[a*4+b]=viewProjection.m[a][b];
            {const auto memory=device.QueryVideoMemory();status.vramUsageMiB=unsigned(memory.usage>>20);status.vramBudgetMiB=unsigned(memory.budget>>20);status.texturesReduced=authoredBuilder.TexturesReduced();}
            status.rasterResourcesCreated=bool(pipeline);status.rasterBloomEnabled=pipeline&&pipeline->IsBloomEnabled();status.rasterBloomStrength=pipeline?pipeline->GetBloomStrength():0;status.rasterAoEnabled=pipeline&&pipeline->IsSsaoEnabled();status.rasterAutoExposure=pipeline&&pipeline->IsAutoExposureEnabled();
            status.frameMilliseconds=Time::DeltaTime()*1000;
            if(rtMode){status.gpuPassMilliseconds={};const auto& sections=rtRenderer->GetPassMilliseconds();std::copy(sections.begin(),sections.end(),status.gpuPassMilliseconds.begin());}else if(pipeline)status.gpuPassMilliseconds=pipeline->GetGpuTimes();else status.gpuPassMilliseconds={};
            status.gpuMilliseconds=rtMode?rtRenderer->GetGpuMilliseconds():std::accumulate(status.gpuPassMilliseconds.begin(),status.gpuPassMilliseconds.end(),0.0);
            status.gpuTimingValid=(control.gpuProfiling||profile.on)&&status.gpuMilliseconds>0;
            {auto& report=control.frameReport;report.cameraPosition=status.cameraPosition;report.cameraForward=status.cameraForward;report.frameMilliseconds=status.frameMilliseconds;report.gpuMilliseconds=status.gpuTimingValid?status.gpuMilliseconds:0;report.gpuPasses=status.gpuTimingValid?status.gpuPassMilliseconds:std::array<double,12>{};
             unsigned skinned=0,hiddenCount=0;for(const auto& object:activeScene.GetObjects()){skinned+=object.skeleton?1u:0u;hiddenCount+=object.hidden?1u:0u;}report.renderObjects=unsigned(activeScene.GetObjects().size());report.skinnedObjects=skinned;report.hiddenObjects=hiddenCount;}
            static const bool autoLog=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"E999_AUTO_QUALITY_LOG",v,4)>0&&v[0]!=L'0';}();
            if(autoLog&&autoActive){static unsigned logged=0;if(autoQuality.Evaluations()!=logged){logged=autoQuality.Evaluations();std::cout<<"[auto quality] level "<<autoQuality.Level()<<" gpu "<<autoQuality.LastGpu()<<" ms frame "<<autoQuality.LastFrame()<<" ms render "<<renderWidth<<"x"<<renderHeight<<" dlss "<<control.dlssQuality<<"\n";}}
            if(autoActive&&!control.paused&&autoQuality.Update(Time::DeltaTime(),status.gpuMilliseconds,status.frameMilliseconds,1000.0/std::clamp(double(control.targetFps),20.0,240.0))){
                autoDirty=true;status.message="Auto quality level "+std::to_string(autoQuality.Level())+" (GPU "+std::to_string(int(status.gpuMilliseconds*10+.5)/10.0).substr(0,5)+" ms, target "+std::to_string(int(control.targetFps))+" fps).";Log::Info(status.message.c_str());}
            if(host.frameReady)host.frameReady(status);
            profile.Mark(9);profile.End(status);
            // Editor preview cap: the preview has no vsync, so uncapped it kept a weak GPU (and laptop fans) at 100%.
            // 120 fps while an Engine999 window is in front, 30 behind other apps; validation runs (E999_BACKGROUND) stay uncapped.
            if(host.previewOnly&&!BackgroundMode()){DWORD owner=0;if(const HWND front=GetForegroundWindow())GetWindowThreadProcessId(front,&owner);
             status.previewFpsCap=owner==GetCurrentProcessId()?120u:30u;const auto until=previewFrameStart+std::chrono::microseconds(1000000/status.previewFpsCap);
             // High-resolution waitable timer: plain Sleep rounds up to the 15.6 ms system tick.
             static const HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
             for(auto now=std::chrono::steady_clock::now();now<until;now=std::chrono::steady_clock::now()){const auto left=std::chrono::duration_cast<std::chrono::microseconds>(until-now).count();
              if(left>1500){LARGE_INTEGER due{};due.QuadPart=-LONGLONG(left-1000)*10;if(timer&&SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,INFINITE);else Sleep(1);}else SwitchToThread();}}
            previewFrameStart=std::chrono::steady_clock::now();
        }

        context.WaitForGpu();if(dlss()){dlss()->DisableGeneration();dlss()->FreeSuperResolution();}
        Input::Reset();
        if(host.validateGpu) {
            Microsoft::WRL::ComPtr<ID3D12InfoQueue> queue;
            if(dx12&&SUCCEEDED(dx12->GetDevice()->QueryInterface(IID_PPV_ARGS(&queue)))) {
                for(UINT64 i=0;i<queue->GetNumStoredMessages();++i) {
                    SIZE_T size=0; queue->GetMessage(i,nullptr,&size); std::vector<unsigned char> storage(size);
                    auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
                    if(SUCCEEDED(queue->GetMessage(i,message,&size)) && (message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION))
                        throw std::runtime_error(message->pDescription);
                }
            }
        }
    }

    void Application::Quit()
    {
        m_Running = false;
    }
}






































