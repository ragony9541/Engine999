#pragma once
// 2D pipeline (V4): what one 2D frame draws, independent of the graphics API. A 2D scene is a list of sprites
// (textured quads with a pivot, rotation, UV rectangle and tint) sorted by sorting layer, then order in layer, then
// scene order; runs that share a texture and sampler become one instanced draw (Shaders/raster/Sprite2D.hlsl).
// D3D12Renderer2D and D3D11Renderer2D draw a Sprite2DFrame into the scene target; there is no lighting or depth.
#include <DirectXMath.h>
#include <cstdint>
#include <vector>

namespace e999
{
    class Texture;

    // GPU layout of one sprite (Sprite2D.hlsl struct Sprite, 64 bytes).
    struct SpriteInstance
    {
        float position[2]{};       // world position of the pivot
        float size[2]{1, 1};       // world width / height
        float pivot[2]{.5f, .5f};  // 0..1 inside the quad
        float rotation[2]{1, 0};   // cos, sin of the Z rotation
        float uv[4]{0, 0, 1, 1};   // u0 v0 u1 v1, image space (v down); u0 > u1 flips horizontally
        float color[4]{1, 1, 1, 1};// linear tint, alpha = opacity
    };
    static_assert(sizeof(SpriteInstance) == 64, "SpriteInstance must match Sprite2D.hlsl.");

    struct Sprite2D
    {
        const Texture* texture = nullptr; // null = plain colour quad
        bool pointSampling = false;       // pixel art: nearest texel, top mip only
        int layer = 0, order = 0;         // sorting layer, then order in layer (higher draws later, on top)
        SpriteInstance instance;
    };

    struct Sprite2DBatch
    {
        const Texture* texture = nullptr;
        bool pointSampling = false;
        std::uint32_t first = 0, count = 0;
    };

    struct Sprite2DFrame
    {
        // At most this many sprites per frame (16 MiB of instance data); the rest are dropped and counted.
        static constexpr std::size_t MaxSprites = 262144;
        float clear[4]{0, 0, 0, 1}; // linear clear colour
        DirectX::XMFLOAT4X4 viewProjection{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        float outputScale = 1;      // HDR paper white (1 on SDR targets)
        std::vector<SpriteInstance> instances;
        std::vector<Sprite2DBatch> batches;
        std::size_t dropped = 0;
        // Sorts (stable: equal layer and order keep their list order) and batches the sprites.
        void Build(std::vector<Sprite2D>& sprites);
    };

    // Orthographic 2D camera: centre, half the view height in world units, Z rotation in radians.
    struct Camera2D
    {
        float x = 0, y = 0, halfHeight = 5, rotation = 0;
        DirectX::XMFLOAT4X4 ViewProjection(float aspect) const;
        // World rectangle that contains the view (rotation included).
        void Bounds(float aspect, float& x0, float& y0, float& x1, float& y1) const;
        // Screen point (0..1, y down) to world.
        void ScreenToWorld(float aspect, float u, float v, float& x, float& y) const;
    };

    // sRGB 0..1 component to linear (tints and the background colour are picked in sRGB).
    float SrgbToLinear(float value);
}
