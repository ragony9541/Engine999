#pragma once
#include "Engine/world/Scene.h"
namespace e999
{
    class GraphicsDevice;
    class GraphicsContext;
    class Camera;
    Scene CreateGalleryScene(const GraphicsDevice& device, GraphicsContext& context);
    Scene CreateRasterFeatureScene(const GraphicsDevice& device, GraphicsContext& context, const Scene& gallery);
    void SetGalleryCamera(Camera& camera);
}
