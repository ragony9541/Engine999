#pragma once
#include <vector>
#include <cstdint>
#include <memory>
namespace e999 {
struct ViewportOverlayVertex {float position[2],color[4],uv[2],edge[2];};
// Cropped display-space RGBA8 premultiplied editor pixels, composed with the scene in one GPU frame.
struct ViewportOverlay {unsigned x=0,y=0,width=0,height=0;std::shared_ptr<const std::vector<ViewportOverlayVertex>> vertices;std::vector<std::uint8_t> rgba;std::shared_ptr<const std::vector<std::uint8_t>> cachedPixels;const std::vector<std::uint8_t>& Pixels()const{return cachedPixels?*cachedPixels:rgba;}};
}
