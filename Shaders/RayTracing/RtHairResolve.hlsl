// Four actual high-resolution ray samples are reconstructed in linear HDR.
// The source has already received any RT-owned spatial filter or NRD processing.
RWTexture2D<float4> radiance : register(u2);
RWTexture2D<float4> resolved : register(u5);
RWTexture2D<float4> filtered : register(u7);
cbuffer ResolveOptions : register(b1) { uint useFiltered; };
[numthreads(8,8,1)]
void Main(uint3 thread : SV_DispatchThreadID) {
    uint width,height;resolved.GetDimensions(width,height);
    uint2 pixel=thread.xy;if(any(pixel>=uint2(width,height)))return;
    float3 sum=0;
    for(uint y=0;y<2;++y)for(uint x=0;x<2;++x){
        uint2 samplePixel=pixel*2+uint2(x,y);
        sum+=useFiltered!=0?filtered[samplePixel].rgb:radiance[samplePixel].rgb;
    }
    resolved[pixel]=float4(sum*.25,1);
}
