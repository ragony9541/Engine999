#include <libntc/shaders/Inference.hlsli>
// Match the RT material descriptor arrays, including their last supported slot.
Texture2DArray<float4> latents[4096] : register(t0, space4);
ByteAddressBuffer weights[4096] : register(t4096, space4);
StructuredBuffer<NtcTextureSetConstants> constants[4096] : register(t8192, space4);
RWStructuredBuffer<float4> outputValues : register(u0);
SamplerState latentSampler : register(s0);
[numthreads(8,8,1)]
void Main(uint3 pixel : SV_DispatchThreadID) {
    uint slot = NonUniformResourceIndex(((pixel.x + pixel.y) & 1) ? 4095 : 0);
    NtcTextureSetConstants data = constants[slot][0];
    float values[NTC_MLP_OUTPUT_CHANNELS];
    bool valid = NtcSampleTextureSet(data, latents[slot], latentSampler,
        weights[slot], 0, int2(pixel.xy), 0, true, values);
    outputValues[pixel.y * 64 + pixel.x] = valid
        ? float4(values[0], values[1], values[2], values[3]) : -999;
}
