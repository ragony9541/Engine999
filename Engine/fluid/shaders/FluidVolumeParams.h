// Shared by FluidSimulation (C++) and the fluid volume shaders (HLSL, compiled by Tools/FlowShaderGen):
// Flow's smoke/temperature NanoVDB grids are resampled into a dense volume for the RT path tracer.
#ifndef E999_FLUID_VOLUME_PARAMS_H
#define E999_FLUID_VOLUME_PARAMS_H

#include "NvFlowShaderTypes.h"

struct FluidVolumeCS_Params
{
    NvFlowUint4 dim;        // dense volume resolution (xyz), w unused
    NvFlowFloat4 scale;     // x engine metres per Flow unit, y Flow cell size in metres, z fixed-point scale of the sums, w unused
};

// Fixed-point accumulators (uint) of the fire light estimate: intensity rgb, luminance-weighted
// position relative to the volume minimum (xyz), luminance.
#define FLUID_VOLUME_SUM_COUNT 7

#endif
