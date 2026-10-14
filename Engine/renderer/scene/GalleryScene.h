#pragma once
#include "Engine/world/Scene.h"
namespace e999
{
    class D3D12Device;
    class D3D12CommandContext;
    class Camera;
    Scene CreateGalleryScene(const D3D12Device& device, D3D12CommandContext& context);
    Scene CreateRasterFeatureScene(const D3D12Device& device, D3D12CommandContext& context, const Scene& gallery);
    void SetGalleryCamera(Camera& camera);
}
