// Hybrid tier (V4): the raster renderer with ray traced shadows, AO and reflections (graphics.raster.hybrid).
// One scene (a box and an alpha-masked panel on a floor, sun light) is drawn by the plain raster pipeline (shadow maps
// only) and by the hybrid pipeline, and pixels are compared:
//   - the hybrid frames trace rays (HybridActive) on a GPU with ray tracing hardware (skipped elsewhere);
//   - the box shadow is there (rays) and so is the alpha-masked panel's (the shadow maps keep the alpha-tested casters);
//   - sunlit floor and box top are as bright as with shadow maps (no self-shadowing from ray origins);
//   - the hybrid pipeline with hybrid off draws the plain raster image;
//   - ray traced AO darkens the floor where it meets the box; ray traced reflections show the box in a glossy floor.
// E999_HYBRID_SAVE=<folder>: PNGs of every image.
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/world/Scene.h"

#include <wincodec.h>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

#pragma comment(lib, "windowscodecs.lib")

using namespace e999;
using Microsoft::WRL::ComPtr;

namespace
{
    constexpr unsigned Size = 256;
    void Check(HRESULT result, const char* what) { if (FAILED(result)) throw std::runtime_error(what); }
    void Need(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }

    struct Options { bool hybrid = false, rays = false, ao = false, glossy = false, above = false, gi = false, ssgi = false, screenGi = true; };
    // Towards the sun: shadows fall to -X / +Z, to the right of the box from the camera.
    const DirectX::XMFLOAT3 SunDirection{0.44f, 0.88f, -0.176f};

    Scene MakeScene(const GraphicsDevice& device, GraphicsContext& context, bool glossy, bool above)
    {
        auto cube = std::make_shared<Mesh>(device, context, std::vector<MeshVertex>(CubeMesh::Vertices.begin(), CubeMesh::Vertices.end()),
            std::vector<std::uint16_t>(CubeMesh::Indices.begin(), CubeMesh::Indices.end()));
        std::vector<std::uint8_t> white(16 * 16 * 4, 255);
        auto masked = std::make_shared<Texture>(device, context, 16, 16, white, TextureColorSpace::SRGB);
        Scene scene;
        SceneObject floor;
        floor.mesh = cube;
        floor.transform.position = {0, -0.55f, 0};
        floor.transform.scale = {16, 0.1f, 16};
        floor.material.baseColor = {0.7f, 0.7f, 0.7f, 1};
        floor.material.roughness = glossy ? 0.08f : 0.85f;
        floor.material.metallic = glossy ? 0.7f : 0.0f;
        scene.Add(floor);
        SceneObject box;
        box.mesh = cube;
        box.material.baseColor = {0.8f, 0.25f, 0.2f, 1};
        box.material.roughness = 0.6f;
        scene.Add(box);
        // Alpha-masked panel: rays skip it (non-opaque), so its shadow must come from the shadow maps.
        SceneObject panel;
        panel.mesh = cube;
        panel.transform.position = {-2, 0.5f, -1};
        panel.transform.scale = {1, 2, 0.05f};
        panel.material.baseColor = {0.3f, 0.6f, 0.3f, 1};
        panel.material.albedoTexture = masked;
        panel.material.alphaMasked = true;
        panel.material.doubleSided = true;
        scene.Add(panel);
        if (above)
        {
            // A red bar above the top of the view: only the floor reflection shows it (SSR has nothing on screen to find).
            SceneObject bar;
            bar.mesh = cube;
            bar.transform.position = {0, 3.2f, 4.5f};
            bar.transform.scale = {8, 1.2f, 0.5f};
            bar.material.baseColor = {0.9f, 0.05f, 0.05f, 1};
            bar.material.emissiveColor = {3, 0.1f, 0.1f};
            scene.Add(bar);
        }
        return scene;
    }

    struct Image { std::vector<unsigned char> pixels; bool rays = false; };

    Image Render(const Camera& camera, const Options& options)
    {
        D3D12Device device;
        D3D12CommandContext context(device);
        Scene scene = MakeScene(device, context, options.glossy, options.above);
        D3D12Pipeline pipeline(device, Size, Size, nullptr, options.hybrid);
        // Screen-space GI needs TAA (it reads last frame's TAA output) and GTAO.
        pipeline.SetTaaEnabled(options.ssgi); pipeline.SetBloomEnabled(false); pipeline.SetFogEnabled(false);
        pipeline.SetScreenGi(options.screenGi);
        pipeline.SetAutoExposureEnabled(false); pipeline.SetExposureEV(0);
        pipeline.SetSun(SunDirection, {1, 1, 1});
        // Weak sky light so shadows read clearly; the AO images are sky light only (AO darkens ambient light).
        if (options.ao) pipeline.SetSceneLighting(1.0f, 0.0f); else pipeline.SetSceneLighting(0.15f, 1.5f);
        pipeline.SetSsaoEnabled(options.ao || options.ssgi); pipeline.SetGtaoEnabled(options.ao || options.ssgi); pipeline.SetSsrEnabled(options.glossy);
        pipeline.SetHybrid(options.rays, options.rays && options.ao ? 1.f : 0.f, options.rays && options.glossy, options.rays && options.gi);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width = desc.Height = Size; desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        ComPtr<ID3D12Resource> target;
        Check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&target)), "target");
        D3D12_DESCRIPTOR_HEAP_DESC h{}; h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; h.NumDescriptors = 1;
        ComPtr<ID3D12DescriptorHeap> rtvs; Check(device.GetDevice()->CreateDescriptorHeap(&h, IID_PPV_ARGS(&rtvs)), "RTV heap");
        const auto rtv = rtvs->GetCPUDescriptorHandleForHeapStart();
        D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        device.GetDevice()->CreateRenderTargetView(target.Get(), &view, rtv);
        const float clear[4] = {0, 0, 0, 1};
        Image result;
        for (int frame = 0; frame < (options.ssgi ? 16 : 4); ++frame)
        {
            if (options.rays) pipeline.PrepareHybrid(device, context, scene);
            context.RenderScene(target.Get(), rtv, clear, pipeline, scene, camera.GetViewProjection(1), camera.GetPosition());
            result.rays = pipeline.HybridActive();
        }
        context.WaitForGpu();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes = 0;
        device.GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC buffer{}; buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width = bytes; buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
        buffer.SampleDesc.Count = 1; buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> readback;
        Check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)), "readback");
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
        Check(readback->Map(0, &range, &data), "map");
        result.pixels.resize(Size * Size * 4);
        for (unsigned y = 0; y < Size; ++y)
            std::memcpy(result.pixels.data() + y * Size * 4, static_cast<unsigned char*>(data) + footprint.Offset + y * footprint.Footprint.RowPitch, Size * 4);
        readback->Unmap(0, nullptr);
        return result;
    }

    void SavePng(const std::filesystem::path& path, const std::vector<unsigned char>& rgba)
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ComPtr<IWICImagingFactory> factory; Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)), "WIC");
        ComPtr<IWICStream> stream; Check(factory->CreateStream(&stream), "WIC stream"); Check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE), "PNG file");
        ComPtr<IWICBitmapEncoder> encoder; Check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), "PNG encoder");
        Check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "PNG init");
        ComPtr<IWICBitmapFrameEncode> frame; Check(encoder->CreateNewFrame(&frame, nullptr), "PNG frame"); Check(frame->Initialize(nullptr), "PNG frame init");
        Check(frame->SetSize(Size, Size), "PNG size");
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppRGBA; Check(frame->SetPixelFormat(&format), "PNG format");
        std::vector<unsigned char> pixels = rgba;
        if (format == GUID_WICPixelFormat32bppBGRA) for (std::size_t i = 0; i < pixels.size(); i += 4) std::swap(pixels[i], pixels[i + 2]);
        Check(frame->WritePixels(Size, Size * 4, UINT(pixels.size()), pixels.data()), "PNG pixels");
        Check(frame->Commit(), "PNG commit"); Check(encoder->Commit(), "PNG write");
    }

    // Mean luminance (0..255) of a 5 x 5 block around the pixel that shows world point p.
    double Luminance(const Image& image, const Camera& camera, DirectX::XMFLOAT3 p)
    {
        const auto vp = camera.GetViewProjection(1);
        DirectX::XMFLOAT3 ndc;
        DirectX::XMStoreFloat3(&ndc, DirectX::XMVector3TransformCoord(DirectX::XMLoadFloat3(&p), DirectX::XMLoadFloat4x4(&vp)));
        const int cx = int((ndc.x * .5f + .5f) * Size), cy = int((.5f - ndc.y * .5f) * Size);
        Need(cx >= 2 && cy >= 2 && cx < int(Size) - 2 && cy < int(Size) - 2, "test point off screen");
        if (std::getenv("E999_HYBRID_SAVE")) std::cout << "  (" << p.x << "," << p.y << "," << p.z << ") -> pixel " << cx << "," << cy << "\n";
        double sum = 0;
        for (int y = -2; y <= 2; ++y)
            for (int x = -2; x <= 2; ++x)
            {
                const auto* q = image.pixels.data() + ((cy + y) * Size + (cx + x)) * 4;
                sum += .2126 * q[0] + .7152 * q[1] + .0722 * q[2];
            }
        return sum / 25;
    }

    double MeanDifference(const Image& a, const Image& b)
    {
        double sum = 0;
        for (std::size_t i = 0; i < a.pixels.size(); ++i) if (i % 4 != 3) sum += std::abs(int(a.pixels[i]) - int(b.pixels[i]));
        return sum / (Size * Size * 3);
    }
}

int main()
{
    try
    {
        std::cout.setf(std::ios::unitbuf);
        {
            D3D12Device device;
            if (!D3D12Pipeline::HybridSupported(device))
            {
                std::cout << "HybridRasterTests skipped: no DXR 1.1 ray tracing hardware (" << device.Adapter().name << ")\n";
                return 0;
            }
        }
        Camera camera;
        camera.LookAt({3.0f, 2.5f, 3.0f}, {-0.3f, -0.3f, 0});
        const Image maps = Render(camera, {});
        const Image hybrid = Render(camera, {true, true});
        const Image off = Render(camera, {true, false});
        const Image mapsAo = Render(camera, {false, false, true});
        const Image hybridAo = Render(camera, {true, true, true});
        const Image mapsGlossy = Render(camera, {false, false, false, true});
        const Image hybridGlossy = Render(camera, {true, true, false, true});
        if (const char* folder = std::getenv("E999_HYBRID_SAVE"))
        {
            const std::filesystem::path out(folder);
            std::filesystem::create_directories(out);
            for (const auto& [name, image] : {std::pair{"maps", &maps}, std::pair{"hybrid", &hybrid}, std::pair{"off", &off}, std::pair{"maps_ao", &mapsAo},
                     std::pair{"hybrid_ao", &hybridAo}, std::pair{"maps_glossy", &mapsGlossy}, std::pair{"hybrid_glossy", &hybridGlossy}})
                SavePng(out / (std::string(name) + ".png"), image->pixels);
        }
        std::cout << "rays: " << hybrid.rays << hybridAo.rays << hybridGlossy.rays << ", maps vs hybrid " << MeanDifference(maps, hybrid) << "/255\n";
        Need(hybrid.rays && hybridAo.rays && hybridGlossy.rays, "hybrid frames did not trace rays");
        Need(!maps.rays && !off.rays, "hybrid off still traced rays");

        const DirectX::XMFLOAT3 lit{-1.0f, -0.5f, 1.6f}, boxShadow{-0.75f, -0.5f, 0.62f}, panelShadow{-2.5f, -0.5f, -0.8f}, boxTop{0, 0.5f, 0}, contact{0.56f, -0.5f, -0.1f}, open{1.2f, -0.5f, 1.0f};
        const double litMaps = Luminance(maps, camera, lit), litHybrid = Luminance(hybrid, camera, lit);
        const double topMaps = Luminance(maps, camera, boxTop), topHybrid = Luminance(hybrid, camera, boxTop);
        const double boxMaps = Luminance(maps, camera, boxShadow), boxHybrid = Luminance(hybrid, camera, boxShadow);
        const double panelMaps = Luminance(maps, camera, panelShadow), panelHybrid = Luminance(hybrid, camera, panelShadow);
        std::cout << "lit floor " << litMaps << " / " << litHybrid << ", box top " << topMaps << " / " << topHybrid
                  << ", box shadow " << boxMaps << " / " << boxHybrid << ", panel shadow " << panelMaps << " / " << panelHybrid << " (maps / hybrid)\n";
        Need(boxMaps < .6 * litMaps, "shadow map reference has no box shadow (test geometry)");
        Need(boxHybrid < .6 * litHybrid, "hybrid: the box casts no ray traced shadow");
        Need(panelHybrid < .6 * litHybrid, "hybrid: the alpha-masked panel lost its shadow-map shadow");
        Need(litHybrid > .93 * litMaps && topHybrid > .93 * topMaps, "hybrid: sunlit surfaces darker than with shadow maps (ray self-shadowing)");

        const double offDifference = MeanDifference(off, maps);
        std::cout << "hybrid pipeline with hybrid off vs raster: mean difference " << offDifference << "/255\n";
        Need(offDifference < 1.0, "hybrid pipeline with hybrid off differs from the raster image");

        const double openAo = Luminance(hybridAo, camera, open), contactAo = Luminance(hybridAo, camera, contact);
        const double openMapsAo = Luminance(mapsAo, camera, open), contactMapsAo = Luminance(mapsAo, camera, contact);
        std::cout << "AO contact / open: GTAO " << contactMapsAo << " / " << openMapsAo << ", RT AO " << contactAo << " / " << openAo << '\n';
        Need(contactMapsAo < .97 * openMapsAo, "GTAO reference does not darken the floor at the box (test geometry)");
        Need(contactAo < .9 * openAo, "hybrid: ray traced AO does not darken the floor at the box");

        const double reflection = MeanDifference(hybridGlossy, maps), screenReflection = MeanDifference(mapsGlossy, maps);
        std::cout << "glossy floor vs rough: SSR " << screenReflection << "/255, RT reflections " << reflection << "/255\n";
        Need(reflection > 1.0, "hybrid: glossy floor shows no reflections");
        // Off-screen reflection: a red bar above the view shows in the glossy floor only with ray traced hit shading.
        Camera low;
        low.LookAt({0, 1.2f, -2.5f}, {0, -0.5f, 0.5f});
        {
            const auto vp = low.GetViewProjection(1);
            DirectX::XMFLOAT4 clip;
            DirectX::XMStoreFloat4(&clip, DirectX::XMVector4Transform(DirectX::XMVectorSet(0, 2.6f, 4.25f, 1), DirectX::XMLoadFloat4x4(&vp)));
            Need(clip.w > 0 && clip.y / clip.w > 1, "test bar is on screen (test geometry)");
        }
        const Image ssrAbove = Render(low, {false, false, false, true, true});
        const Image rtAbove = Render(low, {true, true, false, true, true});
        if (const char* folder = std::getenv("E999_HYBRID_SAVE"))
        {
            SavePng(std::filesystem::path(folder) / "above_ssr.png", ssrAbove.pixels);
            SavePng(std::filesystem::path(folder) / "above_rt.png", rtAbove.pixels);
        }
        // Red excess over green over the whole image (the bar shows only as a band in the floor beside the box).
        auto redExcess = [](const Image& image)
        {
            double sum = 0;
            for (unsigned y = 0; y < Size; ++y)
                for (unsigned x = 0; x < Size; ++x)
                {
                    const auto* q = image.pixels.data() + (y * Size + x) * 4;
                    sum += double(q[0]) - double(q[1]);
                }
            return sum / (Size * Size);
        };
        const double ssrRed = redExcess(ssrAbove), rtRed = redExcess(rtAbove);
        std::cout << "red bar above the view in the floor: SSR " << ssrRed << ", RT hit shading " << rtRed << " (red minus green)\n";
        Need(rtRed > ssrRed + 5, "hybrid: reflections of objects off screen are missing (hit shading)");
        // Ray traced GI: the floor beside the box's sunlit red face takes red bounce light; open floor keeps its level.
        Options giOptions; giOptions.hybrid = giOptions.rays = giOptions.gi = true;
        const Image withGi = Render(camera, giOptions);
        if (const char* folder = std::getenv("E999_HYBRID_SAVE")) SavePng(std::filesystem::path(folder) / "hybrid_gi.png", withGi.pixels);
        auto redOver = [&](const Image& image, DirectX::XMFLOAT3 p)
        {
            const auto vp = camera.GetViewProjection(1);
            DirectX::XMFLOAT3 ndc;
            DirectX::XMStoreFloat3(&ndc, DirectX::XMVector3TransformCoord(DirectX::XMLoadFloat3(&p), DirectX::XMLoadFloat4x4(&vp)));
            const int cx = int((ndc.x * .5f + .5f) * Size), cy = int((.5f - ndc.y * .5f) * Size);
            double sum = 0;
            for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) { const auto* q = image.pixels.data() + ((cy + y) * Size + (cx + x)) * 4; sum += double(q[0]) - double(q[1]); }
            return sum / 25;
        };
        const DirectX::XMFLOAT3 besideBox{0.65f, -0.5f, 0.3f};
        const double redPlain = redOver(hybrid, besideBox), redGi = redOver(withGi, besideBox);
        const double openPlain = Luminance(hybrid, camera, lit), openGi = Luminance(withGi, camera, lit);
        std::cout << "GI: red bounce beside the box " << redPlain << " -> " << redGi << ", open floor " << openPlain << " -> " << openGi << '\n';
        Need(redGi > redPlain + 1.5, "hybrid GI: no colour bleeding from the sunlit red box");
        Need(openGi > 0.8 * openPlain && openGi < 1.25 * openPlain, "hybrid GI: open floor level changed too much");
        // Screen-space GI (raster without rays): the same red bounce from the box, found in the depth buffer.
        Options ssgiOptions; ssgiOptions.ssgi = true;
        Options plainOptions = ssgiOptions; plainOptions.screenGi = false;
        const Image ssgi = Render(camera, ssgiOptions), plain = Render(camera, plainOptions);
        if (const char* folder = std::getenv("E999_HYBRID_SAVE")) { SavePng(std::filesystem::path(folder) / "ssgi.png", ssgi.pixels); SavePng(std::filesystem::path(folder) / "ssgi_off.png", plain.pixels); }
        const double redSsgiOff = redOver(plain, besideBox), redSsgi = redOver(ssgi, besideBox);
        const double openSsgiOff = Luminance(plain, camera, lit), openSsgi = Luminance(ssgi, camera, lit);
        std::cout << "SSGI: red bounce beside the box " << redSsgiOff << " -> " << redSsgi << ", open floor " << openSsgiOff << " -> " << openSsgi << '\n';
        Need(redSsgi > redSsgiOff + 1.5, "screen-space GI: no colour bleeding from the sunlit red box");
        Need(openSsgi > 0.8 * openSsgiOff && openSsgi < 1.25 * openSsgiOff, "screen-space GI: open floor level changed too much");
        std::cout << "HybridRasterTests passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "HybridRasterTests failed: " << error.what() << '\n';
        return 1;
    }
}
