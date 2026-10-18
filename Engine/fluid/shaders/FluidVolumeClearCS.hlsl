// Zeroes the fire light accumulators before FluidVolumeCS.
#include "NvFlowShader.hlsli"
#include "FluidVolumeParams.h"

RWStructuredBuffer<uint> sumsOut;

[numthreads(32, 1, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    if (dispatchThreadID.x < FLUID_VOLUME_SUM_COUNT)
    {
        sumsOut[dispatchThreadID.x] = 0u;
    }
}
