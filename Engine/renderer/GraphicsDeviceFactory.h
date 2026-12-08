#pragma once
// Picks the graphics backend (V4 D3D11 plan 3e). D3D12 first; D3D11 when no D3D12 device can be created (a GPU or
// driver without feature level 12_0: Kepler, Haswell / Broadwell graphics, GCN 1.0, TeraScale). E999_GRAPHICS_API=d3d11
// forces D3D11, =d3d12 forbids the fallback. Each device chooses its adapter itself (high-performance GPU first).
#include "GraphicsDevice.h"
#include <memory>
#include <string>

namespace e999
{
    struct GraphicsDeviceOptions
    {
        bool dlss = false;          // D3D12: NVIDIA DLSS / Streamline
        bool neuralPreview = false; // D3D12: experimental RTX Neural Shading runtime
        bool debugLayer = false;
    };
    // note (optional) receives a one-line explanation when D3D11 was chosen; empty on D3D12.
    std::unique_ptr<GraphicsDevice> CreateGraphicsDevice(const GraphicsDeviceOptions& options, std::string* note = nullptr);
    // True when E999_GRAPHICS_API asks for D3D11.
    bool GraphicsApiForcedD3D11();
}
