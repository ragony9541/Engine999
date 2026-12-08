#pragma once
// The upload / submission context resources are created with, without its API (V4 D3D11 plan step 3b).
// D3D12CommandContext and D3D11Context derive from it; Mesh and Texture take it with a GraphicsDevice of the
// same backend.
#include "Engine/renderer/GraphicsDevice.h"

namespace e999
{
    class GraphicsContext
    {
    public:
        virtual ~GraphicsContext() = default;
        virtual GraphicsBackend Backend() const = 0;
        // Submits pending work and waits until the GPU has finished it (before releasing resources in use).
        virtual void WaitForGpu() = 0;
    protected:
        GraphicsContext() = default;
        GraphicsContext(const GraphicsContext&) = default;
        GraphicsContext& operator=(const GraphicsContext&) = default;
    };
}
