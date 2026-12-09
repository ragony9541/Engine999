// 2D pipeline (V4): the sprite batch renderer on D3D12 and D3D11 draws the same image.
//   sort    - layers and order decide what is on top (a half-transparent green over red, a blue under red).
//   texture - a point-sampled 4x4 checker, flipped horizontally; a linear one keeps its colours in the middle.
//   camera  - an orthographic camera moved and zoomed maps world units to the expected pixels; rotation turns a sprite.
//   batch   - runs that share a texture become one draw; MaxSprites caps a frame.
//   project - (argument: the Platformer2D template) project formats 14 / 15 and .e999tilemap files round-trip, 2D nodes
//             spawn on z = 0, tile strokes undo, one-way tiles (CPU physics), 9-slice and parallax, format 16 2D lighting
//             settings and the lights / shadow casters Scene2DBuilder collects.
//   lighting - ambient plus a point light with falloff, a wall that throws a shadow, an unlit sprite, normal maps facing
//             towards and away from the light; D3D12 and D3D11 agree.
#include "Engine/render2d/Sprite2D.h"
#include "Engine/render2d/Tilemap.h"
#include "Engine/render2d/Scene2D.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/physics/PhysicsWorld.h"
#include <algorithm>
#include <fstream>
#include "Engine/render2d/D3D11Renderer2D.h"
#include "Engine/render2d/D3D12Renderer2D.h"
#include "Engine/renderer/D3D11/D3D11Context.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Texture.h"
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace e999;
using Microsoft::WRL::ComPtr;

namespace
{
    constexpr UINT Size = 128;
    void Need(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }
    void Check(HRESULT result, const char* what) { if (FAILED(result)) throw std::runtime_error(std::string(what) + " failed."); }

    // 4x4 checker: white / black, with the top-left texel red so a flip is visible.
    std::vector<std::uint8_t> Checker()
    {
        std::vector<std::uint8_t> rgba(4 * 4 * 4);
        for (unsigned y = 0; y < 4; ++y)
            for (unsigned x = 0; x < 4; ++x)
            {
                const std::uint8_t v = (x + y) % 2 ? 0 : 255;
                auto* p = &rgba[(y * 4 + x) * 4];
                p[0] = p[1] = p[2] = v; p[3] = 255;
            }
        rgba[0] = 255; rgba[1] = 0; rgba[2] = 0;
        return rgba;
    }

    Sprite2D Quad(float x, float y, float w, float h, std::array<float, 4> color, int layer, int order, const Texture* texture = nullptr)
    {
        Sprite2D s;
        s.texture = texture; s.layer = layer; s.order = order;
        s.instance.position[0] = x; s.instance.position[1] = y;
        s.instance.size[0] = w; s.instance.size[1] = h;
        for (int i = 0; i < 4; ++i) s.instance.color[i] = color[i];
        return s;
    }

    // World: the camera shows x, y in -8..8 (half height 8 on a square target): 8 pixels per unit.
    Sprite2DFrame MakeFrame(const Texture* checker)
    {
        std::vector<Sprite2D> sprites;
        sprites.push_back(Quad(-4, 4, 6, 6, {0, 1, 0, .5f}, 1, 0));            // green, half transparent, on top of red
        sprites.push_back(Quad(-4, 4, 6, 6, {1, 0, 0, 1}, 0, 5));              // red
        sprites.push_back(Quad(-4, 4, 10, 10, {0, 0, 1, 1}, 0, -1));           // blue, under red
        auto point = Quad(4, 4, 4, 4, {1, 1, 1, 1}, 0, 0, checker);            // 4x4 checker at 8 px per texel
        point.pointSampling = true;
        point.instance.uv[0] = 1; point.instance.uv[2] = 0;                    // flipped horizontally
        sprites.push_back(point);
        auto smooth = Quad(4, -4, 4, 4, {1, 1, 1, 1}, 0, 0, checker);
        sprites.push_back(smooth);
        auto turned = Quad(-4, -4, 6, 1, {1, 1, 0, 1}, 0, 0);                  // yellow bar turned 90 degrees
        turned.instance.rotation[0] = 0; turned.instance.rotation[1] = 1;
        sprites.push_back(turned);
        Sprite2DFrame frame;
        frame.clear[0] = SrgbToLinear(.2f); frame.clear[1] = SrgbToLinear(.3f); frame.clear[2] = SrgbToLinear(.4f); frame.clear[3] = 1;
        Camera2D camera;
        camera.x = 0; camera.y = 0; camera.halfHeight = 8;
        frame.viewProjection = camera.ViewProjection(1);
        frame.Build(sprites);
        return frame;
    }

    // Lit frame: a white floor over the view, ambient 0.1, a white point light at (-4, 0) with range 8 and a wall
    // (occluder only, x 0..1, y -2..2). An unlit white sprite at (6, 6); 1 x 1 sprites with normal maps at (-7, 0)
    // (facing away from the light, -X) and (-1, 3) (flat).
    struct Textures { const Texture* checker; const Texture* away; const Texture* flat; };
    Sprite2DFrame MakeLitFrame(const Textures& textures)
    {
        std::vector<Sprite2D> sprites, occluders;
        sprites.push_back(Quad(0, 0, 16, 16, {1, 1, 1, 1}, 0, 0));
        auto unlit = Quad(6, 6, 2, 2, {1, 1, 1, 1}, 1, 0);
        unlit.lit = false;
        sprites.push_back(unlit);
        auto away = Quad(-7, 0, 1, 1, {1, 1, 1, 1}, 1, 1);
        away.normal = textures.away;
        sprites.push_back(away);
        auto flat = Quad(-1, 3, 1, 1, {1, 1, 1, 1}, 1, 2);
        flat.normal = textures.flat;
        sprites.push_back(flat);
        occluders.push_back(Quad(.5f, 0, 1, 4, {1, 1, 1, 1}, 0, 0));
        Sprite2DFrame frame;
        frame.clear[3] = 1;
        Camera2D camera;
        camera.halfHeight = 8;
        frame.viewProjection = camera.ViewProjection(1);
        frame.lit = true;
        frame.ambient[0] = frame.ambient[1] = frame.ambient[2] = .1f;
        Light2D light;
        light.position[0] = -4; light.range = 8;
        frame.lights.push_back(light);
        const float rect[4]{-16, -16, 16, 16};
        std::copy(rect, rect + 4, frame.shadowRect);
        frame.shadowSize[0] = frame.shadowSize[1] = 512;
        DirectX::XMStoreFloat4x4(&frame.shadowViewProjection, DirectX::XMMatrixOrthographicOffCenterLH(-16, 16, -16, 16, -1, 1));
        frame.Build(sprites, &occluders);
        return frame;
    }

    std::vector<std::uint8_t> Pixel(std::uint8_t r, std::uint8_t g, std::uint8_t b) { return {r, g, b, 255}; }

    std::vector<unsigned char> RenderD3D12(unsigned& draws, bool lit = false)
    {
        D3D12Device device;
        D3D12CommandContext context(device);
        auto checker = std::make_shared<Texture>(device, context, 4, 4, Checker());
        auto away = std::make_shared<Texture>(device, context, 1, 1, Pixel(0, 128, 128), TextureColorSpace::Linear);
        auto flat = std::make_shared<Texture>(device, context, 1, 1, Pixel(128, 128, 255), TextureColorSpace::Linear);
        D3D12Renderer2D renderer(device, context);
        const auto frame = lit ? MakeLitFrame({checker.get(), away.get(), flat.get()}) : MakeFrame(checker.get());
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
        // Three frames: both slots are used and reused.
        for (int i = 0; i < 3; ++i)
            context.RenderCustom(target.Get(), [&](ID3D12GraphicsCommandList* list, unsigned slot) { renderer.Record(list, slot, rtv, false, Size, Size, frame); });
        context.WaitForGpu();
        draws = renderer.LastDrawCalls();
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

    std::vector<unsigned char> RenderD3D11(unsigned& draws, bool lit = false)
    {
        D3D11Device device(true);
        D3D11Context context(device);
        auto checker = std::make_shared<Texture>(device, context, 4, 4, Checker());
        auto away = std::make_shared<Texture>(device, context, 1, 1, Pixel(0, 128, 128), TextureColorSpace::Linear);
        auto flat = std::make_shared<Texture>(device, context, 1, 1, Pixel(128, 128, 255), TextureColorSpace::Linear);
        D3D11Renderer2D renderer(device, context);
        const auto frame = lit ? MakeLitFrame({checker.get(), away.get(), flat.get()}) : MakeFrame(checker.get());
        D3D11_TEXTURE2D_DESC desc{}; desc.Width = desc.Height = Size; desc.MipLevels = desc.ArraySize = 1; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        desc.SampleDesc.Count = 1; desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> target; Check(device.GetDevice()->CreateTexture2D(&desc, nullptr, &target), "D3D11 target");
        ComPtr<ID3D11RenderTargetView> rtv; Check(device.GetDevice()->CreateRenderTargetView(target.Get(), nullptr, &rtv), "D3D11 RTV");
        for (int i = 0; i < 3; ++i) renderer.Draw(rtv.Get(), Size, Size, frame);
        draws = renderer.LastDrawCalls();
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging; Check(device.GetDevice()->CreateTexture2D(&desc, nullptr, &staging), "D3D11 staging");
        device.GetContext()->CopyResource(staging.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{}; Check(device.GetContext()->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "D3D11 map");
        std::vector<unsigned char> pixels(Size * Size * 4);
        for (unsigned y = 0; y < Size; ++y)
            std::memcpy(pixels.data() + y * Size * 4, static_cast<unsigned char*>(mapped.pData) + y * mapped.RowPitch, Size * 4);
        device.GetContext()->Unmap(staging.Get(), 0);
        ComPtr<ID3D11InfoQueue> messages;
        if (SUCCEEDED(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages))))
            for (UINT64 i = 0; i < messages->GetNumStoredMessagesAllowedByRetrievalFilter(); ++i)
            {
                SIZE_T length = 0;
                messages->GetMessage(i, nullptr, &length);
                std::vector<char> storage(length);
                auto* message = reinterpret_cast<D3D11_MESSAGE*>(storage.data());
                messages->GetMessage(i, message, &length);
                Need(message->Severity > D3D11_MESSAGE_SEVERITY_ERROR, std::string("D3D11 debug layer: ") + std::string(message->pDescription, message->DescriptionByteLength));
            }
        return pixels;
    }

    // World point to pixel (8 px per unit, y up).
    std::array<int, 3> At(const std::vector<unsigned char>& pixels, float x, float y)
    {
        const unsigned px = unsigned((x + 8) * 8), py = unsigned((8 - y) * 8);
        const auto* p = &pixels[(py * Size + px) * 4];
        return {p[0], p[1], p[2]};
    }
    bool Near(std::array<int, 3> a, std::array<int, 3> b, int tolerance = 6)
    {
        for (int i = 0; i < 3; ++i) if (std::abs(a[i] - b[i]) > tolerance) return false;
        return true;
    }
    std::string Text(std::array<int, 3> c) { return std::to_string(c[0]) + "," + std::to_string(c[1]) + "," + std::to_string(c[2]); }

    // One-way tiles: a box dropped from above rests on the platform; a box starting inside it from below falls through
    // to the solid floor.
    void OneWayPhysics(const std::filesystem::path& folder)
    {
        {
            std::ofstream out(folder / "Assets" / "OneWay.e999tilemap", std::ios::binary);
            out << "E999TILEMAP 1\ntileset \"\"\ntile 16 16\nsize 3 5\nsolid 0\noneway 1\ndata\n-1 -1 -1\n1 1 1\n-1 -1 -1\n-1 -1 -1\n0 0 0\n";
        }
        ProjectDocument doc;
        doc.Empty();
        doc.SetScene2D(true);
        doc.session.assetRoot = folder;
        const std::array<float, 3> origin{0, 0, 0}, above{.5f, .5f, 0}, inside{2.5f, -1.8f, 0};
        doc.AddNode(10, &origin);
        doc.session.objects.back().tilemap = "Assets/OneWay.e999tilemap";
        doc.session.objects.back().body = BodyType::Static;
        doc.AddNode(9, &above);
        const auto landing = doc.session.objects.back().id;
        doc.AddNode(9, &inside);
        const auto rising = doc.session.objects.back().id;
        for (auto id : {landing, rising})
        {
            auto& box = *doc.Find(id);
            box.scale = {.5f, .5f, 1};
            box.body = BodyType::Dynamic;
        }
        PhysicsWorld physics;
        doc.session.playing = true;
        for (int i = 0; i < 240; ++i) physics.Step(doc.session, 1.0 / 60);
        const float landed = doc.Find(landing)->position[1], fell = doc.Find(rising)->position[1];
        Need(std::abs(landed + .75f) < .06f, "box on a one-way platform at y " + std::to_string(landed) + " (expected -0.75)");
        Need(std::abs(fell + 3.75f) < .06f, "box below a one-way platform at y " + std::to_string(fell) + " (expected -3.75, on the floor)");
        std::cout << "One-way platform physics passed (" << (physics.UsesGpu() ? "GPU" : "CPU") << ").\n";
    }

    // 9-slice: borders of 4 px at 16 px per unit stay 0.25 units while a 4 x 2 sprite stretches its centre. Parallax 0
    // keeps a sprite fixed on screen (moved by the camera position).
    void SliceAndParallax(const std::filesystem::path& root)
    {
        D3D12Device device;
        D3D12CommandContext context(device);
        ProjectDocument doc;
        doc.Empty();
        doc.SetScene2D(true);
        doc.session.assetRoot = root;
        const std::array<float, 3> origin{0, 0, 0}, corner{1, 1, 0};
        doc.AddNode(9, &origin);
        auto& panel = doc.session.objects.back();
        panel.albedo = "Assets/Sprites/Tiles.png";
        panel.scale = {4, 2, 1};
        panel.slice = {4, 4, 4, 4};
        doc.AddNode(9, &corner);
        doc.session.objects.back().parallax = {0, 0};
        Scene2DBuilder builder;
        std::vector<Sprite2D> sprites;
        builder.Build(device, context, doc.session, {0, 0, 20, 10}, 0, sprites);
        Need(builder.LastError().empty(), "2D build: " + builder.LastError());
        Need(sprites.size() == 10, "9-slice pieces + parallax sprite: " + std::to_string(sprites.size()));
        const auto& bottomLeft = sprites[6].instance; // rows top to bottom, columns left to right
        Need(std::abs(bottomLeft.position[0] + 2) < 1e-4f && std::abs(bottomLeft.position[1] + 1) < 1e-4f && std::abs(bottomLeft.size[0] - .25f) < 1e-4f && std::abs(bottomLeft.size[1] - .25f) < 1e-4f, "9-slice bottom-left corner");
        const auto& centre = sprites[4].instance;
        const float width = float(sprites[4].texture->Width());
        Need(std::abs(centre.size[0] - 3.5f) < 1e-4f && std::abs(centre.size[1] - 1.5f) < 1e-4f && std::abs(centre.uv[0] - 4 / width) < 1e-5f, "9-slice centre");
        const auto& fixed = sprites[9].instance;
        Need(std::abs(fixed.position[0] - 11) < 1e-4f && std::abs(fixed.position[1] - 6) < 1e-4f, "parallax 0 follows the camera");
        std::cout << "9-slice / parallax passed.\n";
    }

    // Linear light to the sRGB byte the target stores.
    int Srgb(float linear)
    {
        linear = std::clamp(linear, 0.f, 1.f);
        return int(std::lround(255 * (linear <= .0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1 / 2.4f) - .055f)));
    }
    float Falloff(float distance, float range) { const float f = 1 - distance * distance / (range * range); return f * f; }

    void CheckLitImage(const std::vector<unsigned char>& image, const char* api)
    {
        const std::string where = std::string(" (") + api + ")";
        const int ambient = Srgb(.1f), six = Srgb(.1f + Falloff(6, 8)), three = Srgb(.1f + Falloff(3, 8));
        const auto check = [&](float x, float y, int expected, const char* what, int tolerance = 8)
        {
            const auto c = At(image, x, y);
            Need(Near(c, {expected, expected, expected}, tolerance), std::string(what) + " " + Text(c) + " expected " + std::to_string(expected) + where);
        };
        check(-4 + .01f, .01f, 255, "at the light");
        check(-4 + .06f, -3 + .06f, three, "3 units from the light");
        check(-4 + .06f, 6 - .06f, six, "6 units, open");
        check(2 + .06f, .06f, ambient, "6 units, behind the wall");
        check(7.5f, -7.5f, ambient, "out of range");
        check(6, 6, 255, "unlit sprite");
        check(-7, 0, ambient, "normal map facing away from the light");
        check(-1, 3, Srgb(.1f + Falloff(std::hypot(3.f, 3.f), 8)), "flat normal map", 10);
    }

    // Scene2DBuilder lighting: a point light and a spot light are collected, a light far away is not, a shadow-casting
    // tilemap gives occluders over the grown view; ambient and lit2D / shadow2D round-trip in format 16.
    void LightingProject(const std::filesystem::path& file)
    {
        D3D12Device device;
        D3D12CommandContext context(device);
        ProjectDocument doc;
        doc.Load(file);
        doc.session.assetRoot = file.parent_path();
        Scene2DBuilder builder;
        std::vector<Sprite2D> sprites, occluders;
        Sprite2DFrame frame;
        const std::array<float, 4> view{0, 0, 16, 12};
        builder.Build(device, context, doc.session, view, 0, sprites, &frame, &occluders);
        Need(!frame.lit && frame.lights.empty() && occluders.empty(), "template without lights is unlit");
        const std::array<float, 3> close{8, 6, 0}, distant{500, 6, 0};
        doc.AddNode(4, &close);
        Need(doc.session.objects.back().position[2] == 0 && doc.session.objects.back().lightRange == 6, "2D point light defaults");
        doc.AddNode(5, &close);
        doc.AddNode(4, &distant);
        doc.session.ambient2D = {.2f, .25f, .3f};
        for (auto& o : doc.session.objects)
        {
            if (o.name == "Level") o.shadow2D = true;
            if (o.name == "Cloud") o.lit2D = false;
        }
        builder.Build(device, context, doc.session, view, 0, sprites, &frame, &occluders);
        Need(builder.LastError().empty(), "lit 2D build: " + builder.LastError());
        Need(frame.lit && frame.lights.size() == 2 && builder.LastStats().lights == 2, "lights near the view: " + std::to_string(frame.lights.size()));
        Need(frame.lights[1].spot == 1 && std::abs(frame.lights[1].direction[0] - 1) < 1e-4f, "spot light points along +X");
        Need(!occluders.empty() && frame.shadowSize[0] > 0 && frame.shadowRect[0] < view[0] && frame.shadowRect[2] > view[2], "tilemap shadow casters");
        Need(std::abs(frame.ambient[0] - SrgbToLinear(.2f)) < 1e-5f, "ambient is linear");
        const bool cloudUnlit = std::any_of(sprites.begin(), sprites.end(), [](const Sprite2D& s) { return !s.lit; });
        Need(cloudUnlit, "unlit cloud sprites");
        const auto text = doc.Serialize();
        Need(text.rfind("E999STUDIO 16\n", 0) == 0, "lighting settings are not written as format 16");
        ProjectDocument again;
        again.LoadText(text, file);
        Need(again.session.objects == doc.session.objects && again.session.ambient2D == doc.session.ambient2D && again.Serialize() == text, "format 16 round trip");
        // E999_LIT_SAVE=<file in a copy of the template folder>: also writes a lit night version for a look check.
        if (const char* save = std::getenv("E999_LIT_SAVE"))
        {
            doc.session.ambient2D = {.18f, .2f, .32f};
            for (float x : {3.f, 14.f, 24.f, 36.f})
            {
                const std::array<float, 3> at{x, 3, 0};
                doc.AddNode(4, &at);
                doc.session.objects.back().lightRange = 7;
            }
            doc.Save(std::filesystem::u8path(save));
        }
        std::cout << "2D lighting project checks passed.\n";
    }

    void CheckImage(const std::vector<unsigned char>& image, const char* api)
    {
        const std::string where = std::string(" (") + api + ")";
        const auto background = At(image, 7.5f, -7.5f);
        Need(Near(background, {51, 77, 102}), "background colour " + Text(background) + where);
        // Half green over red: linear (0.5, 0.5, 0) -> sRGB 188.
        const auto mixed = At(image, -4, 4);
        Need(Near(mixed, {188, 188, 0}), "green over red " + Text(mixed) + where);
        const auto blue = At(image, -8.5f + 1, 4);
        Need(Near(blue, {0, 0, 255}), "blue below red " + Text(blue) + where);
        // Flipped checker: the red texel (image top-left) is now at the top right of the sprite (x 5..6, y 5..6).
        const auto red = At(image, 5.5f, 5.5f);
        Need(Near(red, {255, 0, 0}), "flipped point-sampled red texel " + Text(red) + where);
        const auto white = At(image, 4.5f, 5.5f), black = At(image, 3.5f, 5.5f);
        Need(Near(white, {0, 0, 0}) || Near(white, {255, 255, 255}), "point-sampled texel " + Text(white) + where);
        Need(!Near(white, black, 100), "point-sampled checker lost its contrast" + where);
        // Turned bar: 6 long along Y, 1 wide along X.
        const auto bar = At(image, -4, -6.5f), beside = At(image, -6.5f, -4);
        Need(Near(bar, {255, 255, 0}), "rotated sprite " + Text(bar) + where);
        Need(Near(beside, {51, 77, 102}), "rotated sprite still horizontal " + Text(beside) + where);
    }
}

int main(int argc, char** argv)
{
    try
    {
        // Project format 14 and tilemaps (CPU only).
        if (argc > 1)
        {
            const std::filesystem::path file = std::filesystem::u8path(argv[1]);
            ProjectDocument project;
            project.Load(file);
            const auto& s = project.session;
            Need(s.scene2D && std::abs(s.background[2] - .95f) < 1e-4f, "template is not a 2D scene");
            const AuthoringObject* player = nullptr; const AuthoringObject* level = nullptr; const AuthoringObject* camera = nullptr; unsigned coins = 0;
            for (const auto& o : s.objects)
            {
                if (o.name == "Player") player = &o;
                if (o.name == "Level") level = &o;
                if (o.primitive == 6 && o.primaryCamera) camera = &o;
                if (o.name.rfind("Coin", 0) == 0) ++coins;
            }
            Need(player && player->primitive == 9 && player->spriteColumns == 4 && player->spriteRows == 2 && player->sortLayer == 10 && player->script == "Player.rb", "template player");
            Need(level && level->primitive == 10 && level->body == BodyType::Static && level->tilemap == "Assets/Tilemaps/Level.e999tilemap", "template level");
            Need(camera && camera->orthoSize == 6 && camera->position[2] == -10 && coins == 10, "template camera / coins");
            const auto text = project.Serialize();
            Need(text.rfind("E999STUDIO 15\n", 0) == 0, "2D project with parallax is not written as format 15");
            const auto cloud = std::find_if(s.objects.begin(), s.objects.end(), [](const AuthoringObject& o) { return o.name == "Cloud"; });
            Need(cloud != s.objects.end() && cloud->parallax[0] == .4f && player->parallax[0] == 1 && !player->Sliced(), "template parallax");
            ProjectDocument again;
            again.LoadText(text, file);
            Need(again.session.objects == s.objects && again.session.scene2D && again.session.background == s.background && again.Serialize() == text, "format 15 round trip");
            {
                // Without parallax / 9-slice the project stays format 14 (older V4 builds read it).
                ProjectDocument plain;
                plain.LoadText(text, file);
                for (auto& o : plain.session.objects) o.parallax = {1, 1};
                Need(plain.Serialize().rfind("E999STUDIO 14\n", 0) == 0, "plain 2D project is not format 14");
            }
            const auto map = TilemapData::Load(file.parent_path() / level->tilemap);
            Need(map.columns == 84 && map.rows == 16 && map.Solid(12, 9) && !map.Solid(30, 9) && map.At(0, 0) == -1, "template tilemap");
            Need(map.At(19, 6) == 3 && map.OneWay(19, 6) && !map.Solid(19, 6) && !map.SolidRuns(true).empty(), "template planks are one-way");
            const auto reparsed = TilemapData::Parse(map.Serialize());
            Need(reparsed.tiles == map.tiles && reparsed.solid == map.solid && reparsed.oneWay == map.oneWay && reparsed.tileset == map.tileset && !reparsed.SolidRuns().empty(), "tilemap round trip");
            bool rejected = false;
            try { TilemapData::Parse("E999TILEMAP 1\nsize 2 1\ndata\n0\n"); } catch (const std::exception&) { rejected = true; }
            Need(rejected, "short tilemap data accepted");
            // New 2D nodes: a spawn point keeps x / y and moves to z = 0 (cameras to z = -10, unrotated).
            ProjectDocument fresh;
            fresh.Empty();
            fresh.SetScene2D(true);
            const std::array<float, 3> at{ 2, 3, 7 }, turn{ .3f, .2f, .1f };
            fresh.AddNode(9, &at);
            Need(fresh.session.objects.back().position == std::array<float, 3>{ 2, 3, 0 }, "sprite spawn z");
            fresh.AddNode(6, &at, &turn);
            Need(fresh.session.objects.back().position == std::array<float, 3>{ 2, 3, -10 } && fresh.session.objects.back().rotation == std::array<float, 3>{ 0, 0, 0 }, "2D camera spawn");
            // Tile painting undo: a file step writes the text before on Undo and after on Redo.
            const auto folder = std::filesystem::temp_directory_path() / "E999Render2DTests";
            std::filesystem::create_directories(folder / "Assets");
            {
                const std::string before = "E999TILEMAP 1\ntileset \"\"\ntile 16 16\nsize 1 1\nsolid 0\ndata\n-1\n", after = "E999TILEMAP 1\ntileset \"\"\ntile 16 16\nsize 1 1\nsolid 0\ndata\n0\n";
                const auto path = folder / "Assets" / "Paint.e999tilemap";
                auto write = [&](const std::string& value) { std::ofstream out(path, std::ios::binary); out << value; };
                auto read = [&] { std::ifstream in(path, std::ios::binary); return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()); };
                ProjectDocument painted;
                painted.Empty();
                painted.session.assetRoot = folder;
                write(after);
                painted.CommitFile("Assets/Paint.e999tilemap", before, after);
                painted.Undo();
                Need(read() == before, "tile stroke undo");
                painted.Redo();
                Need(read() == after, "tile stroke redo");
            }
            std::cout << "Project format 15 / tilemap / paint undo checks passed.\n";
            OneWayPhysics(folder);
            SliceAndParallax(file.parent_path());
            LightingProject(file);
        }
        // Batching: sort is stable, runs of one texture merge, the cap drops the rest.
        {
            std::vector<Sprite2D> sprites;
            for (int i = 0; i < 10; ++i) sprites.push_back(Quad(float(i), 0, 1, 1, {1, 1, 1, 1}, i % 2, 0));
            Sprite2DFrame frame;
            frame.Build(sprites);
            Need(frame.batches.size() == 1 && frame.batches[0].count == 10, "one texture is one batch");
            Need(frame.instances[0].position[0] == 0 && frame.instances[4].position[0] == 8 && frame.instances[5].position[0] == 1, "stable sort by layer");
            Camera2D camera; camera.x = 3; camera.y = -2; camera.halfHeight = 4;
            float x0, y0, x1, y1; camera.Bounds(2, x0, y0, x1, y1);
            Need(std::abs(x0 + 5) < 1e-4f && std::abs(x1 - 11) < 1e-4f && std::abs(y0 + 6) < 1e-4f && std::abs(y1 - 2) < 1e-4f, "camera bounds");
            float wx, wy; camera.ScreenToWorld(2, 1, 0, wx, wy);
            Need(std::abs(wx - 11) < 1e-4f && std::abs(wy - 2) < 1e-4f, "screen to world");
        }
        unsigned draws12 = 0, draws11 = 0;
        const auto d3d12 = RenderD3D12(draws12);
        const auto d3d11 = RenderD3D11(draws11);
        CheckImage(d3d12, "D3D12");
        CheckImage(d3d11, "D3D11");
        Need(draws12 == draws11 && draws12 == 4, "draw calls " + std::to_string(draws12) + " / " + std::to_string(draws11) + " (expected 4 batches)");
        double difference = 0;
        for (std::size_t i = 0; i < d3d12.size(); ++i) if (i % 4 != 3) difference += std::abs(int(d3d12[i]) - int(d3d11[i]));
        difference /= double(Size * Size * 3);
        Need(difference < .5, "D3D11 2D image differs from D3D12 by " + std::to_string(difference));
        unsigned lit12 = 0, lit11 = 0;
        const auto litD3D12 = RenderD3D12(lit12, true);
        const auto litD3D11 = RenderD3D11(lit11, true);
        CheckLitImage(litD3D12, "D3D12");
        CheckLitImage(litD3D11, "D3D11");
        Need(lit12 == lit11 && lit12 == 5, "lit draw calls " + std::to_string(lit12) + " / " + std::to_string(lit11) + " (expected 1 occluder + 4 sprite batches)");
        double litDifference = 0;
        for (std::size_t i = 0; i < litD3D12.size(); ++i) if (i % 4 != 3) litDifference += std::abs(int(litD3D12[i]) - int(litD3D11[i]));
        litDifference /= double(Size * Size * 3);
        Need(litDifference < .5, "D3D11 lit 2D image differs from D3D12 by " + std::to_string(litDifference));
        std::cout << "Render2DTests passed (D3D12 / D3D11 difference " << difference << ", lit " << litDifference << ", " << draws12 << " draws)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Render2DTests failed: " << error.what() << '\n';
        return 1;
    }
}
