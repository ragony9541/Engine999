typedef uint uint16_t;
typedef uint2 uint16_t2;
typedef uint4 uint16_t4;
#include "../../out/deps/RTXTF-Library-771b42b2/STFSamplerState.hlsli"
#include "../../Shaders/RayTracing/RtCollaborativeFilter.hlsli"
Texture2D<float4> textures[2] : register(t0);
RWStructuredBuffer<float4> outputValues : register(u0);
SamplerState linearWrap : register(s0);
cbuffer Fixture : register(b0) { uint mode; }
[numthreads(32,1,1)]
void Main(uint3 id : SV_DispatchThreadID) {
    uint lane = id.x, textureKey = mode == 1 ? lane % 2 : mode == 4 ? 1 : 0;
    float2 uv = float2(.3 + (lane % 8) * .006, .3 + (lane / 8) * .006);
    float lod = mode == 2 ? 1 : 0;
    if (mode == 3) uv.x = .001;
    if (mode == 4 && lane >= 17) return;
    if (mode == 5 && lane % 2 == 0) return;
    float4 result;
    bool collaborative = TryCollaborativeFilter(textures[NonUniformResourceIndex(textureKey)],
        textureKey, uv, lod, float4(.23,.71,.43,.19), 1, result);
    float4 reference = textures[NonUniformResourceIndex(textureKey)].SampleLevel(linearWrap,uv,lod);
    if (!collaborative) result = reference;
    outputValues[64 + lane] = float4(result.w,0,0,0);
    outputValues[lane] = float4(result.rgb, collaborative ? 1 : 0);
    outputValues[32 + lane] = reference;
}
