#ifndef E999_NTC_MATERIAL
#define E999_NTC_MATERIAL
// The inlined GenericInt8 MLP roughly doubles every surface-tracing shader and
// made driver PSO compilation take hours. Only the dedicated PureRtNtc.cso
// variant (E999_NTC_SHADER=1) decodes NTC; every other variant keeps the
// source-texture path and the original shader size.
#if E999_NTC_SHADER
#include <libntc/shaders/Inference.hlsli>
Texture2DArray<float4> ntcLatents[RT_NTC_TEXTURES] : register(t0,space4);
ByteAddressBuffer ntcWeights[RT_NTC_TEXTURES] : register(RT_NTC_WEIGHT_REGISTER,space4);
StructuredBuffer<NtcTextureSetConstants> ntcConstants[RT_NTC_TEXTURES] : register(RT_NTC_CONSTANT_REGISTER,space4);
RWStructuredBuffer<uint4> ntcStats : register(u35);
// Stochastic bilinear/trilinear selection evaluates one real GenericInt8 MLP
// per texture lookup. The expectation equals filtering the decoded texels.
bool SampleNtcMaterial(uint objectId,uint map,float2 uv,float lod,uint seed,out float4 value){
    value=0;ObjectData object=objects[objectId];
    uint first=uint(object.ntcChannels[map]);
    if(((uint(object.uvMesh.w)&1024)==0)||first==0)return false;
    // NTC companions share the material texture-table slot of their source map.
    uint slot=NonUniformResourceIndex(object.textures[map]);
    NtcTextureSetConstants constants=ntcConstants[slot][0];
    float level=clamp(lod,0,float(constants.imageMips-1));
    uint mip=uint(floor(level))+(Random(seed)<frac(level)?1:0);
    int2 size=max(int2(constants.imageWidth,constants.imageHeight)>>mip,1);
    float2 position=frac(uv)*size-.5,fraction=frac(position);
    int2 texel=int2(floor(position))+int2(Random(seed)<fraction.x,Random(seed)<fraction.y);
    texel=(texel%size+size)%size;
    float channels[NTC_MLP_OUTPUT_CHANNELS];
    bool valid=NtcSampleTextureSet(constants,ntcLatents[slot],wrapSampler,ntcWeights[slot],0,texel,int(mip),true,channels);
    if(!valid){InterlockedAdd(ntcStats[0].y,1);return false;}
    first-=1;
    if(map<2)value=float4(channels[first],channels[first+1],channels[first+2],1);
    else value=float4(channels[first],channels[first],channels[first],1);
    if(any(!isfinite(value))){InterlockedAdd(ntcStats[0].y,1);return false;}
    // Compression can overshoot the original UNORM domain slightly. Preserve
    // material bounds before BRDF transport and NRC prefix/training updates.
    value=saturate(value);
    if((uint(object.uvMesh.w)&2048)!=0)InterlockedAdd(ntcStats[0].x,1);
    return true;
}
#else
bool SampleNtcMaterial(uint objectId,uint map,float2 uv,float lod,uint seed,out float4 value){value=0;return false;}
#endif
#endif
