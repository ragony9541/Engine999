#pragma once

#include <DirectXMath.h>
#include <algorithm>
#include <cstddef>
#include <vector>

namespace e999
{
    enum class LightType { Point, Spot };

    struct Light
    {
        LightType type = LightType::Point;
        DirectX::XMFLOAT3 position{0, 0, 0};
        DirectX::XMFLOAT3 color{1, 1, 1};
        DirectX::XMFLOAT3 direction{0, 0, 1};
        float intensity = 10.0f;
        float range = 6.0f;
        float innerAngle = 18.0f;
        float outerAngle = 28.0f;
        bool enabled = true;
        bool castsShadow = true;
    };

    // The raster renderer keeps a fixed-size light table while RT consumes every
    // light. Picks up to `limit` enabled lights by estimated contribution at the
    // viewer (power over squared distance). The sort is stable so equal scores
    // keep scene order and the selection does not flicker between frames.
    inline std::vector<const Light*> SelectImportantLights(const std::vector<Light>& lights, const DirectX::XMFLOAT3& viewer, std::size_t limit)
    {
        std::vector<std::pair<float, const Light*>> ranked;
        ranked.reserve(lights.size());
        for (const auto& light : lights)
        {
            if (!light.enabled) continue;
            const float dx = light.position.x - viewer.x, dy = light.position.y - viewer.y, dz = light.position.z - viewer.z;
            const float power = light.intensity * std::max(light.color.x, std::max(light.color.y, light.color.z));
            ranked.push_back({power / std::max(dx * dx + dy * dy + dz * dz, 1.0f), &light});
        }
        std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<const Light*> selected;
        for (std::size_t i = 0; i < ranked.size() && i < limit; ++i) selected.push_back(ranked[i].second);
        return selected;
    }
}
