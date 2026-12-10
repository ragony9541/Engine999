// D3D11 raster backend (V4 D3D11 plan step 3c / 3d): the same scene rendered by D3D12Pipeline and D3D11Pipeline
// must give the same image, case by case:
//   core    - a box on a floor, a half-emissive textured face, sun shadows, a shadowed spot light; no screen passes.
//   screen  - + SSAO / GTAO, SSR, TAA, fog, bloom, OIT glass, an alpha-blended box, a projected decal, a toon outline.
//   sorted  - + sorted glass (no OIT), volumetric half-resolution fog, rain.
//   deformed - core + a simulated cloth box, a particle cloud and a static reflection probe over a glossy floor.
//   dynamic  - core + a dynamic reflection probe (GPU-filtered cube) over a glossy floor.
//   grid     - core + the reflection probe grid around the camera over a glossy floor, under a red ceiling above the view
//              (the floor must reflect it: compared with the same frame without the grid).
// The D3D11 debug layer must stay silent; an auto exposure run on D3D11 must adapt without errors.
// Display (3e): the D3D11 display scaler upscales the scene target with the editor overlay on top, and the game UI
// composites over the result, as Engine.exe presents a D3D11 frame.
#include "Engine/renderer/D3D11/D3D11Pipeline.h"
#include "Engine/renderer/D3D11/D3D11Context.h"
#include "Engine/renderer/D3D11/D3D11DisplayScaler.h"
#include "Engine/gameplay/GameUiRenderer.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/ParticleMesh.h"
#include "Engine/world/Particles.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace e999;
using Microsoft::WRL::ComPtr;

namespace
{
    constexpr unsigned Size = 192;
    void Check(HRESULT result, const char* what) { if (FAILED(result)) throw std::runtime_error(what); }
    void Need(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }

    enum class Case { Core, Screen, Sorted, Exposure, Deformed, Dynamic, Grid, GridOff };
    const char* Name(Case c)
    {
        switch (c)
        {
        case Case::Core: return "core";
        case Case::Screen: return "screen";
        case Case::Sorted: return "sorted";
        case Case::Exposure: return "exposure";
        case Case::Deformed: return "deformed";
        case Case::Grid: return "grid";
        case Case::GridOff: return "grid off";
        default: return "dynamic";
        }
    }
    bool ScreenCase(Case c) { return c == Case::Screen || c == Case::Sorted; }

    // A box on a floor: the box's front face is emissive on its left half (albedo texture red / grey halves).
    // Screen cases add a glass box, an alpha-blended box, a toon box with an outline and a decal on the floor.
    Scene MakeScene(const GraphicsDevice& device, GraphicsContext& context, Case c)
    {
        auto cube = std::make_shared<Mesh>(device, context, std::vector<MeshVertex>(CubeMesh::Vertices.begin(), CubeMesh::Vertices.end()),
            std::vector<std::uint16_t>(CubeMesh::Indices.begin(), CubeMesh::Indices.end()));
        std::vector<std::uint8_t> halves;
        for (unsigned y = 0; y < 16; ++y)
            for (unsigned x = 0; x < 16; ++x)
                halves.insert(halves.end(), {std::uint8_t(x < 8 ? 255 : 0), 0, 0, 255});
        auto emission = std::make_shared<Texture>(device, context, 16, 16, halves, TextureColorSpace::SRGB);
        Scene scene;
        SceneObject floor;
        floor.mesh = cube;
        floor.transform.position = {0, -0.55f, 0};
        floor.transform.scale = {8, 0.1f, 8};
        floor.material.baseColor = {0.7f, 0.7f, 0.7f, 1};
        floor.material.roughness = c == Case::Core || c == Case::Exposure ? 0.8f : 0.15f; // glossy floor for SSR / probes
        floor.material.metallic = c == Case::Deformed || c == Case::Dynamic || c == Case::Grid || c == Case::GridOff ? 0.6f : 0.0f;
        scene.Add(floor);
        SceneObject box;
        box.mesh = cube;
        box.material.baseColor = {0.3f, 0.35f, 0.8f, 1};
        box.material.roughness = 0.5f;
        box.material.emissiveColor = {2, 2, 2};
        box.material.emissiveTexture = emission;
        scene.Add(box);
        if (c == Case::Deformed)
        {
            // Cloth: the cube squashed to half height and moved aside (one simulated vertex per mesh vertex).
            auto cloth = std::make_shared<ClothDeformation>();
            for (const auto& v : CubeMesh::Vertices)
            {
                cloth->positions.push_back({v.position[0] * 0.8f, v.position[1] * 0.4f - 0.3f, v.position[2] * 0.8f});
                cloth->normals.push_back({v.normal[0], v.normal[1], v.normal[2]});
            }
            cloth->previous = cloth->positions;
            SceneObject sheet;
            sheet.mesh = cube;
            sheet.transform.position = {-1.2f, 0, 0.6f};
            sheet.material.baseColor = {0.9f, 0.3f, 0.2f, 1};
            sheet.cloth = cloth;
            scene.Add(sheet);
            // Particles: 64 slots, 48 alive in a grid in front of the box.
            auto cloud = std::make_shared<ParticleCloud>();
            cloud->settings.capacity = 64;
            cloud->settings.radius = 0.08f;
            for (unsigned p = 0; p < 64; ++p)
            {
                const float x = 0.3f + 0.22f * float(p % 8), z = -1.6f + 0.22f * float(p / 8 % 4);
                cloud->positions.push_back({x - 0.8f, -0.3f + 0.1f * float(p / 32), z, p < 48 ? 1.0f : 0.0f});
            }
            cloud->previous = cloud->positions;
            cloud->alive = 48;
            SceneObject particles;
            particles.mesh = CreateParticleMesh(device, context, 64);
            particles.material.baseColor = {0.2f, 0.9f, 0.4f, 1};
            particles.particles = cloud;
            scene.Add(particles);
        }
        if (c == Case::Grid || c == Case::GridOff)
        {
            // A red ceiling above the top of the view (casting no shadow): only off-screen reflections can show it.
            SceneObject ceiling;
            ceiling.mesh = cube;
            ceiling.transform.position = {0, 3.6f, 0};
            ceiling.transform.scale = {16, 0.1f, 16};
            ceiling.material.baseColor = {0.9f, 0.1f, 0.1f, 1};
            ceiling.material.emissiveColor = {1.5f, 0.05f, 0.05f};
            ceiling.castsShadow = false;
            scene.Add(ceiling);
        }
        if (ScreenCase(c))
        {
            SceneObject glass;
            glass.mesh = cube;
            glass.transform.position = {-0.9f, -0.15f, -0.9f};
            glass.transform.scale = {0.6f, 0.7f, 0.6f};
            glass.material.baseColor = {0.8f, 0.95f, 0.9f, 0.3f};
            glass.material.roughness = 0.05f;
            glass.material.glass = true;
            scene.Add(glass);
            SceneObject second = glass;
            second.transform.position = {-0.4f, -0.2f, -1.6f};
            second.transform.scale = {0.4f, 0.5f, 0.4f};
            second.material.baseColor = {1.0f, 0.6f, 0.5f, 0.4f};
            scene.Add(second);
            SceneObject blended;
            blended.mesh = cube;
            blended.transform.position = {1.0f, -0.2f, -0.8f};
            blended.transform.scale = {0.5f, 0.6f, 0.5f};
            blended.material.baseColor = {0.9f, 0.8f, 0.2f, 0.5f};
            blended.material.alphaBlend = true;
            scene.Add(blended);
            SceneObject toon;
            toon.mesh = cube;
            toon.transform.position = {1.1f, -0.25f, 0.9f};
            toon.transform.scale = {0.5f, 0.5f, 0.5f};
            toon.material.baseColor = {0.9f, 0.5f, 0.6f, 1};
            toon.material.characterType = 4;
            toon.material.outline = 0.03f;
            scene.Add(toon);
            ProjectedDecal decal;
            DirectX::XMStoreFloat4x4(&decal.world, DirectX::XMMatrixScaling(1.2f, 0.4f, 1.2f) * DirectX::XMMatrixTranslation(0.2f, -0.5f, -1.4f));
            decal.color = {1, 1, 1, 0.9f};
            decal.albedoTexture = emission;
            scene.SetProjectedDecals({decal});
        }
        Light spot;
        spot.position = {-1.5f, 1.5f, -1.5f};
        spot.range = 8;
        spot.intensity = 3;
        spot.castsShadow = true;
        scene.AddLight(spot);
        return scene;
    }

    template <class Pipeline> void Configure(Pipeline& pipeline, Case c)
    {
        pipeline.SetTaaEnabled(false); pipeline.SetBloomEnabled(false); pipeline.SetFogEnabled(false);
        pipeline.SetAutoExposureEnabled(false); pipeline.SetSsaoEnabled(false); pipeline.SetGtaoEnabled(false); pipeline.SetSsrEnabled(false);
        pipeline.SetExposureEV(0);
        if (!ScreenCase(c) && c != Case::Exposure) return;
        if (c == Case::Exposure) { pipeline.SetAutoExposureEnabled(true); pipeline.SetExposureDeltaTime(0.5f); return; }
        pipeline.SetSsaoEnabled(true); pipeline.SetGtaoEnabled(true); pipeline.SetSsrEnabled(true);
        pipeline.SetTaaEnabled(true); pipeline.SetBloomEnabled(true);
        pipeline.SetFogEnabled(true); pipeline.SetFogDensity(0.06f);
        if (c == Case::Sorted)
        {
            pipeline.SetOrderIndependentTransparency(false);
            pipeline.SetHalfFog(true); pipeline.SetVolumetricEnabled(true);
            WeatherState weather;
            weather.rain = 0.6f; weather.wetness = 0.5f; weather.time = 1.25f; weather.light = {1, 1, 1};
            pipeline.SetWeather(weather);
        }
    }

    // Reflection probes over the scene centre: static (deformed) or dynamic, captured once before the frames.
    template <class Pipeline> void Probe(Pipeline& pipeline, const GraphicsDevice& device, const Scene& scene, Case c, const Camera& camera)
    {
        if (c == Case::Grid)
        {
            pipeline.SetProbeGridBudget(6 * ProbeGridSlots, 0);
            pipeline.UpdateProbeGrid(device, scene, camera.GetPosition());
            Need(pipeline.GetProbeGridReady() == ProbeGridSlots, std::string("probe grid not captured (") + Name(c) + ")");
            return;
        }
        const DirectX::XMFLOAT3 position{0, 0.4f, 0}, minimum{-4, -1, -4}, maximum{4, 3, 4};
        if (c == Case::Deformed) pipeline.CaptureReflectionProbe(device, scene, position, minimum, maximum);
        if (c != Case::Dynamic) return;
        pipeline.SetDynamicProbeEnabled(true);
        pipeline.ConfigureDynamicProbe(position, minimum, maximum);
        for (int face = 0; face < 6; ++face) pipeline.UpdateDynamicProbe(device, scene, false); // one face per call
        Need(pipeline.GetDynamicProbeUpdates() == 1, std::string("dynamic probe not published (") + Name(c) + ")");
    }

    constexpr int Frames = 4;

    std::vector<unsigned char> RenderD3D12(const Camera& camera, Case c)
    {
        D3D12Device device;
        D3D12CommandContext context(device);
        Scene scene = MakeScene(device, context, c);
        D3D12Pipeline pipeline(device, Size, Size);
        Configure(pipeline, c);
        Probe(pipeline, device, scene, c, camera);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width = desc.Height = Size; desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        ComPtr<ID3D12Resource> target;
        Check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&target)), "D3D12 target");
        D3D12_DESCRIPTOR_HEAP_DESC h{}; h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; h.NumDescriptors = 1;
        ComPtr<ID3D12DescriptorHeap> rtvs; Check(device.GetDevice()->CreateDescriptorHeap(&h, IID_PPV_ARGS(&rtvs)), "D3D12 RTV heap");
        const auto rtv = rtvs->GetCPUDescriptorHandleForHeapStart();
        D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        device.GetDevice()->CreateRenderTargetView(target.Get(), &view, rtv);
        const float clear[4] = {0, 0, 0, 1};
        for (int frame = 0; frame < Frames; ++frame)
            context.RenderScene(target.Get(), rtv, clear, pipeline, scene, camera.GetViewProjection(1), camera.GetPosition());
        context.WaitForGpu();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes = 0;
        device.GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{}; buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width = bytes; buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1; buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> readback;
        Check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)), "D3D12 readback");
        context.ExecuteCompute([&](ID3D12GraphicsCommandList* list)
        {
            D3D12_RESOURCE_BARRIER b{}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {target.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE};
            list->ResourceBarrier(1, &b);
            D3D12_TEXTURE_COPY_LOCATION from{}, to{};
            from.pResource = target.Get(); from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.pResource = readback.Get(); to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint = footprint;
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
            list->ResourceBarrier(1, &b);
        });
        void* data = nullptr; const D3D12_RANGE range{0, SIZE_T(bytes)};
        Check(readback->Map(0, &range, &data), "D3D12 map");
        std::vector<unsigned char> pixels(Size * Size * 4);
        for (unsigned y = 0; y < Size; ++y)
            std::memcpy(pixels.data() + y * Size * 4, static_cast<unsigned char*>(data) + footprint.Offset + y * footprint.Footprint.RowPitch, Size * 4);
        readback->Unmap(0, nullptr);
        return pixels;
    }

    std::vector<unsigned char> RenderD3D11(const Camera& camera, Case c, unsigned& draws, float* exposure = nullptr)
    {
        D3D11Device device(true);
        D3D11Context context(device);
        Scene scene = MakeScene(device, context, c);
        D3D11Pipeline pipeline(device, Size, Size);
        Configure(pipeline, c);
        Probe(pipeline, device, scene, c, camera);
        D3D11_TEXTURE2D_DESC desc{}; desc.Width = desc.Height = Size; desc.MipLevels = desc.ArraySize = 1; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        desc.SampleDesc.Count = 1; desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> target; Check(device.GetDevice()->CreateTexture2D(&desc, nullptr, &target), "D3D11 target");
        ComPtr<ID3D11RenderTargetView> rtv; Check(device.GetDevice()->CreateRenderTargetView(target.Get(), nullptr, &rtv), "D3D11 RTV");
        const int frames = c == Case::Exposure ? 24 : Frames;
        for (int frame = 0; frame < frames; ++frame)
        {
            pipeline.DrawScene(rtv.Get(), scene, camera.GetViewProjection(1), camera.GetPosition());
            if (c == Case::Exposure) device.GetContext()->Flush();
        }
        if (exposure) *exposure = pipeline.GetExposureEV();
        draws = pipeline.GetDrawCount();
        // GTAO + TAA cases run screen-space GI on D3D11 as on D3D12 (the image comparison then covers it).
        if (pipeline.IsGtaoEnabled() && pipeline.IsSsaoEnabled() && pipeline.IsTaaEnabled() && !pipeline.GiActive())
            throw std::runtime_error("D3D11 screen-space GI did not run with GTAO and TAA");
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging; Check(device.GetDevice()->CreateTexture2D(&desc, nullptr, &staging), "D3D11 staging");
        device.GetContext()->CopyResource(staging.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; Check(device.GetContext()->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "D3D11 map");
        std::vector<unsigned char> pixels(Size * Size * 4);
        for (unsigned y = 0; y < Size; ++y)
            std::memcpy(pixels.data() + y * Size * 4, static_cast<unsigned char*>(mapped.pData) + y * mapped.RowPitch, Size * 4);
        device.GetContext()->Unmap(staging.Get(), 0);
        // Debug layer: any error message fails the test.
        ComPtr<ID3D11InfoQueue> messages;
        if (SUCCEEDED(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages))))
            for (UINT64 i = 0; i < messages->GetNumStoredMessagesAllowedByRetrievalFilter(); ++i)
            {
                SIZE_T bytes = 0; messages->GetMessage(i, nullptr, &bytes);
                std::vector<unsigned char> storage(bytes);
                auto* message = reinterpret_cast<D3D11_MESSAGE*>(storage.data());
                Check(messages->GetMessage(i, message, &bytes), "D3D11 message");
                if (message->Severity <= D3D11_MESSAGE_SEVERITY_ERROR) throw std::runtime_error(std::string("D3D11 debug layer: ") + message->pDescription);
            }
        return pixels;
    }

    double Mean(const std::vector<unsigned char>& pixels, unsigned x0, unsigned y0, unsigned x1, unsigned y1, int channel)
    {
        double sum = 0; unsigned n = 0;
        for (unsigned y = y0; y < y1; ++y) for (unsigned x = x0; x < x1; ++x) { sum += pixels[(y * Size + x) * 4 + channel]; ++n; }
        return sum / n;
    }

    // Green contrast of an image: darkest against brightest 8 x 8 block.
    double Contrast(const std::vector<unsigned char>& image)
    {
        double lo = 255, hi = 0;
        for (unsigned y = 8; y + 8 < Size; y += 8)
            for (unsigned x = 8; x + 8 < Size; x += 8)
            {
                const double g = Mean(image, x - 4, y - 4, x + 4, y + 4, 1);
                lo = std::min(lo, g); hi = std::max(hi, g);
            }
        return hi - lo;
    }

    void DisplayPath()
    {
        D3D11Device device(true);
        constexpr UINT width = 128, height = 64;
        D3D11DisplayScaler scaler(device);
        scaler.Resize(64, 32, width, height);
        const float color[4] = {0.2f, 0.5f, 0.8f, 1};
        device.GetContext()->ClearRenderTargetView(scaler.Source(), color);
        ViewportOverlay overlay;
        overlay.width = overlay.height = 8;
        overlay.rgba.resize(8 * 8 * 4);
        for (size_t i = 0; i < overlay.rgba.size(); i += 4) { overlay.rgba[i] = 255; overlay.rgba[i + 3] = 255; }
        scaler.SetOverlay(overlay);
        D3D11_TEXTURE2D_DESC desc{}; desc.Width = width; desc.Height = height; desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1; desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> back; Check(device.GetDevice()->CreateTexture2D(&desc, nullptr, &back), "D3D11 back buffer");
        ComPtr<ID3D11RenderTargetView> backView; Check(device.GetDevice()->CreateRenderTargetView(back.Get(), nullptr, &backView), "D3D11 back view");
        scaler.Present(back.Get());
        // Right half of the 1280 x 720 UI canvas: a green panel.
        GameUiRenderer ui(device);
        GameUiNode panel; panel.kind = "panel"; panel.rect = {640, 0, 640, 720}; panel.color = {0, 1, 0, 1};
        ui.Prepare({{"panel", panel}}, width, height, {}, {});
        ui.Composite(backView.Get(), false);
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging; Check(device.GetDevice()->CreateTexture2D(&desc, nullptr, &staging), "D3D11 staging");
        device.GetContext()->CopyResource(staging.Get(), back.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; Check(device.GetContext()->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "D3D11 map");
        auto pixel = [&](unsigned x, unsigned y) { const auto* p = static_cast<unsigned char*>(mapped.pData) + y * mapped.RowPitch + x * 4; return std::array<int, 3>{p[0], p[1], p[2]}; };
        const auto scene = pixel(40, 40), corner = pixel(2, 2), ui_ = pixel(100, 32);
        device.GetContext()->Unmap(staging.Get(), 0);
        std::cout << "D3D11 display: scene " << scene[0] << "," << scene[1] << "," << scene[2] << " overlay " << corner[0] << "," << corner[1] << "," << corner[2]
                  << " ui " << ui_[0] << "," << ui_[1] << "," << ui_[2] << '\n';
        // sRGB of the linear clear colour: 124, 188, 231.
        Need(std::abs(scene[0] - 124) <= 3 && std::abs(scene[1] - 188) <= 3 && std::abs(scene[2] - 231) <= 3, "D3D11 display scaler lost the scene colour");
        Need(corner[0] > 240 && corner[1] < 16 && corner[2] < 16, "D3D11 display scaler lost the editor overlay");
        Need(ui_[0] < 16 && ui_[1] > 240 && ui_[2] < 16, "D3D11 game UI did not composite");
    }

    void Compare(const Camera& camera, Case c)
    {
        const auto reference = RenderD3D12(camera, c);
        unsigned draws = 0;
        const auto image = RenderD3D11(camera, c, draws);
        // E999_D3D11_DUMP=<folder>: raw RGBA (Size x Size) of both images for inspection.
        if (const char* dump = std::getenv("E999_D3D11_DUMP"))
            for (const auto& [backend, pixels] : {std::pair{"d3d12", &reference}, std::pair{"d3d11", &image}})
            {
                std::ofstream file(std::filesystem::path(dump) / (std::string(backend) + "_" + Name(c) + ".rgba"), std::ios::binary);
                file.write(reinterpret_cast<const char*>(pixels->data()), static_cast<std::streamsize>(pixels->size()));
            }
        double difference = 0, peak = 0;
        unsigned large = 0;
        for (std::size_t i = 0; i < image.size(); ++i)
        {
            if (i % 4 == 3) continue;
            const double d = std::abs(int(image[i]) - int(reference[i]));
            difference += d; peak = std::max(peak, d);
            if (d > 24) ++large;
        }
        difference /= Size * Size * 3;
        const double contrast = Contrast(image);
        std::cout << "D3D11 vs D3D12 raster (" << Name(c) << "): mean difference " << difference << "/255, peak " << peak
                  << ", pixels over 24: " << large << ", D3D11 green contrast " << contrast << ", draws " << draws << '\n';
        const std::string where = std::string(" (") + Name(c) + ")";
        Need(draws >= 2, "D3D11 drew too few objects" + where);
        Need(contrast > 60, "D3D11 image has no contrast (shadows / lighting missing)" + where);
        Need(difference < 2.0, "D3D11 image differs from D3D12" + where);
        Need(large < Size * Size * 3 / 200, "D3D11 image has large local differences from D3D12" + where);
    }
}

int main()
{
    try
    {
        std::cout.setf(std::ios::unitbuf);
        Camera camera;
        camera.LookAt({1.2f, 2.2f, -3.2f}, {0, -0.2f, 0});
        DisplayPath();
        for (const Case c : {Case::Core, Case::Screen, Case::Sorted, Case::Deformed, Case::Dynamic, Case::Grid}) Compare(camera, c);
        // Probe grid: the glossy floor (lower half of the image) reflects the red ceiling above the view.
        {
            const auto grid = RenderD3D12(camera, Case::Grid), plain = RenderD3D12(camera, Case::GridOff);
            const auto red = [](const std::vector<unsigned char>& image) { return Mean(image, 0, Size / 2, Size, Size, 0) - Mean(image, 0, Size / 2, Size, Size, 1); };
            std::cout << "probe grid: floor red minus green " << red(plain) << " -> " << red(grid) << '\n';
            Need(red(grid) > red(plain) + 3, "probe grid: the floor does not reflect the red ceiling above the view");
        }
        // Auto exposure: the meter is read back without stalls and moves the exposure away from EV 0.
        unsigned draws = 0;
        float exposure = 0;
        const auto image = RenderD3D11(camera, Case::Exposure, draws, &exposure);
        std::cout << "D3D11 auto exposure: EV " << exposure << ", green contrast " << Contrast(image) << '\n';
        Need(std::isfinite(exposure) && std::abs(exposure) > 0.05f, "D3D11 auto exposure did not adapt");
        Need(Contrast(image) > 30, "D3D11 auto exposure image has no contrast");
        std::cout << "D3D11RenderTests passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "D3D11RenderTests failed: " << error.what() << '\n';
        return 1;
    }
}
