// Resamples Flow's smoke and temperature NanoVDB grids (exported every frame on the GPU) into
// the dense volume the RT path tracer marches (x smoke, y temperature) over the smoke grid's
// bounding box, and accumulates the fire light estimate (wave sums, fixed-point atomics).
#include "NvFlowShader.hlsli"
#include "FluidVolumeParams.h"
#include "FluidFire.hlsli"

ConstantBuffer<FluidVolumeCS_Params> gParams;
StructuredBuffer<uint> smokeIn;
StructuredBuffer<uint> temperatureIn;
RWTexture3D<float2> volumeOut;
RWStructuredBuffer<uint> sumsOut;

#define PNANOVDB_HLSL
#define PNANOVDB_BUF_CUSTOM
#define pnanovdb_buf_t uint
uint pnanovdb_buf_read_uint32(pnanovdb_buf_t buf, uint byte_offset)
{
    return buf == 0u ? smokeIn[byte_offset >> 2u] : temperatureIn[byte_offset >> 2u];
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

float FluidGridValue(uint buf, float3 flowPosition)
{
    pnanovdb_grid_handle_t grid = { pnanovdb_address_null() };
    if (pnanovdb_grid_get_grid_type(buf, grid) != PNANOVDB_GRID_TYPE_FLOAT)
    {
        return 0.f;
    }
    pnanovdb_root_handle_t root = pnanovdb_tree_get_root(buf, pnanovdb_grid_get_tree(buf, grid));
    const float3 index = pnanovdb_grid_world_to_indexf(buf, grid, flowPosition);
    const int3 ijk = int3(floor(index));
    return pnanovdb_read_float(buf, pnanovdb_root_get_value_address(PNANOVDB_GRID_TYPE_FLOAT, buf, root, ijk));
}

[numthreads(4, 4, 4)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    const uint3 dim = gParams.dim.xyz;
    float3 boundsMin, boundsMax;
    const bool valid = FluidVolumeBounds(gParams.scale.x, boundsMin, boundsMax);
    const bool inside = all(dispatchThreadID < dim);
    float smoke = 0.f, temperature = 0.f;
    float3 intensity = 0.f, local = 0.f;
    if (valid && inside)
    {
        local = (float3(dispatchThreadID) + .5f) / float3(dim) * (boundsMax - boundsMin);
        const float3 flowPosition = (boundsMin + local) / gParams.scale.x;
        smoke = max(FluidGridValue(0u, flowPosition), 0.f);
        temperature = max(FluidGridValue(1u, flowPosition), 0.f);
        float extinction;
        float3 emission;
        FluidFireCoefficients(smoke, temperature, gParams.scale.y, extinction, emission);
        const float3 voxel = (boundsMax - boundsMin) / float3(dim);
        intensity = emission * (voxel.x * voxel.y * voxel.z); // radiant intensity of the voxel
    }
    if (inside)
    {
        volumeOut[dispatchThreadID] = float2(smoke, temperature);
    }
    const float luminance = dot(intensity, float3(.2126f, .7152f, .0722f));
    const float values[FLUID_VOLUME_SUM_COUNT] = {
        intensity.r, intensity.g, intensity.b, luminance * local.x, luminance * local.y, luminance * local.z, luminance };
    [unroll] for (uint k = 0u; k < FLUID_VOLUME_SUM_COUNT; ++k)
    {
        const float sum = WaveActiveSum(values[k]);
        if (WaveIsFirstLane() && sum > 0.f)
        {
            uint ignored;
            InterlockedAdd(sumsOut[k], uint(min(sum * gParams.scale.z, 4.0e9f)), ignored);
        }
    }
}
