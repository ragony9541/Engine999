// Writes the volume descriptor the RT path tracer reads (engine metres):
//   texel 0: bounds minimum, w = 1 when the volume is valid
//   texel 1: bounds maximum
//   texel 2: fire light position (luminance-weighted centre of emission), w = radius
//   texel 3: fire light radiant intensity (rgb)
#include "NvFlowShader.hlsli"
#include "FluidVolumeParams.h"

ConstantBuffer<FluidVolumeCS_Params> gParams;
StructuredBuffer<uint> smokeIn;
StructuredBuffer<uint> sumsIn;
RWTexture2D<float4> boundsOut;

#define PNANOVDB_HLSL
#define PNANOVDB_BUF_CUSTOM
#define pnanovdb_buf_t uint
uint pnanovdb_buf_read_uint32(pnanovdb_buf_t buf, uint byte_offset)
{
    return smokeIn[byte_offset >> 2u];
}
uint2 pnanovdb_buf_read_uint64(pnanovdb_buf_t buf, uint byte_offset)
{
    return uint2(pnanovdb_buf_read_uint32(buf, byte_offset), pnanovdb_buf_read_uint32(buf, byte_offset + 4u));
}
void pnanovdb_buf_write_uint32(pnanovdb_buf_t buf, uint byte_offset, uint value) {}
void pnanovdb_buf_write_uint64(pnanovdb_buf_t buf, uint byte_offset, uint2 value) {}
#define pnanovdb_grid_type_t uint
#define PNANOVDB_GRID_TYPE_GET(grid_typeIn, nameIn) pnanovdb_grid_type_constants[grid_typeIn].nameIn
#include "PNanoVDB.h"
#include "FluidVolumeBounds.hlsli"

[numthreads(1, 1, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    float3 boundsMin, boundsMax;
    const bool valid = FluidVolumeBounds(gParams.scale.x, boundsMin, boundsMax);
    const float inverse = 1.f / gParams.scale.z;
    const float3 intensity = float3(sumsIn[0], sumsIn[1], sumsIn[2]) * inverse;
    const float luminance = float(sumsIn[6]) * inverse;
    const float3 extent = boundsMax - boundsMin;
    float3 centre = boundsMin + .5f * extent;
    if (luminance > 0.f)
    {
        centre = boundsMin + float3(sumsIn[3], sumsIn[4], sumsIn[5]) * inverse / luminance;
    }
    boundsOut[uint2(0, 0)] = float4(boundsMin, valid ? 1.f : 0.f);
    boundsOut[uint2(1, 0)] = float4(boundsMax, 0.f);
    boundsOut[uint2(2, 0)] = float4(centre, .25f * min(extent.x, min(extent.y, extent.z)));
    boundsOut[uint2(3, 0)] = float4(valid ? intensity : 0.f, 0.f);
}
