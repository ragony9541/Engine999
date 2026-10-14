#include <libntc/shaders/Inference.hlsli>
Texture2DArray<float4> latentTexture : register(t0);
ByteAddressBuffer weights : register(t1);
ConstantBuffer<NtcTextureSetConstants> constants : register(b0);
RWStructuredBuffer<float4> outputValues : register(u0);
SamplerState latentSampler : register(s0);
[numthreads(8,8,1)]
void Main(uint3 pixel : SV_DispatchThreadID) {
 float values[NTC_MLP_OUTPUT_CHANNELS];
 bool valid=NtcSampleTextureSet(constants,latentTexture,latentSampler,weights,0,int2(pixel.xy),0,false,values);
 outputValues[pixel.y*64+pixel.x]=valid?float4(values[0],values[1],values[2],values[3]):float4(-999,-999,-999,-999);
}
