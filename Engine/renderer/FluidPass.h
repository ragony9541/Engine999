#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <functional>
namespace e999 {
// Hook a renderer calls once per frame, on its own command list, where volumetric fluids are
// composited: after the lit scene (and RT denoise/upscale), before bloom, exposure and tone
// mapping. `color` is HDR R16G16B16A16_FLOAT, `depth` is R32 NDC depth of the same camera
// (0 near, 1 far). Both stay in the given states when the hook returns. The hook binds its own
// descriptor heaps; the renderer rebinds its heaps, root signature and PSO afterwards.
struct FluidPassTarget {
 ID3D12Resource* color=nullptr;D3D12_RESOURCE_STATES colorState=D3D12_RESOURCE_STATE_COMMON;
 ID3D12Resource* depth=nullptr;D3D12_RESOURCE_STATES depthState=D3D12_RESOURCE_STATE_COMMON;
 unsigned width=0,height=0,depthWidth=0,depthHeight=0;
};
using FluidPass=std::function<void(ID3D12GraphicsCommandList*,const FluidPassTarget&)>;
}
