#include "Sprite2D.h"
#include <algorithm>
#include <cmath>

namespace e999
{
    void Sprite2DFrame::Build(std::vector<Sprite2D>& sprites, const std::vector<Sprite2D>* occluders)
    {
        instances.clear();
        batches.clear();
        occluderBatches.clear();
        dropped = 0;
        std::stable_sort(sprites.begin(), sprites.end(), [](const Sprite2D& a, const Sprite2D& b)
        {
            return a.layer != b.layer ? a.layer < b.layer : a.order < b.order;
        });
        const std::size_t count = std::min(sprites.size(), MaxSprites);
        dropped = sprites.size() - count;
        instances.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& sprite = sprites[i];
            const Texture* normal = lit && sprite.lit ? sprite.normal : nullptr;
            const bool spriteLit = lit && sprite.lit;
            if (batches.empty() || batches.back().texture != sprite.texture || batches.back().pointSampling != sprite.pointSampling ||
                batches.back().normal != normal || batches.back().lit != spriteLit)
                batches.push_back({sprite.texture, normal, sprite.pointSampling, spriteLit, std::uint32_t(instances.size()), 0});
            instances.push_back(sprite.instance);
            ++batches.back().count;
        }
        if (occluders && lit && shadowSize[0] && shadowSize[1])
            for (std::size_t i = 0; i < occluders->size() && instances.size() < 2 * MaxSprites; ++i)
            {
                const auto& sprite = (*occluders)[i];
                auto& list = occluderBatches;
                if (list.empty() || list.back().texture != sprite.texture || list.back().pointSampling != sprite.pointSampling)
                    list.push_back({sprite.texture, nullptr, sprite.pointSampling, false, std::uint32_t(instances.size()), 0});
                instances.push_back(sprite.instance);
                ++list.back().count;
            }
    }

    Sprite2DFrame::Constants Sprite2DFrame::BatchConstants(const Sprite2DBatch& batch, bool occluder) const
    {
        static_assert(sizeof(Constants) == 128, "Sprite2D.hlsl cbuffer Frame layout");
        Constants values{};
        values.viewProjection = occluder ? shadowViewProjection : viewProjection;
        values.baseInstance = batch.first;
        values.pointSampling = batch.pointSampling ? 1u : 0u;
        values.outputScale = outputScale;
        values.lit = !occluder && batch.lit ? 1u : 0u;
        values.lightCount = values.lit ? std::uint32_t(std::min(lights.size(), MaxLights)) : 0u;
        values.hasNormal = values.lit && batch.normal ? 1u : 0u;
        values.lightHeight = 1;
        values.penetration = .4f;
        for (int i = 0; i < 3; ++i) values.ambient[i] = ambient[i];
        if (shadowSize[0] && shadowSize[1] && !occluderBatches.empty())
            for (int i = 0; i < 4; ++i) values.shadowRect[i] = shadowRect[i];
        return values;
    }

    DirectX::XMFLOAT4X4 Camera2D::ViewProjection(float aspect) const
    {
        using namespace DirectX;
        const float height = std::max(halfHeight, 1e-4f) * 2;
        const auto view = XMMatrixTranslation(-x, -y, 0) * XMMatrixRotationZ(-rotation);
        const auto projection = XMMatrixOrthographicLH(height * std::max(aspect, 1e-4f), height, -1, 1);
        XMFLOAT4X4 result;
        XMStoreFloat4x4(&result, view * projection);
        return result;
    }

    void Camera2D::Bounds(float aspect, float& x0, float& y0, float& x1, float& y1) const
    {
        const float h = std::max(halfHeight, 1e-4f), w = h * std::max(aspect, 1e-4f);
        const float c = std::abs(std::cos(rotation)), s = std::abs(std::sin(rotation));
        const float ex = w * c + h * s, ey = w * s + h * c;
        x0 = x - ex; x1 = x + ex; y0 = y - ey; y1 = y + ey;
    }

    void Camera2D::ScreenToWorld(float aspect, float u, float v, float& wx, float& wy) const
    {
        const float h = std::max(halfHeight, 1e-4f), w = h * std::max(aspect, 1e-4f);
        const float lx = (u * 2 - 1) * w, ly = (1 - v * 2) * h;
        const float c = std::cos(rotation), s = std::sin(rotation);
        wx = x + lx * c - ly * s;
        wy = y + lx * s + ly * c;
    }

    float SrgbToLinear(float value)
    {
        value = std::clamp(value, 0.f, 1.f);
        return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f);
    }
}
