// The scalar STF path does not require 16-bit operations. Its unused CTF helper
// declarations still name these types; use full-width aliases in SM6.5 builds.
#if !E999_RESTIR_PT_SHADER && !E999_SHARC_SHADER && !E999_NRC_SHADER && !E999_SER_SHADER && !defined(__HLSL_ENABLE_16_BIT)
typedef uint uint16_t;
typedef uint2 uint16_t2;
typedef uint4 uint16_t4;
#endif
#include "../../out/deps/RTXTF-Library-771b42b2/STFSamplerState.hlsli"
#include "RtCollaborativeFilter.hlsli"
// Reuse one random footprint for all channels of a material. Advancing the
// integrator seed per texture would decorrelate normal/roughness/albedo.
float4 SampleMaterialTexture(Texture2D<float4> texture,float2 uv,float lod,uint seed,uint textureKey){
 if(lightingOptions.y<.5)return texture.SampleLevel(wrapSampler,uv,lod);
 float4 randoms=float4(Random(seed),Random(seed),Random(seed),Random(seed)),collaborative;
 if(lightingOptions.w>.5&&TryCollaborativeFilter(texture,textureKey,uv,lod,randoms,uint(lightingOptions.y),collaborative))return float4(collaborative.rgb,1);
 STF_SamplerState stf=STF_SamplerState::Create(randoms);
 // Secondary-ray waves can contain different textures. Scalar fallback must
 // not use the SDK's default 2x2 wave magnification across those descriptors.
 stf.SetMagMethod(STF_MAGNIFICATION_METHOD_NONE);
 stf.SetFilterType(uint(lightingOptions.y));stf.SetFrameIndex(uint(parameters.z));
 return stf.Texture2DSampleLevel(texture,wrapSampler,uv,lod);
}
#if !E999_NTC_SHADER
// Straight-line sampling with compile-time descriptor arrays. The dynamic
// [loop] below doubled every non-NTC RT shader and stalled driver PSO builds.
float4 SampleMaterialMap(uint slot,float2 uv,float footprint,uint seed){
 Texture2D<float4> texture=materialTextures[NonUniformResourceIndex(slot)];
 uint width,height,levels;texture.GetDimensions(0,width,height,levels);
 float lod=clamp(log2(max(footprint*max(width,height),1)),0,float(levels-1));
 return SampleMaterialTexture(texture,uv,lod,seed,slot);
}
void SampleMaterialMaps(uint objectId,uint flags,float2 uv,float footprint,uint seed,out float4 samples[4]){
 uint4 slots=objects[objectId].textures;
 samples[0]=(flags&1)!=0?SampleMaterialMap(slots.x,uv,footprint,seed):1;
 samples[1]=(flags&2)!=0?SampleMaterialMap(slots.y,uv,footprint,seed):1;
 samples[2]=(flags&4)!=0?SampleMaterialMap(slots.z,uv,footprint,seed):1;
 samples[3]=(flags&8)!=0?SampleMaterialMap(slots.w,uv,footprint,seed):1;
}
#else
void SampleMaterialMaps(uint objectId,uint flags,float2 uv,float footprint,uint seed,out float4 samples[4]){
 // Keep one inlined neural network per surface query. Four separate calls
 // duplicate the complete MLP and multiply driver/validation shader work.
 uint4 slots=objects[objectId].textures;
 [loop] for(uint map=0;map<4;++map){
  samples[map]=1;
  if((flags&(1u<<map))==0)continue;
  uint slot=slots[map];
  Texture2D<float4> texture=materialTextures[NonUniformResourceIndex(slot)];
  uint width,height,levels;texture.GetDimensions(0,width,height,levels);
  float lod=clamp(log2(max(footprint*max(width,height),1)),0,float(levels-1));
  float4 value;
  if(!SampleNtcMaterial(objectId,map,uv,lod,seed,value))value=SampleMaterialTexture(texture,uv,lod,seed,slot);
  samples[map]=value;
 }
}
#endif
