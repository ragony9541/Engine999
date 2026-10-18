// Marks the RT fluid volume as empty when Flow exported no grid this frame (nothing simulated,
// cleared, or first frame before any smoke): the path tracer then skips it.
#include "NvFlowShader.hlsli"

RWTexture2D<float4> boundsOut;

[numthreads(4, 1, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    if (dispatchThreadID.x < 4u)
    {
        boundsOut[uint2(dispatchThreadID.x, 0)] = float4(0.f, 0.f, 0.f, 0.f);
    }
}
