#include "Sprite2D.h"
#include <algorithm>
#include <cmath>

namespace e999
{
    void Sprite2DFrame::Build(std::vector<Sprite2D>& sprites)
    {
        instances.clear();
        batches.clear();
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
            if (batches.empty() || batches.back().texture != sprite.texture || batches.back().pointSampling != sprite.pointSampling)
                batches.push_back({sprite.texture, sprite.pointSampling, std::uint32_t(instances.size()), 0});
            instances.push_back(sprite.instance);
            ++batches.back().count;
        }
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
