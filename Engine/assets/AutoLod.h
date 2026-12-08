#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace e999
{
    // Automatic raster LODs (meshoptimizer simplify) for static meshes without authored LODs.
    // Each level reuses the source vertices (index list only), so a LOD costs index memory alone.
    struct AutoLodLevel
    {
        std::vector<std::uint32_t> indices;
        // Largest screen size (pixels, the object's projected box) at which this level stays under
        // AutoLodErrorPixels of geometric error. Strictly descending across levels.
        float maximumPixelDiameter = 0;
    };
    constexpr std::size_t AutoLodMinimumTriangles = 256;
    constexpr float AutoLodErrorPixels = 0.75f;
    // vertices: stride bytes per vertex, position (3 floats) at positionOffset, normal (3) then uv (2) contiguous at
    // attributeOffset. Borders stay locked so neighbouring parts keep meeting. Returns no levels when simplifying
    // does not save at least a quarter of the triangles.
    std::vector<AutoLodLevel> BuildAutoLods(const void* vertices, std::size_t vertexCount, std::size_t stride,
        std::size_t positionOffset, std::size_t attributeOffset, const std::vector<std::uint32_t>& indices);
}
