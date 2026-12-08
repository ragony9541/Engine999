#include "AutoLod.h"
#include "meshoptimizer.h"
#include <algorithm>

namespace e999
{
    std::vector<AutoLodLevel> BuildAutoLods(const void* vertices, std::size_t vertexCount, std::size_t stride,
        std::size_t positionOffset, std::size_t attributeOffset, const std::vector<std::uint32_t>& indices)
    {
        std::vector<AutoLodLevel> levels;
        if (!vertices || !vertexCount || indices.size() % 3 || indices.size() / 3 < AutoLodMinimumTriangles) return levels;
        const auto* bytes = static_cast<const unsigned char*>(vertices);
        const auto* positions = reinterpret_cast<const float*>(bytes + positionOffset);
        const auto* attributes = reinterpret_cast<const float*>(bytes + attributeOffset);
        // normal xyz, uv: normals keep the shading, uvs the texture seams' placement.
        const float weights[5] = {0.5f, 0.5f, 0.5f, 0.25f, 0.25f};
        // Relative error (of the mesh extent) at which a level is no longer worth keeping.
        constexpr float MaximumError = 0.05f;
        // Each level simplifies the previous one to half (cost ~1.75x one pass instead of 3x); its error is the sum
        // of the steps' errors, an upper bound of the distance to the source surface.
        const std::vector<std::uint32_t>* source = &indices;
        float previousDiameter = 0, totalError = 0;
        levels.reserve(3); // source points into levels
        for (int step = 0; step < 3; ++step)
        {
            const std::size_t sourceCount = source->size();
            const std::size_t target = std::max<std::size_t>(sourceCount / 2 / 3 * 3, 3);
            AutoLodLevel level;
            level.indices.resize(sourceCount);
            float error = 0;
            const std::size_t count = meshopt_simplifyWithAttributes(level.indices.data(), source->data(), sourceCount,
                positions, vertexCount, stride, attributes, stride, weights, 5, nullptr, target, MaximumError - totalError,
                meshopt_SimplifyLockBorder, &error);
            // Too little saved (locked borders, already minimal) or nothing left.
            if (count < 3 || count * 4 > sourceCount * 3) break;
            level.indices.resize(count);
            level.indices.shrink_to_fit(); // source triangle order kept (spatial runs for raster cluster culling)
            totalError += error;
            const float diameter = AutoLodErrorPixels / std::max(totalError, 1e-5f);
            if (!levels.empty() && !(diameter < previousDiameter)) break; // thresholds must fall strictly
            level.maximumPixelDiameter = diameter;
            previousDiameter = diameter;
            levels.push_back(std::move(level));
            source = &levels.back().indices;
            if (totalError >= MaximumError) break;
        }
        return levels;
    }
}
