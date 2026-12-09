// 2D pipeline (V4): the sprite batch renderer on D3D12 and D3D11 draws the same image.
//   sort    - layers and order decide what is on top (a half-transparent green over red, a blue under red).
//   texture - a point-sampled 4x4 checker, flipped horizontally; a linear one keeps its colours in the middle.
//   camera  - an orthographic camera moved and zoomed maps world units to the expected pixels; rotation turns a sprite.
//   batch   - runs that share a texture become one draw; MaxSprites caps a frame.
//   project - (argument: the Platformer2D template) project formats 14 / 15 and .e999tilemap files round-trip, 2D nodes
//             spawn on z = 0, tile strokes undo, one-way tiles (CPU physics), 9-slice and parallax.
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

    std::vector<unsigned char> RenderD3D12(unsigned& draws)
    {
        D3D12Device device;
        D3D12CommandContext context(device);
        auto checker = std::make_shared<Texture>(device, context, 4, 4, Checker());
        D3D12Renderer2D renderer(device, context);
        const auto frame = MakeFrame(checker.get());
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

    std::vector<unsigned char> RenderD3D11(unsigned& draws)
    {
        D3D11Device device(true);
        D3D11Context context(device);
        auto checker = std::make_shared<Texture>(device, context, 4, 4, Checker());
        D3D11Renderer2D renderer(device, context);
        const auto frame = MakeFrame(checker.get());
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
        std::cout << "Render2DTests passed (D3D12 / D3D11 difference " << difference << ", " << draws12 << " draws)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Render2DTests failed: " << error.what() << '\n';
        return 1;
    }
}
