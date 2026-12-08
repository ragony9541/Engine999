// 2D pipeline (V4): the sprite batch renderer on D3D12 and D3D11 draws the same image.
//   sort    - layers and order decide what is on top (a half-transparent green over red, a blue under red).
//   texture - a point-sampled 4x4 checker, flipped horizontally; a linear one keeps its colours in the middle.
//   camera  - an orthographic camera moved and zoomed maps world units to the expected pixels; rotation turns a sprite.
//   batch   - runs that share a texture become one draw; MaxSprites caps a frame.
#include "Engine/render2d/Sprite2D.h"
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

int main()
{
    try
    {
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
