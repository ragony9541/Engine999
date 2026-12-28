#include "../../Engine/renderer/D3D12/RtSceneLimits.h"
#include <NRDConfig.hlsli>
#include <NRD.hlsli>
#if E999_SER_SHADER
#define NV_SHADER_EXTN_SLOT u0
#define NV_SHADER_EXTN_REGISTER_SPACE space3
#include <nvHLSLExtns.h>
#endif
// Standalone ray renderer. No raster depth, G-buffer, SSR or raster history.
RaytracingAccelerationStructure scene : register(t0);
RaytracingAccelerationStructure previousScene : register(RT_PREVIOUS_REGISTER);
struct ObjectData {
    row_major float4x4 normalMatrix, previousWorld, world;
    float4 color;
    float4 properties; // roughness, metallic, IOR, transmission
    float4 emissionGlass;
    float4 uvMesh; // UV scale, mesh index, texture flags
    float4 materialOptions; // alpha mask, cutoff, normal strength
    float4 optical; // reference absorption thickness (scene units)
    float4 ntcChannels; // first channel + 1 for each compressed material map, 0 absent
    uint4 textures; // albedo, normal, roughness, metallic texture-table slots (RT_NO_TEXTURE absent)
    uint4 textures2; // emissive slot, occlusion slot, occlusion strength (float bits), unused; terrain: see TerrainSurface
    uint4 terrainNormals; // terrain layer normal-map slots
    float4 layerTiling; // terrain: layer repeats across the terrain width; others: clear coat, coat roughness, sheen roughness, sheen RGB8 (uint bits)
};
StructuredBuffer<ObjectData> objects : register(t1);
ByteAddressBuffer vertices[RT_MAX_MESHES] : register(t2);
Buffer<uint> indices[RT_MAX_MESHES] : register(RT_INDEX_REGISTER);
// Deduplicated scene texture table shared by every object.
Texture2D<float4> materialTextures[RT_MAX_TEXTURES] : register(RT_TEXTURE_REGISTER);
Texture2D<float4> MaterialTexture(ObjectData o,uint map){return materialTextures[NonUniformResourceIndex(o.textures[map])];}
StructuredBuffer<uint> emissiveObjects : register(RT_EMISSIVE_REGISTER);
StructuredBuffer<uint> meshStrides:register(RT_STRIDE_REGISTER);
SamplerState wrapSampler : register(s0);
RWTexture2D<float4> outputImage : register(u0);
RWTexture2D<float4> accumulation : register(u1);
RWTexture2D<float4> radianceImage : register(u2);
RWTexture2D<float> depthImage : register(u3);
RWTexture2D<float2> motionImage : register(u4);
RWTexture2D<float4> upscaledImage : register(u5);
RWTexture2D<float4> normalIdImage : register(u6);
RWTexture2D<float4> filteredImage : register(u7);
RWTexture2D<float4> rrNormalRoughness : register(u8);
RWTexture2D<float4> rrDiffuseAlbedo : register(u9);
RWTexture2D<float4> rrSpecularAlbedo : register(u10);
RWTexture2D<float> rrSpecularDistance : register(u11);
struct LightData { float4 positionRange, colorIntensity, directionInner, options; };
cbuffer Frame : register(b0) {
    row_major float4x4 inverseVp;
    float4 eye;
    float4 parameters; // width, height, sample index, history weight
    float4 counts;
    row_major float4x4 currentVp, previousVp;
    float4 frameJitter, previousEye;
    float4 pathOptions; // diffuse GI enabled, maximum surface interactions
    float4 lightingOptions; // emissive mesh count
    float4 diOptions; // enabled, previous buffers valid, output side, emissive triangle count
    float4 giOptions; // ReSTIR GI, independently enabled from direct-light reuse
    float4 postOptions; // bloom strength, threshold, soft knee
    float4 fogOptions; // extinction, start distance, scattering albedo, phase asymmetry
    float4 cameraForward,nrdOptions,regirOptions,ptOptions,lensOptions,motionOptions,volumeOptions,glassOptions,sharcOptions,skinOptions;
    float4 exposureOptions; // auto-exposure speed (/s), frame dt (s), compensation EV, reset
    float4 gradeOptions; // saturation, contrast, temperature, enabled
    float4 sunDirection; // towards the sun, cos(angular radius)
    float4 sunIrradiance; // ground irradiance after the atmosphere, sun above horizon
    float4 skyOptions; // physical sky enabled, LUT width, LUT height, projected decal count
    float4 hdrOptions; // scRGB HDR output, paper white / 80 nits, peak / paper white
    float4 fluidOptions; // NVIDIA Flow volume: enabled, Flow cell size (m), emission scale, smoke albedo
    float4 toonOptions; // toon outline pass enabled, render pixels per metre at 1 m
    float4 cinemaLook; // look, film, film strength, grain (RtLook.hlsli)
    float4 cinemaLens; // vignette, distortion k1, lateral aberration, frame time (s)
    float4 cinemaFlare; // ghost strength, anamorphic streak strength, flare warmth, aperture f-number
    float4 cinemaBokeh; // aperture blades (0 round), blade rotation, cat-eye strength, squeeze
    float4 cloudOptions; // coverage (0 off), density scale, shadow strength, wind offset x (RtCinema.hlsli)
    float4 cloudLayer; // wind offset z, time, base altitude, thickness
    float4 nightOptions; // night 0..1, star strength (night x graphics.stars), star field angle, unused
    float4 weatherOptions; // surface wetness, snow cover, rain (ripples), time (s) - Shaders/common/Weather.hlsli
    float4 weatherFall; // falling rain 0..1, falling snow 0..1, puddles 0..1, unused
    float4 weatherLight; // radiance lighting rain streaks and snow flakes (rgb)
    float4 waterOptions,waterArea; // visible water: height, 1 = on, effects clock (s), waves; area x0 z0 x1 z1 (Shaders/common/Weather.hlsli)
    float4 waterRipples[16];        // rings: x, z, start (s), strength
    float4 stainOptions;            // stain count, effects clock (s)
    float4 stains[64],stainColors[64]; // xyz radius; rgb time made
    float4 weatherLightning;        // storm: bolt azimuth (rad), bolt seed, bolt brightness 0..1, sky flash 0..1
};
// Projected decals (C-7). rows: world -> unit box; color.a opacity; material: roughness,
// metallic, normal strength, fade; textures: albedo / normal table slots; axisU/V for normals.
struct DecalData{float4 rows[3];float4 color,material;uint4 textures;float4 axisU,axisV;};
cbuffer Decals:register(b0,space7){DecalData decals[RT_MAX_DECALS];};

// Up to RT_MAX_LIGHTS local lights (counts.x); previous frame for temporal reuse.
StructuredBuffer<LightData> lights : register(RT_LIGHT_REGISTER);
StructuredBuffer<LightData> previousLights : register(RT_PREVIOUS_LIGHT_REGISTER);
// Light grid (RtSceneLimits.h), rebuilt by LightGridMain every frame while regirOptions.y > 0 (more lights than RT_FULL_LIGHT_LOOP).
RWStructuredBuffer<uint> lightGrid : register(u0, space11);
float LightGridCellSize(uint level){return float(RT_LIGHT_GRID_CELL)*float(1u<<level);}
int3 LightGridOrigin(uint level){return int3(floor(eye.xyz/LightGridCellSize(level)))-int3(RT_LIGHT_GRID_X,RT_LIGHT_GRID_Y,RT_LIGHT_GRID_Z)/2;}
uint LightGridIndex(uint level,int3 cell){return ((level*RT_LIGHT_GRID_Z+uint(cell.z))*RT_LIGHT_GRID_Y+uint(cell.y))*RT_LIGHT_GRID_X+uint(cell.x);}
// Every analytic light that can reach p: first entry and count in lightGrid. false: no complete list
// (grid off, p outside every level, or more lights than RT_LIGHT_GRID_CAPACITY); sample all lights then.
bool LightGridList(float3 p,out uint first,out uint count){
    first=0;count=0;if(regirOptions.y<.5)return false;
    [unroll]for(uint level=0;level<RT_LIGHT_GRID_LEVELS;++level){const int3 cell=int3(floor(p/LightGridCellSize(level)))-LightGridOrigin(level);
        if(all(cell>=0)&&all(cell<int3(RT_LIGHT_GRID_X,RT_LIGHT_GRID_Y,RT_LIGHT_GRID_Z))){first=LightGridIndex(level,cell)*RT_LIGHT_GRID_STRIDE;count=lightGrid[first];++first;return count<=RT_LIGHT_GRID_CAPACITY;}}
    return false;
}
// Lights a shading point considers: its grid cell's list, or all lights (first 0, count = all, grid false).
struct LightList{uint first,count;bool grid;};
LightList LightListAt(float3 p){LightList list;list.first=0;list.count=uint(counts.x);list.grid=false;uint first,count;if(list.count>RT_FULL_LIGHT_LOOP&&LightGridList(p,first,count)){list.first=first;list.count=count;list.grid=true;}return list;}
uint LightListLight(LightList list,uint k){return list.grid?lightGrid[list.first+k]:k;}
// Most lights of a list shaded exactly (one shadow ray each) before sampling takes over.
uint LightListExact(LightList list){return list.grid?uint(RT_GRID_EXACT_LIGHTS):uint(RT_FULL_LIGHT_LOOP);}
RWTexture2D<float4> bloomLevels[6] : register(u15);
RWTexture2D<float4> nrdDiffuse:register(u21);
RWTexture2D<float4> nrdSpecular:register(u22);
RWTexture2D<float> nrdViewZ:register(u23);
RWTexture2D<float4> nrdOutDiffuse:register(u24);
RWTexture2D<float4> nrdOutSpecular:register(u25);
RWTexture2D<float4> nrdResidual:register(u26);
RWTexture2D<float4> motionBlurImage:register(u29);
RWTexture2D<float4> volumeHistory:register(u30);
RWTexture2D<float4> giWeights:register(u31);
RWTexture2D<float4> nrcFactors:register(u32);
// DI denoiser (Engine999, NRD path without DLSS RR): noisy demodulated direct light, history (rgb + length), two scratch pairs,
// last frame's guide (normal, view Z).
RWTexture2D<float4> diInDiffuse:register(u36);RWTexture2D<float4> diInSpecular:register(u37);
RWTexture2D<float4> diHistoryDiffuse:register(u38);RWTexture2D<float4> diHistorySpecular:register(u39);
RWTexture2D<float4> diADiffuse:register(u40);RWTexture2D<float4> diASpecular:register(u41);
RWTexture2D<float4> diBDiffuse:register(u42);RWTexture2D<float4> diBSpecular:register(u43);
RWTexture2D<float4> diPreviousGuide:register(u44);
// Luminance moments of the noisy input (diffuse mean, mean square, specular mean, mean square): last frame's and this frame's.
RWTexture2D<float4> diPreviousMoments:register(u45);RWTexture2D<float4> diMoments:register(u46);
cbuffer BloomDispatch : register(b1){uint bloomLevel;};
float Random(inout uint state) {
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return (state & 0xffffff)/16777216.0;
}
#include "../common/NightStars.hlsli"
// Rain cover: a ray straight up from p hits a roof (anything opaque within 300 m).
bool RtRoofAbove(float3 p){RayDesc up;up.Origin=p+float3(0,.05,0);up.Direction=float3(0,1,0);up.TMin=0;up.TMax=300;RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH|RAY_FLAG_FORCE_OPAQUE> q;q.TraceRayInline(scene,RAY_FLAG_NONE,1,up);q.Proceed();return q.CommittedStatus()!=COMMITTED_NOTHING;}
#define WEATHER_COVERED(p) (i<3&&RtRoofAbove(p))
#include "../common/Weather.hlsli"
#include "RtNtcMaterial.hlsli"
#include "RtTextureFilter.hlsli"
// Physical sky radiance (B-6): lat-long LUT with sqrt latitude spacing in the last material
// texture slot (see Atmosphere.cpp). Bilinear wrap in longitude, clamped at the poles.
float3 PhysicalSky(float3 d){
    const float latitude=asin(clamp(d.y,-1,1))/1.5707963,halfTexel=.5/skyOptions.z;
    const float2 uv=float2(atan2(d.z,d.x)/6.2831853+.5,clamp(.5+.5*sign(latitude)*sqrt(abs(latitude)),halfTexel,1-halfTexel));
    return materialTextures[RT_SKY_TEXTURE].SampleLevel(wrapSampler,uv,0).rgb;
}
float3 Sky(float3 d) { const float3 flash=LightningFlash(d,weatherLight.rgb); [branch]if(skyOptions.x>.5)return PhysicalSky(d)+flash; return lerp(float3(.012,.016,.024),float3(.12,.17,.24),saturate(d.y*.5+.5))+flash; }
// The sun is a cone light (uniform cone sampling). Sun radiance = irradiance / cone solid angle.
float SunPdf(){return 1/(6.2831853*(1-sunDirection.w));}
float3 SunDisk(float3 d){return sunIrradiance.w>.5&&dot(d,sunDirection.xyz)>=sunDirection.w?sunIrradiance.rgb*SunPdf():0;}
float3 SampleSun(inout uint seed){
    const float c=1-Random(seed)*(1-sunDirection.w),s=sqrt(max(0,1-c*c)),phi=6.2831853*Random(seed);const float3 w=sunDirection.xyz;
    const float3 a=abs(w.y)<.99?float3(0,1,0):float3(1,0,0),t=normalize(cross(a,w)),b=cross(w,t);return normalize(t*(s*cos(phi))+b*(s*sin(phi))+w*c);
}
// Environment light samples: k=0 the sun (only when it is up), k=1 the sky. Callers loop
// [loop] k=SkyLightFirst()..1 so the BSDF/shadow code is emitted once per call site.
uint SkyLightFirst(){return sunIrradiance.w>.5?0:1;}
float SkyPdf(float3 direction);float3 SampleSky(inout uint seed);
void SkyLightSample(uint k,inout uint seed,out float3 direction,out float3 radiance,out float pdf,out float distance){
    [branch]if(k==0){direction=SampleSun(seed);pdf=SunPdf();radiance=sunIrradiance.rgb*pdf;distance=20000;}
    else{direction=SampleSky(seed);pdf=SkyPdf(direction);radiance=Sky(direction);distance=300;}
}
#include "RtCinema.hlsli"
// BSDF-sampled rays that leave the scene: sun disk weighted against sun NEE (noNee: no NEE was taken).
float PowerHeuristic(float a,float b);
float3 SunMiss(float3 d,float bsdfPdf,bool noNee){[branch]if(sunIrradiance.w<.5)return 0;return SunDisk(d)*(noNee?1:PowerHeuristic(bsdfPdf,SunPdf()));}
float3 VertexNormal(uint mesh,uint index) { return asfloat(vertices[NonUniformResourceIndex(mesh)].Load3(index*meshStrides[mesh]+28)); }
float2 VertexUv(uint mesh,uint index) { return asfloat(vertices[NonUniformResourceIndex(mesh)].Load2(index*meshStrides[mesh]+40)); }
float3 VertexPosition(uint mesh,uint index){return asfloat(vertices[NonUniformResourceIndex(mesh)].Load3(index*meshStrides[mesh]));}
float3 VertexPreviousPosition(uint mesh,uint index){return asfloat(vertices[NonUniformResourceIndex(mesh)].Load3(index*meshStrides[mesh]+(meshStrides[mesh]==RT_DEFORMED_VERTEX_STRIDE?80:0)));}
// C-10: MikkTSpace / glTF vertex tangent of a static mesh (MeshVertex stride 96, tangent at +80,
// w = 0 when absent) taken to world space; otherwise the triangle UV tangent.
float3 SurfaceTangent(uint mesh,uint i0,uint i1,uint i2,float3 b,float3x4 objectToWorld,float3 triangleTangent){
 [branch]if(meshStrides[mesh]!=96)return triangleTangent;
 const float4 t0=asfloat(vertices[NonUniformResourceIndex(mesh)].Load4(i0*96+80)),t1=asfloat(vertices[NonUniformResourceIndex(mesh)].Load4(i1*96+80)),t2=asfloat(vertices[NonUniformResourceIndex(mesh)].Load4(i2*96+80));
 if(t0.w==0||t1.w==0||t2.w==0)return triangleTangent;
 return mul(objectToWorld,float4(t0.xyz*b.x+t1.xyz*b.y+t2.xyz*b.z,0));
}
float3 VertexPreviousNormal(uint mesh,uint index){return asfloat(vertices[NonUniformResourceIndex(mesh)].Load3(index*meshStrides[mesh]+(meshStrides[mesh]==RT_DEFORMED_VERTEX_STRIDE?92:28)));}
// Emission/occlusion maps (flags 4096/8192) use a plain trilinear lookup: the stochastic
// filter would duplicate its code at every emission site and lengthen PSO compilation.
float TableLod(uint slot,float footprint){uint width,height,levels;materialTextures[NonUniformResourceIndex(slot)].GetDimensions(0,width,height,levels);return clamp(log2(max(footprint*max(width,height),1)),0,float(levels-1));}
float3 EmissionAt(ObjectData o,float2 uv,float footprint){float3 emission=o.emissionGlass.rgb;[branch]if((uint(o.uvMesh.w)&4096)!=0&&any(emission>0))emission*=materialTextures[NonUniformResourceIndex(o.textures2.x)].SampleLevel(wrapSampler,uv,TableLod(o.textures2.x,footprint)).rgb;return emission;}
// Emission-map value at a point of an emitter triangle (1 without a map). Light samples use the top mip.
float3 EmissionMapAtTriangle(ObjectData o,uint primitive,float2 bary){
    [branch]if((uint(o.uvMesh.w)&4096)==0)return 1;
    uint mesh=uint(o.uvMesh.z),t=primitive*3;float3 b=float3(1-bary.x-bary.y,bary);
    float2 uv=(VertexUv(mesh,indices[NonUniformResourceIndex(mesh)][t])*b.x+VertexUv(mesh,indices[NonUniformResourceIndex(mesh)][t+1])*b.y+VertexUv(mesh,indices[NonUniformResourceIndex(mesh)][t+2])*b.z)*o.uvMesh.xy;
    return materialTextures[NonUniformResourceIndex(o.textures2.x)].SampleLevel(wrapSampler,uv,0).rgb;
}
float3 EmissionAtTriangle(ObjectData o,uint primitive,float2 bary){return o.emissionGlass.rgb*EmissionMapAtTriangle(o,primitive,bary);}
// Ambient occlusion darkens indirect diffuse only; direct light keeps its own visibility.
float OcclusionAt(ObjectData o,float2 uv,float footprint){[branch]if((uint(o.uvMesh.w)&8192)==0)return 1;float ao=materialTextures[NonUniformResourceIndex(o.textures2.y)].SampleLevel(wrapSampler,uv,TableLod(o.textures2.y,footprint)).r;return lerp(1,ao,asfloat(o.textures2.z));}
// Terrain (flag 32768). textures: splat, layer albedo 0..2; textures2: layer albedo 3, depth/width
// aspect (float bits), four unorm8 layer roughness values, layer count | normal mask<<4 | splat<<8.
// Produces the albedo / tangent normal / roughness samples of the ordinary material path.
// (Measured: packing texture sizes to skip GetDimensions and a [loop] over layers were both slower.)
float4 TerrainSample(uint slot,float2 uv,float footprint){return materialTextures[NonUniformResourceIndex(slot)].SampleLevel(wrapSampler,uv,TableLod(slot,footprint));}
void TerrainSurface(ObjectData o,float2 uv,float footprint,inout uint flags,inout float4 samples[4]){
    uint info=o.textures2.w,count=info&15;float4 w=1;
    [branch]if((info&256)!=0)w=TerrainSample(o.textures.x,uv,footprint);
    w*=float4(1,count>1,count>2,count>3);float total=dot(w,1);w=total>1e-4?w/total:float4(1,0,0,0);
    const uint4 albedo=uint4(o.textures.yzw,o.textures2.x);const float2 scale=float2(1,asfloat(o.textures2.y));
    float3 color=0,normal=0;float roughness=0;
    [unroll]for(uint i=0;i<4;++i){[branch]if(w[i]>.002){
        const float2 layerUv=uv*scale*o.layerTiling[i];const float layerFootprint=footprint*o.layerTiling[i];
        color+=w[i]*TerrainSample(albedo[i],layerUv,layerFootprint).rgb;
        roughness+=w[i]*float((o.textures2.z>>(8*i))&255)/255;
        float3 mapped=float3(0,0,1);[branch]if((info&(16u<<i))!=0)mapped=TerrainSample(o.terrainNormals[i],layerUv,layerFootprint).xyz*2-1;
        normal+=w[i]*mapped;}}
    samples[0]=float4(color,1);samples[2]=roughness;flags|=5;
    [branch]if((info&240)!=0){samples[1]=float4(normalize(normal)*.5+.5,1);flags|=2;}
}
// Decals blend over the shaded surface parameters in list order. They project along the box's
// local -Y; faces turned away from the projector and points near the box ends fade out.
void ApplyDecals(float3 p,float3 geometricNormal,float footprint,inout float3 color,inout float roughness,inout float metallic,inout float3 n){
    const uint count=uint(skyOptions.w);
    [loop]for(uint i=0;i<count;++i){
        const DecalData d=decals[i];const float3 local=float3(dot(d.rows[0],float4(p,1)),dot(d.rows[1],float4(p,1)),dot(d.rows[2],float4(p,1)));
        if(any(abs(local)>.5))continue;
        const float3 up=normalize(cross(d.axisV.xyz,d.axisU.xyz));const float facing=saturate(dot(geometricNormal,up)*4);
        float4 albedo=d.color;const float2 uv=float2(local.x+.5,.5-local.z);
        [branch]if(d.textures.x!=RT_NO_TEXTURE)albedo*=materialTextures[NonUniformResourceIndex(d.textures.x)].SampleLevel(wrapSampler,uv,TableLod(d.textures.x,footprint));
        const float a=saturate(albedo.a*facing*saturate((.5-abs(local.y))/d.material.w));if(a<=0)continue;
        color=lerp(color,albedo.rgb,a);roughness=lerp(roughness,max(d.material.x,.045),a);metallic=lerp(metallic,d.material.y,a);
        [branch]if(d.textures.y!=RT_NO_TEXTURE){float3 m=materialTextures[NonUniformResourceIndex(d.textures.y)].SampleLevel(wrapSampler,uv,TableLod(d.textures.y,footprint)).xyz*2-1;m.xy*=d.material.z;
            const float3 t=normalize(d.axisU.xyz-n*dot(d.axisU.xyz,n)),b=cross(n,t);n=normalize(lerp(n,normalize(t*m.x-b*m.y+n*m.z),a));}
    }
}
#if E999_NO_MATERIAL_MAPS || E999_NO_EMISSION_MAPS // diagnostic A/B builds only
#define EmissionAt(o,uv,footprint) ((o).emissionGlass.rgb)
#define EmissionAtTriangle(o,primitive,bary) ((o).emissionGlass.rgb)
#define EmissionMapAtTriangle(o,primitive,bary) (1.0.xxx)
#endif
#if E999_NO_MATERIAL_MAPS || E999_NO_OCCLUSION_MAPS
#define OcclusionAt(o,uv,footprint) 1.0
#endif
float3 PreviousWorldNormal(float3 normal,ObjectData o){
    float3x3 m=(float3x3)o.previousWorld;float3 a=cross(m[1],m[2]),b=cross(m[2],m[0]),c=cross(m[0],m[1]);
    float determinant=dot(m[0],a);return normalize(mul(normal,float3x3(a,b,c))/(abs(determinant)>1e-12?determinant:1));
}
// Per-invocation state; SDK callbacks outside prefix tracing also need this.
static bool rtPreviousPath=false;
float3 ShadowTransmittanceFrame(float3 origin,float3 target,bool previous);
bool AcceptAlphaLod(uint id,uint primitive,float2 bary,float lod){ObjectData o=objects[id];if(o.materialOptions.x<.5)return true;float alpha=o.color.a;if(((uint)o.uvMesh.w&1)!=0){uint mesh=(uint)o.uvMesh.z;uint t=primitive*3;float3 b=float3(1-bary.x-bary.y,bary);float2 uv=(VertexUv(mesh,indices[NonUniformResourceIndex(mesh)][t])*b.x+VertexUv(mesh,indices[NonUniformResourceIndex(mesh)][t+1])*b.y+VertexUv(mesh,indices[NonUniformResourceIndex(mesh)][t+2])*b.z)*o.uvMesh.xy;alpha*=MaterialTexture(o,0).SampleLevel(wrapSampler,uv,lod).a;}return alpha>=o.materialOptions.y;}
bool AcceptAlpha(uint id,uint primitive,float2 bary){return AcceptAlphaLod(id,primitive,bary,0);}
// Shadow rays read the alpha cut-out at mip 2 (coverage-preserving alpha mips): shadows are soft and far foliage canopies
// were the bulk of the trace time at mip 0.
#define SHADOW_ALPHA_LOD 2
// Scale-aware fp32 offset, based on the Ray Tracing Gems robust origin method.
float3 OffsetRayOrigin(float3 p,float3 n){
    int3 offset=int3(n*768);int3 bits=asint(p);
    float3 moved=asfloat(bits+int3(p.x<0?-offset.x:offset.x,p.y<0?-offset.y:offset.y,p.z<0?-offset.z:offset.z));
    float3 nearOrigin=p+n*(3.0/65536.0);
    return float3(abs(p.x)<.0625?nearOrigin.x:moved.x,abs(p.y)<.0625?nearOrigin.y:moved.y,abs(p.z)<.0625?nearOrigin.z:moved.z);
}
float DielectricFresnel(float cosine,float incidentIor,float transmittedIor){
    float eta=incidentIor/transmittedIor,cosineSquared=1-eta*eta*(1-cosine*cosine);if(cosineSquared<=0)return 1;
    float transmittedCosine=sqrt(cosineSquared);
    float rs=(incidentIor*cosine-transmittedIor*transmittedCosine)/max(incidentIor*cosine+transmittedIor*transmittedCosine,1e-8);
    float rp=(transmittedIor*cosine-incidentIor*transmittedCosine)/max(transmittedIor*cosine+incidentIor*transmittedCosine,1e-8);
    return .5*(rs*rs+rp*rp);
}
float3 ShadowTransmittance(float3 origin,float3 target);
float PreviousVisibility(float3 origin,float3 target,bool allowGlass){
    float3 delta=target-origin;float distance=length(delta);if(distance<=1e-6)return 1;
    RayDesc ray;ray.Origin=origin;ray.Direction=delta/distance;ray.TMin=.00001;ray.TMax=max(distance-max(.00001,distance*.000001),.00001);
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(previousScene,RAY_FLAG_NONE,2,ray);
    while(q.Proceed())if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE){
        uint id=q.CandidateInstanceID();
        if((!allowGlass||objects[id].emissionGlass.w<.5)&&AcceptAlphaLod(id,q.CandidatePrimitiveIndex()+q.CandidateGeometryIndex(),q.CandidateTriangleBarycentrics(),SHADOW_ALPHA_LOD))q.CommitNonOpaqueTriangleHit();
    }
    return q.CommittedStatus()==COMMITTED_NOTHING?1:0;
}
float OpaqueVisibility(float3 origin,float3 target) {
    float3 delta=target-origin; float distance=length(delta);
    RayDesc ray; ray.Origin=origin; ray.Direction=delta/max(distance,.001); ray.TMin=.00001; ray.TMax=max(distance-max(.00001,distance*.000001),.00001);
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(scene,RAY_FLAG_NONE,2,ray); while(q.Proceed()){if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE&&AcceptAlphaLod(q.CandidateInstanceID(),(q.CandidatePrimitiveIndex()+q.CandidateGeometryIndex()),q.CandidateTriangleBarycentrics(),SHADOW_ALPHA_LOD))q.CommitNonOpaqueTriangleHit();}
    return q.CommittedStatus()==COMMITTED_NOTHING ? 1 : 0;
}
float Visibility(float3 origin,float3 target){if(glassOptions.x>.5){float3 t=ShadowTransmittance(origin,target);return max(t.r,max(t.g,t.b));}return OpaqueVisibility(origin,target);}
// Isotropic Smith GGX, shared by direct evaluation and reflection sampling.
float SmithG1(float cosine,float alphaSquared) {
    return 2*cosine/max(cosine+sqrt(alphaSquared+(1-alphaSquared)*cosine*cosine),1e-7);
}
float3 SampleVisibleGgx(float3 n,float3 v,float alpha,inout uint seed) {
    // Heitz 2018: https://jcgt.org/published/0007/04/01/paper.pdf
    float3 x=normalize(cross(abs(n.z)<.999 ? float3(0,0,1):float3(0,1,0),n));
    float3 y=cross(n,x);
    float3 stretched=normalize(float3(alpha*dot(v,x),alpha*dot(v,y),max(dot(v,n),1e-6)));
    float lengthSquared=dot(stretched.xy,stretched.xy);
    float3 t=lengthSquared>1e-7 ? float3(-stretched.y,stretched.x,0)*rsqrt(lengthSquared):float3(1,0,0);
    float3 b=cross(stretched,t);
    float radius=sqrt(Random(seed)),angle=6.2831853*Random(seed);
    float u=radius*cos(angle),w=radius*sin(angle),blend=.5*(1+stretched.z);
    w=lerp(sqrt(max(0,1-u*u)),w,blend);
    float3 h=u*t+w*b+sqrt(max(0,1-u*u-w*w))*stretched;
    h=normalize(float3(alpha*h.xy,max(h.z,0)));
    return normalize(x*h.x+y*h.y+n*h.z);
}
#include "RtGlass.hlsli"
// Clear coat and sheen (C-4) wrap the base GGX + Lambert BRDF of the current surface. Shading
// code sets rtLobes from the hit object (SetLobes) or a reconstructed surface (SetSurfaceLobes).
// Only the PureRtLobes variant (E999_LOBES_SHADER, selected when the scene has such materials)
// compiles them: the dynamic lobe state cost about 12% GPU time even with no coated surface.
// Layer maps of non-terrain objects (16-bit table slots, 0xffff = none): terrainNormals.y coat | sheen << 16,
// .z anisotropy | detail << 16, .w wrinkle. Detail / wrinkle normal maps apply in every variant (LayerNormals).
uint CharacterType(ObjectData o);
uint LayerSlot(ObjectData o,uint which){if((uint(o.uvMesh.w)&32768)!=0)return RT_NO_TEXTURE;const uint packed=which<2?o.terrainNormals.y:which<4?o.terrainNormals.z:o.terrainNormals.w;const uint slot=(which&1)!=0?packed>>16:packed&65535;return slot==65535?RT_NO_TEXTURE:slot&16383;} // bit 15 of the coat slot: its BA hold the coat normal
float4 LayerSample(uint slot,float2 uv,float footprint){return materialTextures[NonUniformResourceIndex(slot)].SampleLevel(wrapSampler,uv,TableLod(slot,footprint));}
// Authored detail normal map (tiled optical.x times, strength properties.z) and wrinkle map (weight properties.w); t: unit tangent.
// Procedural micro detail (uvMesh.w bits 17-18 kind 1 weave / 2 pores / 3 water waves, 19-23 strength; repeats half in terrainNormals.w >> 16),
// the Raster DetailHeight pattern bump-mapped by finite differences along the UV tangent frame and faded where it would alias.
float DetailHash(float2 p){return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453);}
float DetailHeight(float2 uv,uint kind){
    if(kind==1){const float2 cell=floor(uv);const float over=fmod(abs(cell.x+cell.y),2)<1?1:0;const float warp=sqrt(abs(sin(3.14159265*uv.y))),weft=sqrt(abs(sin(3.14159265*uv.x)));return lerp(weft*.6,warp,over)*(.75+.25*sin(3.14159265*(over>.5?uv.x:uv.y)));}
    const float2 cell=floor(uv),f=frac(uv);float nearest=1;[loop]for(int k=0;k<9;++k){const float2 offset=float2(k%3,k/3)-1,c=offset+float2(DetailHash(cell+offset),DetailHash(cell+offset+17.3))*.8+.1;nearest=min(nearest,length(f-c));}
    return -smoothstep(.32,0,nearest);
}
float3 LayerNormals(ObjectData o,float2 uv,float footprint,float3 n,float3 t){
    const uint detailKind=(uint(o.uvMesh.w)>>17)&3;
    [branch]if(detailKind==3)return WaterNormal(uv,float((uint(o.uvMesh.w)>>19)&31)/31,footprint)*(n.y<0?-1:1); // water surface: UVs are world X / Z metres
    [branch]if(o.emissionGlass.w>.5||CharacterType(o)==4||detailKind==0&&(o.terrainNormals.z>>16)==65535&&(o.terrainNormals.w&65535)==65535)return n;
    const float3 b=cross(n,t);
    [branch]if(detailKind!=0){const float scale=f16tof32(o.terrainNormals.w>>16),fade=saturate(1.5-footprint*scale*2);[branch]if(fade>0){const float2 p=uv*scale;const float e=.04;float3 h;[loop]for(uint k=0;k<3;++k)h[k]=DetailHeight(p+float2(k==1?e:0,k==2?e:0),detailKind);
        const float2 slope=(h.yz-h.x)/e*(float((uint(o.uvMesh.w)>>19)&31)/31*.35*fade);n=normalize(n-t*slope.x-b*slope.y);}}
    uint slot=LayerSlot(o,3);[branch]if(slot!=RT_NO_TEXTURE&&o.properties.z>0){const float s=o.optical.x;float3 m=LayerSample(slot,uv*s,footprint*s).xyz*2-1;m.xy*=o.properties.z;n=normalize(t*m.x+b*m.y+n*max(m.z,.05));}
    slot=LayerSlot(o,4);[branch]if(slot!=RT_NO_TEXTURE&&o.properties.w>0){float3 m=LayerSample(slot,uv,footprint).xyz*2-1;m.xy*=o.properties.w;n=normalize(t*m.x+b*m.y+n*max(m.z,.05));}
    return n;
}
// Clear coat and sheen (C-4) wrap the base GGX + Lambert BRDF of the current surface, plus anisotropy (generic materials).
// Shading code sets rtLobes from the hit (SetLobesAt: factors x maps) or a reconstructed surface (SetSurfaceLobes: the
// values packed into RAB_Surface.tangent by PackLobes). Only the PureRtLobes variant (E999_LOBES_SHADER, selected when
// the scene has such materials) compiles them: the dynamic lobe state cost about 12% GPU time even with no coated surface.
#if E999_LOBES_SHADER
// Coat: IOR 1.5 GGX on the shading normal, sampled with probability coat/2; it attenuates the
// base by (1-coat F(v))(1-coat F(l)). Sheen: Charlie distribution with Neubelt visibility; the
// base is scaled by an approximate sheen albedo. Anisotropy (KHR_materials_anisotropy: alpha along the direction
// = mix(alpha, 1, strength^2), across = alpha) replaces the base GGX: BaseGgx evaluates it and SampleBaseGgx samples it.
// coatN: the clear coat normal map at a hit (0: the shading normal; reconstructed surfaces keep the shading normal).
struct ShadingLobes{float coat,coatAlpha,sheenAlpha;float3 sheen;float aniso;float3 anisoT;float3 coatN;};
static ShadingLobes rtLobes=(ShadingLobes)0;
float3 CoatNormal(float3 n){return any(rtLobes.coatN!=0)?rtLobes.coatN:n;}
void SetLobes(ObjectData o){const float4 lobes=(uint(o.uvMesh.w)&32768)!=0?0:o.layerTiling;rtLobes.coat=lobes.x;rtLobes.coatAlpha=max(lobes.y*lobes.y,.0009);rtLobes.sheenAlpha=max(lobes.z*lobes.z,.0049);const uint s=asuint(lobes.w);rtLobes.sheen=float3(s&255,(s>>8)&255,(s>>16)&255)/255;rtLobes.aniso=0;rtLobes.anisoT=0;rtLobes.coatN=0;}
void SetLobesAt(ObjectData o,float2 uv,float footprint,float3 n,float3 t){
    SetLobes(o);[branch]if((uint(o.uvMesh.w)&32768)!=0||o.emissionGlass.w>.5||CharacterType(o)!=0)return;
    uint slot=LayerSlot(o,0);[branch]if(slot!=RT_NO_TEXTURE){const float4 c=LayerSample(slot,uv,footprint);rtLobes.coat*=c.r;rtLobes.coatAlpha=max(rtLobes.coatAlpha*c.g*c.g,.0009);
        [branch]if((o.terrainNormals.y&32768)!=0&&rtLobes.coat>0){const float2 m=c.ba*2-1;rtLobes.coatN=normalize(t*m.x+cross(n,t)*m.y+n*sqrt(saturate(1-dot(m,m))));}}
    slot=LayerSlot(o,1);[branch]if(slot!=RT_NO_TEXTURE){const float4 s=LayerSample(slot,uv,footprint);rtLobes.sheen*=s.rgb;rtLobes.sheenAlpha=max(rtLobes.sheenAlpha*s.a*s.a,.0049);}
    float strength=saturate(o.optical.z);float2 direction=float2(1,0);
    slot=LayerSlot(o,2);[branch]if(slot!=RT_NO_TEXTURE){const float3 a=LayerSample(slot,uv,footprint).rgb;direction=a.rg*2-1;strength*=a.b;}
    [branch]if(strength>0){const float c=cos(o.optical.w),s=sin(o.optical.w);direction=float2(c*direction.x-s*direction.y,s*direction.x+c*direction.y);float3 d=t*direction.x+cross(n,t)*direction.y;d-=n*dot(d,n);if(dot(d,d)>1e-8){rtLobes.aniso=strength;rtLobes.anisoT=normalize(d);}}
}
// RAB_Surface.tangent of generic surfaces: x = coat | coat roughness << 7 | sheen roughness << 14 | anisotropy << 21 (7 bits each),
// y = sheen rgb (8 bits each), z = octahedral anisotropy direction (14 + 14 bits); bit 29 set in all three (finite, nonzero).
float2 OctEncode(float3 v){v/=abs(v.x)+abs(v.y)+abs(v.z);float2 e=v.z>=0?v.xy:(1-abs(v.yx))*float2(v.x>=0?1:-1,v.y>=0?1:-1);return e*.5+.5;}
float3 OctDecode(float2 e){e=e*2-1;float3 v=float3(e,1-abs(e.x)-abs(e.y));if(v.z<0)v.xy=(1-abs(v.yx))*float2(v.x>=0?1:-1,v.y>=0?1:-1);return normalize(v);}
float3 PackLobes(){
    const uint marker=1u<<29;const uint x=marker|uint(saturate(rtLobes.coat)*127+.5)|(uint(saturate(sqrt(sqrt(rtLobes.coatAlpha)))*127+.5)<<7)|(uint(saturate(sqrt(sqrt(rtLobes.sheenAlpha)))*127+.5)<<14)|(uint(saturate(rtLobes.aniso)*127+.5)<<21);
    const uint y=marker|uint(saturate(rtLobes.sheen.r)*255+.5)|(uint(saturate(rtLobes.sheen.g)*255+.5)<<8)|(uint(saturate(rtLobes.sheen.b)*255+.5)<<16);
    const float2 e=rtLobes.aniso>0?OctEncode(rtLobes.anisoT):.5;const uint z=marker|uint(saturate(e.x)*16383+.5)|(uint(saturate(e.y)*16383+.5)<<14);
    return float3(asfloat(x),asfloat(y),asfloat(z));
}
void SetSurfaceLobes(uint objectId,float3 packed){
    if(objectId==0){rtLobes=(ShadingLobes)0;return;}const ObjectData o=objects[objectId-1];const uint y=asuint(packed.y);
    [branch]if(CharacterType(o)!=0||((y>>29)&1)==0){SetLobes(o);return;}
    const uint x=asuint(packed.x),z=asuint(packed.z);const float coatRoughness=float((x>>7)&127)/127,sheenRoughness=float((x>>14)&127)/127;
    rtLobes.coat=float(x&127)/127;rtLobes.coatAlpha=max(coatRoughness*coatRoughness,.0009);rtLobes.sheenAlpha=max(sheenRoughness*sheenRoughness,.0049);rtLobes.sheen=float3(y&255,(y>>8)&255,(y>>16)&255)/255;
    rtLobes.aniso=float((x>>21)&127)/127;rtLobes.anisoT=rtLobes.aniso>0?OctDecode(float2(z&16383,(z>>14)&16383)/16383):0;
}
// The lobes of a hit packed for a reconstructed surface, leaving the current rtLobes as they were.
float3 PackLobesAt(ObjectData o,float2 uv,float footprint,float3 n,float3 t){const ShadingLobes saved=rtLobes;SetLobesAt(o,uv,footprint,n,t);const float3 packed=PackLobes();rtLobes=saved;return packed;}
bool HasLobes(){return rtLobes.coat>0||any(rtLobes.sheen>0)||rtLobes.aniso>0;}
float CoatProbability(){return rtLobes.coat*.5;}
void LayerLobes(float3 n,float3 v,float3 l,float roughness,inout float3 specular,inout float3 diffuse,inout float pdf){
    const float ndl=max(dot(n,l),1e-6),ndv=max(dot(n,v),1e-6);const float3 h=normalize(v+l);const float ndh=saturate(dot(n,h)),vdh=saturate(dot(v,h));
    [branch]if(any(rtLobes.sheen>0)){const float inverse=1/rtLobes.sheenAlpha,distribution=(2+inverse)*pow(max(1-ndh*ndh,1e-6),.5*inverse)/6.2831853,visibility=1/(4*(ndl+ndv-ndl*ndv));
        const float scale=1-max(rtLobes.sheen.r,max(rtLobes.sheen.g,rtLobes.sheen.b))*.157;specular*=scale;diffuse=diffuse*scale+rtLobes.sheen*distribution*visibility;}
    [branch]if(rtLobes.coat>0){const float3 cn=CoatNormal(n);const float cdl=max(dot(cn,l),1e-6),cdv=max(dot(cn,v),1e-6),cdh=saturate(dot(cn,h));
        const float a2=rtLobes.coatAlpha*rtLobes.coatAlpha,denominator=cdh*cdh*(a2-1)+1,distribution=a2/(3.14159265*denominator*denominator);
        const float fresnel=.04+.96*pow(1-vdh,5),attenuation=(1-rtLobes.coat*(.04+.96*pow(1-cdv,5)))*(1-rtLobes.coat*(.04+.96*pow(1-cdl,5)));
        specular=specular*attenuation+rtLobes.coat*distribution*SmithG1(cdl,a2)*SmithG1(cdv,a2)*fresnel/(4*cdl*cdv);diffuse*=attenuation;
        const float coatProbability=CoatProbability();pdf=(1-coatProbability)*pdf+coatProbability*distribution*SmithG1(cdv,a2)/(4*cdv);}
}
#else
struct ShadingLobes{float coat,coatAlpha,sheenAlpha;float3 sheen;float aniso;float3 anisoT;float3 coatN;};
static const ShadingLobes rtLobes={0,1,1,float3(0,0,0),0,float3(0,0,0),float3(0,0,0)};
float3 CoatNormal(float3 n){return n;}
void SetLobes(ObjectData o){}
void SetLobesAt(ObjectData o,float2 uv,float footprint,float3 n,float3 t){}
float3 PackLobes(){return 0;}
float3 PackLobesAt(ObjectData o,float2 uv,float footprint,float3 n,float3 t){return 0;}
void SetSurfaceLobes(uint objectId,float3 packed){}
bool HasLobes(){return false;}
float CoatProbability(){return 0;}
void LayerLobes(float3 n,float3 v,float3 l,float roughness,inout float3 specular,inout float3 diffuse,inout float pdf){}
#endif
// Base specular GGX of the current surface: isotropic, or anisotropic (KHR_materials_anisotropy) in the lobes variant.
// distribution D(h), Smith G1 toward v and l; SampleBaseGgx draws a visible-normal half vector from the same lobe.
float AnisotropicG1(float3 n,float3 T,float3 B,float3 w,float at,float ab){const float nw=max(dot(n,w),1e-6),tw=dot(T,w),bw=dot(B,w);return 2*nw/(nw+sqrt(at*at*tw*tw+ab*ab*bw*bw+nw*nw));}
void BaseGgx(float3 n,float3 v,float3 l,float roughness,out float distribution,out float g1v,out float g1l){
    const float3 h=normalize(v+l);const float ndh=saturate(dot(n,h)),alpha=roughness*roughness,a2=alpha*alpha;
    [branch]if(rtLobes.aniso>0){const float3 T=rtLobes.anisoT,B=cross(n,T);const float at=max(lerp(alpha,1,rtLobes.aniso*rtLobes.aniso),.002),ab=max(alpha,.002);
        const float th=dot(T,h),bh=dot(B,h),d=th*th/(at*at)+bh*bh/(ab*ab)+ndh*ndh;distribution=1/(3.14159265*at*ab*d*d);g1v=AnisotropicG1(n,T,B,v,at,ab);g1l=AnisotropicG1(n,T,B,l,at,ab);return;}
    const float denominator=ndh*ndh*(a2-1)+1;distribution=a2/(3.14159265*denominator*denominator);g1v=SmithG1(max(dot(n,v),1e-6),a2);g1l=SmithG1(max(dot(n,l),1e-6),a2);
}
float3 SampleBaseGgx(float3 n,float3 v,float roughness,inout uint seed){
    [branch]if(rtLobes.aniso>0){// Heitz 2018 with alpha_x along the anisotropy direction, alpha_y across it.
        const float alpha=roughness*roughness,at=max(lerp(alpha,1,rtLobes.aniso*rtLobes.aniso),.002),ab=max(alpha,.002);const float3 x=rtLobes.anisoT,y=cross(n,x);
        const float3 stretched=normalize(float3(at*dot(v,x),ab*dot(v,y),max(dot(v,n),1e-6)));const float lengthSquared=dot(stretched.xy,stretched.xy);
        const float3 t=lengthSquared>1e-7?float3(-stretched.y,stretched.x,0)*rsqrt(lengthSquared):float3(1,0,0),b=cross(stretched,t);
        const float radius=sqrt(Random(seed)),angle=6.2831853*Random(seed);float u=radius*cos(angle),w=radius*sin(angle);w=lerp(sqrt(max(0,1-u*u)),w,.5*(1+stretched.z));
        float3 h=u*t+w*b+sqrt(max(0,1-u*u-w*w))*stretched;h=normalize(float3(at*h.x,ab*h.y,max(h.z,0)));return normalize(x*h.x+y*h.y+n*h.z);}
    return SampleVisibleGgx(n,v,roughness*roughness,seed);
}float3 DiffuseBrdf(float3 n,float3 v,float3 l,float3 color,float metallic){float3 h=normalize(v+l),f0=lerp(.04.xxx,color,metallic),f=f0+(1-f0)*pow(1-saturate(dot(v,h)),5);return (1-f)*(1-metallic)*color/3.14159265;}
// Local-light loops. Up to RT_FULL_LIGHT_LOOP lights are evaluated exactly (the
// original behaviour). Larger scenes (up to RT_MAX_LIGHTS) take RT_LIGHT_SAMPLES
// RIS picks per shading point from RT_LIGHT_CANDIDATES uniform candidates with an
// unshadowed power/distance target, so the cost no longer grows with the count.
// The exact loop only traces shadow rays for lights whose range reaches the point, so its
// cost follows the lights near each pixel. 8 was too low for real rooms: a corridor of 15
// lamps fell back to 2 RIS picks (ReSTIR DI then reused them) and RR smeared the noise into
// warped, blotchy lighting on a still camera. 32 keeps such scenes exact.
// RT_FULL_LIGHT_LOOP (32) lives in RtSceneLimits.h: the renderer builds the light grid only above it.
#define RT_LIGHT_SAMPLES 2
#define RT_LIGHT_CANDIDATES 16
float LightTarget(LightData l,float3 p){float3 d=l.positionRange.xyz-p;float distance2=dot(d,d),range=l.positionRange.w;if(l.colorIntensity.w<=0||distance2>=range*range)return 0;float fade=saturate(1-pow(sqrt(distance2)/range,4));return dot(l.colorIntensity.rgb,float3(.2126,.7152,.0722))*l.colorIntensity.w*fade*fade/max(distance2,.04);}
// Secondary path vertices (bounce >= 1) take one RIS-selected light instead of the full loop: their
// contribution is already an indirect estimate, so per-light shadow rays there cost far more than they add.
static bool rtIndirectLights=false;
// Distance to the light behind the strongest primary direct-light highlight. A highlight on a glossy
// floor is the light's mirror image, so it is DLSS RR's specular hit distance where no specular ray was
// traced; with 0 RR moved highlights with the floor and they tore and trailed while the camera moved.
static float rtLightSpecularPeak=0,rtLightSpecularDistance=0;
// Primary direct lighting (diffuse / specular) of the last TraceImage call: the DI denoiser gets it apart from NRD (indirect only).
static float3 rtPrimaryDirectDiffuse=0,rtPrimaryDirectSpecular=0;
void NoteLightHighlight(float3 specular,float distance){const float peak=dot(specular,float3(.2126,.7152,.0722));if(peak>rtLightSpecularPeak){rtLightSpecularPeak=peak;rtLightSpecularDistance=distance;}}
// The list is the point's light-grid cell when the scene has more than RT_FULL_LIGHT_LOOP lights, so a point
// reached by at most 32 of 10000 lights is still shaded exactly.
uint LightLoopCount(LightList list){const uint count=list.count;if(rtIndirectLights)return min(count,1u);return count<=LightListExact(list)?count:RT_LIGHT_SAMPLES;}
// Light index for loop iteration k and its estimator weight (exactly 1 in the full loop).
uint LightLoopIndex(uint k,LightList list,float3 p,inout uint seed,out float weight){
    uint count=list.count;weight=1;if(count<=(rtIndirectLights?1u:LightListExact(list)))return LightListLight(list,k);
    uint selected=0;float selectedTarget=0,sum=0;
    if(list.grid){
        // Grid list: one candidate per stratum (min(count, RT_LIGHT_CANDIDATES) equal slices, a short list is enumerated).
        // Each light lies in one stratum, so its RIS weight is target * stratum size (disjoint strategies, no 1/M).
        const uint strata=min(count,uint(RT_LIGHT_CANDIDATES));
        for(uint c=0;c<strata;++c){const uint begin=c*count/strata,size=(c+1)*count/strata-begin;uint i=LightListLight(list,begin+min(uint(Random(seed)*float(size)),size-1));float target=LightTarget(lights[i],p),w=target*float(size);sum+=w;if(w>0&&Random(seed)*sum<w){selected=i;selectedTarget=target;}}
        weight=selectedTarget>0?sum/(selectedTarget*float(LightLoopCount(list))):0;return selected;}
    for(uint c=0;c<RT_LIGHT_CANDIDATES;++c){uint i=min(uint(Random(seed)*count),count-1);float target=LightTarget(lights[i],p);sum+=target;if(target>0&&Random(seed)*sum<target){selected=i;selectedTarget=target;}}
    // RIS: (1/M) sum(target/sourcePdf) / target(selected), source pdf 1/count, averaged over the samples.
    weight=selectedTarget>0?sum*float(count)/(float(RT_LIGHT_CANDIDATES)*selectedTarget*float(LightLoopCount(list))):0;
    return selected;
}
#if E999_NEURAL_SHADER
#include "RtNeural.hlsli"
#endif
float3 Direct(float3 p,float3 n,float3 v,float3 color,float roughness,float metallic,inout uint seed,out float3 diffuseLight) {
    diffuseLight=0;float3 result=0; float3 f0=lerp(.04.xxx,color,metallic);
    const LightList lightList=LightListAt(p);const uint lightLoops=LightLoopCount(lightList);
    for(uint k=0;k<lightLoops;++k) {
        float lightWeight;uint i=LightLoopIndex(k,lightList,p,seed,lightWeight);if(lightWeight<=0)continue;
        LightData l=lights[i]; float3 delta=l.positionRange.xyz-p;
        float distance=length(delta); if(distance>=l.positionRange.w || l.colorIntensity.w<=0) continue;
        float3 direction=delta/max(distance,.001); float ndl=saturate(dot(n,direction)); if(ndl<=0) continue;
        float cone=l.options.x>.5 ? smoothstep(l.options.y,l.directionInner.w,dot(-direction,l.directionInner.xyz)) : 1;
        if(cone<=0) continue;
        float fade=saturate(1-pow(distance/l.positionRange.w,4));
        float3 h=normalize(direction+v); float ndv=max(dot(n,v),.001); float ndh=saturate(dot(n,h)); float vdh=saturate(dot(v,h));
        float distribution,g1v,g1l;BaseGgx(n,v,direction,roughness,distribution,g1v,g1l);
        float geometry=g1l*g1v;
        float3 fresnel=f0+(1-f0)*pow(1-vdh,5);
        float3 diffuse=(1-fresnel)*(1-metallic)*color/3.14159265,specular=distribution*geometry*fresnel/max(4*ndl*ndv,.001);float ignoredPdf=0;[branch]if(HasLobes())LayerLobes(n,v,direction,roughness,specular,diffuse,ignoredPdf);
#if E999_NEURAL_SHADER
        const float3 brdf=NeuralBrdf(n,v,direction,color,roughness,metallic);
#else
        const float3 brdf=diffuse+specular;
#endif
        float3 visibility=1;
        if(l.options.z>.5) {
            float3 tangent=normalize(cross(direction,abs(direction.y)<.95 ? float3(0,1,0):float3(1,0,0)));
            float angle=Random(seed)*6.2831853; float radius=.08*sqrt(Random(seed));
            float3 emitter=l.positionRange.xyz+radius*(cos(angle)*tangent+sin(angle)*cross(direction,tangent));
            visibility=ShadowTransmittance(OffsetRayOrigin(p,n),emitter);
        }
        float3 lighting=l.colorIntensity.rgb*l.colorIntensity.w*(fade*fade/max(distance*distance,.04))*ndl*cone*visibility*lightWeight;result+=brdf*lighting;if(!rtIndirectLights)NoteLightHighlight(specular*lighting,distance);diffuseLight+=DiffuseBrdf(n,v,direction,color,metallic)*lighting;
    }
    return result;
}
float3 EvaluateBrdfAo(float3 n,float3 v,float3 l,float3 color,float roughness,float metallic,float occlusion,out float pdf);
float3 EvaluateBrdf(float3 n,float3 v,float3 l,float3 color,float roughness,float metallic,out float pdf){return EvaluateBrdfAo(n,v,l,color,roughness,metallic,1,pdf);}
// occlusion (material AO) scales the diffuse lobe like the path tracer's indirect continuation; direct lighting passes 1.
float3 EvaluateBrdfAo(float3 n,float3 v,float3 l,float3 color,float roughness,float metallic,float occlusion,out float pdf){
 float ndl=max(dot(n,l),0),ndv=max(dot(n,v),1e-6);float3 h=normalize(v+l);float distribution,g1v,g1l;BaseGgx(n,v,l,roughness,distribution,g1v,g1l);float3 f0=lerp(.04.xxx,color,metallic),f=f0+(1-f0)*pow(1-saturate(dot(v,h)),5);float probability=pathOptions.x>.5?lerp(.25,1,metallic):1;pdf=probability*distribution*g1v/(4*ndv)+(1-probability)*ndl/3.14159265;float3 specular=distribution*g1l*g1v*f/(4*max(ndl,1e-6)*ndv),diffuse=(1-f)*(1-metallic)*occlusion*color/3.14159265;[branch]if(HasLobes())LayerLobes(n,v,l,roughness,specular,diffuse,pdf);return specular+diffuse;
}
float PowerHeuristic(float a,float b){float scale=max(a,b);if(scale<=0)return 0;a/=scale;b/=scale;return a*a/(a*a+b*b);}
float EmissivePdfFrame(uint id,uint primitive,float3 source,float3 hit,bool previous){ObjectData o=objects[id];uint mesh=(uint)o.uvMesh.z,t=primitive*3;float3 p0=mul(float4((previous?VertexPreviousPosition(mesh,indices[NonUniformResourceIndex(mesh)][t]):VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][t])),1),(previous?o.previousWorld:o.world)).xyz,p1=mul(float4((previous?VertexPreviousPosition(mesh,indices[NonUniformResourceIndex(mesh)][t+1]):VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][t+1])),1),(previous?o.previousWorld:o.world)).xyz,p2=mul(float4((previous?VertexPreviousPosition(mesh,indices[NonUniformResourceIndex(mesh)][t+2]):VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][t+2])),1),(previous?o.previousWorld:o.world)).xyz;float3 areaNormal=cross(p1-p0,p2-p0);float twiceArea=length(areaNormal);if(twiceArea<1e-10)return 0;float3 delta=hit-source;float squaredDistance=dot(delta,delta);float cosine=abs(dot(areaNormal/twiceArea,normalize(delta)));return squaredDistance*2/max(twiceArea*cosine*lightingOptions.x*o.materialOptions.w,1e-12);}
float EmissivePdf(uint id,uint primitive,float3 source,float3 hit){return EmissivePdfFrame(id,primitive,source,hit,false);}
float3 DirectEmissive(float3 p,float3 n,float3 v,float3 color,float roughness,float metallic,inout uint seed,bool continuation,out float3 diffuseLight){
 diffuseLight=0;uint count=(uint)lightingOptions.x;if(count==0)return 0;uint id=emissiveObjects[min(uint(Random(seed)*count),count-1)];ObjectData o=objects[id];uint mesh=(uint)o.uvMesh.z,triangleId=min(uint(Random(seed)*o.materialOptions.w),(uint)o.materialOptions.w-1),t=triangleId*3;uint i0=indices[NonUniformResourceIndex(mesh)][t],i1=indices[NonUniformResourceIndex(mesh)][t+1],i2=indices[NonUniformResourceIndex(mesh)][t+2];float u=sqrt(Random(seed)),w=Random(seed);float3 bary=float3(1-u,u*(1-w),u*w);if(!AcceptAlpha(id,triangleId,bary.yz))return 0;float3 target=mul(float4(VertexPosition(mesh,i0)*bary.x+VertexPosition(mesh,i1)*bary.y+VertexPosition(mesh,i2)*bary.z,1),o.world).xyz;float3 delta=target-p;float squaredDistance=dot(delta,delta);if(squaredDistance<1e-8)return 0;float3 direction=delta*rsqrt(squaredDistance);float ndl=dot(n,direction);if(ndl<=0)return 0;float lightPdf=EmissivePdf(id,triangleId,p,target),brdfPdf;if(lightPdf<=0)return 0;float3 brdf=EvaluateBrdf(n,v,direction,color,roughness,metallic,brdfPdf);float3 lighting=EmissionAtTriangle(o,triangleId,bary.yz)*ndl*((continuation?PowerHeuristic(lightPdf,brdfPdf):1)/lightPdf)*ShadowTransmittance(OffsetRayOrigin(p,n),target);diffuseLight=DiffuseBrdf(n,v,direction,color,metallic)*lighting;return brdf*lighting;
}
// Importance sample the RT-owned analytic sky by luminance (linear in direction.y).
// Environment NEE and BSDF misses use the same solid-angle PDF and power MIS.
float SkyPdf(float3 direction){
    float3 a=(float3(.012,.016,.024)+float3(.12,.17,.24))*.5;
    float3 b=(float3(.12,.17,.24)-float3(.012,.016,.024))*.5;
    float mean=dot(a,float3(.2126,.7152,.0722)),slope=dot(b,float3(.2126,.7152,.0722));
    return (mean+slope*direction.y)/(12.5663706*mean);
}
float3 SampleSky(inout uint seed){
    float mean=dot(float3(.066,.093,.132),float3(.2126,.7152,.0722));
    float slope=dot(float3(.054,.077,.108),float3(.2126,.7152,.0722));
    float y=clamp((-mean+sqrt((mean-slope)*(mean-slope)+4*mean*slope*Random(seed)))/slope,-1,1);
    float phi=6.2831853*Random(seed),r=sqrt(max(0,1-y*y));return float3(r*cos(phi),y,r*sin(phi));
}
// Sun + sky NEE with MIS against BSDF hits. includeSky=false samples the sun only (no-GI mode).
// Sun shadow rays reach 20 km so distant terrain shadows; sky rays 300 m.
float3 DirectSky(float3 p,float3 n,float3 v,float3 color,float roughness,float metallic,inout uint seed,bool continuation,out float3 diffuseLight,bool includeSky=true){
    diffuseLight=0;float3 result=0;const uint last=includeSky?2:1;
    [loop]for(uint k=SkyLightFirst();k<last;++k){
        float3 direction,radiance;float lightPdf,distance;SkyLightSample(k,seed,direction,radiance,lightPdf,distance);float cosine=dot(n,direction);if(cosine<=0)continue;
        float pdf;float3 brdf=EvaluateBrdf(n,v,direction,color,roughness,metallic,pdf);
        float3 lighting=radiance*cosine*((continuation?PowerHeuristic(lightPdf,pdf):1)/lightPdf)*ShadowTransmittance(OffsetRayOrigin(p,n),p+direction*distance);diffuseLight+=DiffuseBrdf(n,v,direction,color,metallic)*lighting;result+=brdf*lighting;
    }
    return result;
}
// Directional specular reflectance fit recommended by the Streamline RR guide.
float3 SpecularReflectance(float3 f0,float alpha,float ndv){float4 x=float4(1,abs(ndv),ndv*ndv,abs(ndv)*ndv*ndv),y=float4(1,alpha,alpha*alpha,alpha*alpha*alpha);float2x2 m1=float2x2(.99044,-1.28514,1.29678,-.755907);float3x3 m2=float3x3(1,2.92338,59.4188,20.3225,-27.0302,222.592,121.563,626.13,316.627);float2x2 m3=float2x2(.0365463,3.32707,9.0632,-9.04756);float3x3 m4=float3x3(1,3.59685,-1.36772,9.04401,-16.3174,9.22949,5.56589,19.7886,-20.2123);float bias=dot(mul(m1,x.xy),y.xy)/max(dot(mul(m2,x.xyw),y.xyw),1e-6),scale=dot(mul(m3,x.xy),y.xy)/max(dot(mul(m4,x.xzw),y.xyw),1e-6);bias*=saturate(f0.g*50);return saturate(f0*max(0,scale)+max(0,bias));}
uint CharacterType(ObjectData o);
float3 HairEvaluate(ObjectData o,float3 n,float3 t,float3 v,float3 l,float3 color,float roughness,out float pdf);
float3 CharacterTangent(float3 n,float3 p0,float3 p1,float3 p2,float2 uv0,float2 uv1,float2 uv2);
#include "RtxdiBridge.hlsli"
#include "RtNativeHair.hlsli"
#include "RtParallax.hlsli"
#include "RtSurfaceTrace.hlsli"
#include "RtFluid.hlsli"
#include "RtGlassShadow.hlsli"
#include "RtCharacter.hlsli"
#include "SkinRandomWalk.hlsli"
// Scale a radiance sample so its exposed luminance stays below limit. Used to
// suppress fireflies; exposure-relative so bright and dark scenes behave alike.
// Auto exposure state written by ExposureMain: x linear exposure, y EV, z measured luminance, w valid.
RWStructuredBuffer<float4> exposureState:register(u0,space5);
float SceneExposure(){return postOptions.w>.5?exposureState[0].x:counts.y;}
float3 ClampExposed(float3 radiance,float limit){float exposed=dot(radiance,float3(.2126,.7152,.0722))*SceneExposure();return exposed>limit?radiance*(limit/exposed):radiance;}
float FogPhase(float cosine){float g=fogOptions.w;return (1-g*g)/(12.5663706*pow(max(1+g*g-2*g*cosine,1e-6),1.5));}
#include "RtVolume.hlsli"
#include "RtFluidLighting.hlsli"
float3 CameraFogWithTransmission(float3 color,RayDesc cameraRay,float depth,inout uint seed,out float surfaceTransmission){
    surfaceTransmission=1;
    // NVIDIA Flow smoke/fire in front of the surface, then the fog.
    float fluidTransmission;color=FluidCamera(color,cameraRay,depth,seed,fluidTransmission);
    if(volumeOptions.x>0){color=HeterogeneousFog(color,cameraRay,depth,seed,surfaceTransmission);surfaceTransmission*=fluidTransmission;return color;}
    float distance=max(depth-fogOptions.y,0),sigma=fogOptions.x;surfaceTransmission=fluidTransmission;if(sigma<=0||distance<=0)return color;
    float transmission=exp(-sigma*distance),mass=1-transmission;surfaceTransmission=transmission*fluidTransmission;
    // Exponential free-flight importance sampling analytically integrates extinction.
    float sampleDistance=fogOptions.y-log(max(1-Random(seed)*mass,1e-7))/sigma;
    float3 position=cameraRay.Origin+cameraRay.Direction*sampleDistance,scattering=0;
    uint lightCount=uint(counts.x+diOptions.w);
    if(lightCount>0){
        uint index=PtChooseLightAt(Random(seed),position);RAB_Surface volume=RAB_EmptySurface();volume.position=position;
        float2 lightUv;lightUv.x=Random(seed);lightUv.y=Random(seed);RAB_LightSample light=RAB_SamplePolymorphicLight(RAB_LoadLightInfo(index,false),volume,lightUv);ApplyEmissionMap(light,index,lightUv);
        float3 delta=light.position-position;if(dot(delta,delta)>1e-8)scattering+=light.incident/PtLightSelectionPdfAt(index,position)*FogPhase(dot(normalize(delta),cameraRay.Direction))*(light.shadow?ShadowTransmittance(position,light.position):1);
    }
    // Sky and sun in-scattering (shadowed sun samples give light shafts).
    [loop]for(uint k=SkyLightFirst();k<2;++k){float3 skyDirection,skyRadiance;float skyPdf,skyDistance;SkyLightSample(k,seed,skyDirection,skyRadiance,skyPdf,skyDistance);scattering+=skyRadiance*(FogPhase(dot(skyDirection,cameraRay.Direction))/skyPdf)*ShadowTransmittance(position,position+skyDirection*skyDistance);}
    // Free-flight samples next to a local light hit the 1/d^2 singularity.
    return color*transmission+ClampExposed(scattering*(mass*fogOptions.z),1);
}
// Deterministic homogeneous fog over a sky (miss) pixel; heterogeneous volumes keep their own sky handling off.
#define SKY_FOG_DISTANCE 500.0
float3 SkyFog(float3 color,float3 direction){if(volumeOptions.x>0||fogOptions.x<=0)return color;float transmission=exp(-fogOptions.x*SKY_FOG_DISTANCE);float3 horizon=normalize(float3(direction.x,.05,direction.z));return color*transmission+Sky(horizon)*(fogOptions.z*(1-transmission));}
float3 CameraFog(float3 color,RayDesc cameraRay,float depth,inout uint seed){float ignored;return CameraFogWithTransmission(color,cameraRay,depth,seed,ignored);}
// NRD only filters diffuse/specular; glass, fog and volume residuals stay 1 spp.
// Progressively average them while the view is unchanged (z resets on any
// camera/light/object change, so the same-pixel history cannot ghost).
float3 VolumeResidual(uint2 pixel,float3 residual){if(nrdOptions.x>.5){if(nrdOptions.z>0)residual=lerp(residual,volumeHistory[pixel].rgb,nrdOptions.z);volumeHistory[pixel]=float4(residual,1);}return residual;}
#if E999_SHARC_SHADER
#include "SharcBridge.hlsli"
#endif
#if E999_NRC_SHADER
#include "NrcBridge.hlsli"
#endif
// Path-space firefly clamp for bounce>=1. One low-pdf indirect sample can be
// thousands of times brighter than its neighbours and survives every temporal
// filter. The limit is exposure-relative (near white after Filmic), so it
// adapts to bright and dark scenes; primary-hit lighting is untouched.
// Firefly control: indirect bounces at exposed luminance 1.5 (caustic-like paths from small bright lights and metals
// converge far too slowly), primary direct light at 12 (above the Filmic
// shoulder, so only rare extreme light samples - small bright emitters picked by ReSTIR - are cut).
// Direct light (bounce 0) stays unclamped: clamping it biases rare bright samples (RIS over many lights
// lost ~3% energy, RtManyLightsTests). Isolated primary fireflies are removed in post (BasePostHdr).
float3 ClampIndirect(float3 contribution,uint bounce){return bounce==0?contribution:ClampExposed(contribution,1.5);}
float3 TraceImage(uint2 pixel,RayDesc ray,inout uint seed,out float3 firstNormal,out uint firstId,out float firstDistance,out float4 materialNormal,out float3 diffuseGuide,out float3 specularGuide,out float specularDistance,out float3 previousPosition,out float3 diffuseRadiance,out float3 specularRadiance,out float diffuseDistance,out float3 giDiffuseFraction,out float3 guideEmission) {
    guideEmission=0;
    giDiffuseFraction=-1;diffuseRadiance=0;specularRadiance=0;diffuseDistance=0;float3 primaryDiffuse=0,primarySpecularRadiance=0,primaryEmission=0,primaryDiffuseFraction=0;
    previousPosition=0;materialNormal=0;diffuseGuide=0;specularGuide=0;specularDistance=0;bool primarySpecular=false;rtLightSpecularPeak=0;
    firstNormal=0;firstId=0;firstDistance=RT_FAR_PLANE;
    float coneWidth=0,coneAngle=2/max(parameters.y,1);
    uint mediumIds[8];float mediumIors[8];float3 mediumAbsorption[8];uint mediumDepth=0;int spectralChannel=-1;
    bool restirPrimaryUsed=false;
    RAB_Surface giPrimary=RAB_EmptySurface();float3 giBase=0,giThroughput=0,giPosition=0,giNormal=0,giTail=0;float giPdf=0;bool giCandidate=false;
    float previousPdf=0;float3 previousSurface=ray.Origin;bool previousDelta=true;
    float3 radiance=0,throughput=1;bool russianRouletteAllowed=true;
#if E999_NRC_SHADER
    NrcContext neural=CacheContext(pixel);NrcPathState neuralState=NrcCreatePathState(nrcConstants,Random(seed));russianRouletteAllowed=NrcCanUseRussianRoulette(neuralState);
#endif
#if SHARC_UPDATE
    SharcState cacheState;SharcInit(cacheState);SharcParameters cache=CacheParameters();
#endif
    for(uint bounce=0;bounce<(uint)pathOptions.y;++bounce) {
#if E999_SER_SHADER
        // Reorder before starting traversal; no RayQuery object spans the
        // reordering call. RNG and path state remain attached to their pixel.
        float3 magnitude=abs(ray.Direction);uint axis=magnitude.x>=magnitude.y&&magnitude.x>=magnitude.z?0:(magnitude.y>=magnitude.z?1:2);
        uint directionHint=(ray.Direction.x>=0?1u:0u)|(ray.Direction.y>=0?2u:0u)|(ray.Direction.z>=0?4u:0u)|(axis<<3);
        NvReorderThread(directionHint,5);
#endif
        #if SHARC_UPDATE
        // SHaRC propagates segment weights internally; do not apply cumulative
        // path weights a second time to the update lighting estimate.
        throughput=1;
#endif
        RayQuery<RAY_FLAG_NONE> q;
        q.TraceRayInline(scene,RAY_FLAG_NONE,1,ray); while(q.Proceed()){if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE&&AcceptAlpha(q.CandidateInstanceID(),(q.CandidatePrimitiveIndex()+q.CandidateGeometryIndex()),q.CandidateTriangleBarycentrics()))q.CommitNonOpaqueTriangleHit();}
        if(q.CommittedStatus()==COMMITTED_NOTHING) {
            float3 sky=Sky(ray.Direction)*(previousDelta?1:PowerHeuristic(previousPdf,SkyPdf(ray.Direction)))+SunMiss(ray.Direction,previousPdf,previousDelta);
            // Stars per pixel for camera rays and mirror reflections (the sky texture is too coarse for points); clouds then cover them.
            [branch]if(nightOptions.y>0&&(bounce==0||previousDelta)){const float4 a=mul(float4(0,0,1,1),inverseVp),b=mul(float4(2/parameters.y,0,1,1),inverseVp);const float pixelAngle=acos(saturate(dot(normalize(a.xyz/a.w-eye.xyz),normalize(b.xyz/b.w-eye.xyz))));sky+=NightStars(ray.Direction,nightOptions.z,nightOptions.y,pixelAngle);}
            // Volumetric clouds in front of the sky for camera rays and mirror-like reflections.
            [branch]if(CloudsOn()&&(bounce==0||previousDelta)){const float4 cloud=CloudMarch(ray.Origin,ray.Direction,seed);sky=sky*cloud.a+cloud.rgb+LightningFlash(ray.Direction,weatherLight.rgb)*(1-cloud.a);} // lightning lights the clouds from inside
            // Storm lightning bolt below the cloud base, for camera rays and mirror-like reflections.
            [branch]if(weatherLightning.z>0&&(bounce==0||previousDelta)){const float4 a=mul(float4(0,0,1,1),inverseVp),b=mul(float4(2/parameters.y,0,1,1),inverseVp);sky+=LightningBolt(ray.Direction,acos(saturate(dot(normalize(a.xyz/a.w-eye.xyz),normalize(b.xyz/b.w-eye.xyz)))),weatherLight.rgb);}
#if SHARC_UPDATE
            SharcUpdateMiss(cache,cacheState,sky);
#endif
            {float3 added=ClampIndirect(throughput*sky,bounce);radiance+=added;if(giCandidate)giTail+=added;}
#if E999_NRC_SHADER
            NrcUpdateOnMiss(neuralState);
#endif
            break;
        }
        if(bounce==1&&(primarySpecular||nrdOptions.x>.5))specularDistance=q.CommittedRayT();if(bounce>=1&&(!primarySpecular||nrdOptions.x>.5))diffuseDistance+=q.CommittedRayT();
        uint id=q.CommittedInstanceID(); ObjectData o=objects[id]; uint mesh=(uint)o.uvMesh.z;
        if(mediumDepth>0){float3 attenuation=exp(-mediumAbsorption[mediumDepth-1]*q.CommittedRayT());
#if SHARC_UPDATE
            SharcSetThroughput(cacheState,attenuation);
#else
            throughput*=attenuation;
#endif
        }
        uint i0,i1,i2;float2 bary;float3 b,n,p=ray.Origin+ray.Direction*q.CommittedRayT();bool front;
        float2 uv0,uv1,uv2,uv;float3 p0,p1,p2,geometricNormal,oldPosition;
        bool nativeCurve=(uint(o.uvMesh.w)&512)!=0;
        if(nativeCurve){
            uint primitive=q.CommittedPrimitiveIndex();i0=primitive*2;i1=i0+1;i2=i0;
            NativeHairSurface hair=NativeHairHit(o,mesh,primitive,mul(q.CommittedWorldToObject3x4(),float4(p,1)),false);
            bary=float2(hair.parameter,0);b=float3(1-hair.parameter,hair.parameter,0);n=hair.normal;front=dot(n,ray.Direction)<0;if(!front)n=-n;
            oldPosition=hair.previousPosition;p0=hair.p0;p1=hair.p1;p2=hair.p2;geometricNormal=n;
            uv0=0;uv1=float2(1,0)*o.uvMesh.xy;uv2=float2(0,1)*o.uvMesh.xy;uv=hair.uv;
        }else{
            uint triangleIndex=(q.CommittedPrimitiveIndex()+q.CommittedGeometryIndex())*3;
            i0=indices[NonUniformResourceIndex(mesh)][triangleIndex];i1=indices[NonUniformResourceIndex(mesh)][triangleIndex+1];i2=indices[NonUniformResourceIndex(mesh)][triangleIndex+2];
            bary=q.CommittedTriangleBarycentrics();b=float3(1-bary.x-bary.y,bary);
            n=normalize(mul(VertexNormal(mesh,i0)*b.x+VertexNormal(mesh,i1)*b.y+VertexNormal(mesh,i2)*b.z,(float3x3)o.normalMatrix));front=dot(n,ray.Direction)<0;if(!front)n=-n;
            oldPosition=mul(float4(VertexPreviousPosition(mesh,i0)*b.x+VertexPreviousPosition(mesh,i1)*b.y+VertexPreviousPosition(mesh,i2)*b.z,1),o.previousWorld).xyz;
            uv0=VertexUv(mesh,i0)*o.uvMesh.xy;uv1=VertexUv(mesh,i1)*o.uvMesh.xy;uv2=VertexUv(mesh,i2)*o.uvMesh.xy;uv=uv0*b.x+uv1*b.y+uv2*b.z;
            p0=mul(q.CommittedObjectToWorld3x4(),float4(VertexPosition(mesh,i0),1));p1=mul(q.CommittedObjectToWorld3x4(),float4(VertexPosition(mesh,i1),1));p2=mul(q.CommittedObjectToWorld3x4(),float4(VertexPosition(mesh,i2),1));
            geometricNormal=normalize(cross(p1-p0,p2-p0));if(dot(geometricNormal,ray.Direction)>0)geometricNormal=-geometricNormal;
        }
        if(bounce==0){firstNormal=n;firstId=id+1;firstDistance=q.CommittedRayT();previousPosition=oldPosition;}
        coneWidth+=q.CommittedRayT()*coneAngle;
        float footprint=coneWidth*max(length(uv1-uv0)/max(length(p1-p0),1e-6),length(uv2-uv0)/max(length(p2-p0),1e-6));



uint flags=(uint)o.uvMesh.w;
        float3 color=o.color.rgb;float roughness=max(o.properties.x,.045),metallic=o.properties.y;
        uv=RtParallaxUv(o,flags,uv,uv0,uv1,uv2,p0,p1,p2,n,-ray.Direction,footprint);
        float4 materialSamples[4];SampleMaterialMaps(id,flags,uv,footprint,seed,materialSamples);
        [branch]if((flags&32768)!=0)TerrainSurface(o,uv,footprint,flags,materialSamples);
        if((flags&1)!=0){color*=materialSamples[0].rgb;}
        if((flags&2)!=0){float2 d1=uv1-uv0,d2=uv2-uv0;float determinant=d1.x*d2.y-d1.y*d2.x;if(abs(determinant)>1e-8){float3 tangent=((p1-p0)*d2.y-(p2-p0)*d1.y)/determinant;if((flags&512)==0)tangent=SurfaceTangent(mesh,i0,i1,i2,b,q.CommittedObjectToWorld3x4(),tangent);tangent-=n*dot(tangent,n);if(dot(tangent,tangent)>1e-12){tangent=normalize(tangent);float3 derivativeBitangent=(-(p1-p0)*d2.x+(p2-p0)*d1.x)/determinant;float3 bitangent=normalize(cross(n,tangent))*sign(dot(cross(n,tangent),derivativeBitangent));float3 mapped=materialSamples[1].xyz*2-1;mapped.xy*=o.materialOptions.z;n=normalize(tangent*mapped.x+bitangent*mapped.y+n*mapped.z);if(dot(n,ray.Direction)>0)n=-n;}}}
        if((flags&4)!=0){roughness=max(.045,roughness*materialSamples[2].r);}
        if((flags&8)!=0){metallic=saturate(metallic*materialSamples[3].r);}
        [branch]if(skyOptions.w>0&&(flags&16384)==0)ApplyDecals(p,geometricNormal,footprint,color,roughness,metallic,n);
        // Weather on surfaces open to the sky (one up ray on the first two hits; deeper bounces count as open).
        [branch]if((weatherOptions.x>0||weatherOptions.y>0||waterOptions.y>0)&&(flags&16384)==0&&o.emissionGlass.w<.5){const float exposure=weatherOptions.x>0||weatherOptions.y>0?(bounce<2&&RtRoofAbove(p+geometricNormal*.02)?0:1):0;WeatherSurface(p,geometricNormal,exposure,weatherOptions,weatherFall.z,color,roughness,metallic,n);if(dot(n,ray.Direction)>0)n=-n;}
        [branch]if(stainOptions.x>0&&(flags&16384)==0&&o.emissionGlass.w<.5)SurfaceStains(p,color,roughness,metallic);
        const float3 hitEmission=EmissionAt(o,uv,footprint);if(bounce==0)guideEmission=hitEmission;const float occlusion=OcclusionAt(o,uv,footprint);
        uint character=CharacterType(o);float3 characterTangent=CharacterTangent(n,p0,p1,p2,uv0,uv1,uv2);
        n=LayerNormals(o,uv,footprint,n,characterTangent);if(dot(n,ray.Direction)>0)n=-n;{const float3 along=characterTangent-n*dot(characterTangent,n);if(dot(along,along)>1e-8)characterTangent=normalize(along);}SetLobesAt(o,uv,footprint,n,characterTangent);
        if(character==2){roughness=lerp(roughness,.06,saturate(o.optical.z));metallic=0;}if(character==1)metallic=0;/* sheer fabric: skin shows through where it faces the eye, then shaded as a plain surface */if(character==5){float opacity=lerp(saturate(o.optical.y),1,pow(1-saturate(abs(dot(n,ray.Direction))),2.5));color=lerp(float3(o.optical.z,o.optical.w,o.optical.w*.84)*(1-.5*opacity),color,opacity);character=0;}
        if(bounce==0)firstNormal=n;
        if(bounce==0){materialNormal=float4(n,roughness);diffuseGuide=color*(1-metallic);specularGuide=SpecularReflectance(lerp(.04.xxx,color,metallic),roughness*roughness,dot(n,-ray.Direction));}
        if(bounce==0&&nrdOptions.x>.5)NRD_MaterialFactors(n,-ray.Direction,color*(1-metallic),lerp(.04.xxx,color,metallic),roughness,diffuseGuide,specularGuide);
#if E999_NRC_SHADER
        NrcSurfaceAttributes attributes=(NrcSurfaceAttributes)0;
        attributes.encodedPosition=NrcEncodePosition(p,nrcConstants);attributes.roughness=roughness;
        attributes.specularF0=lerp(.04.xxx,color,metallic);attributes.diffuseReflectance=color*(1-metallic);
        attributes.shadingNormal=n;attributes.viewVector=-ray.Direction;
        // Unsupported lobes and out-of-bounds points keep reference tracing.
        attributes.isDeltaLobe=o.emissionGlass.w>.5||(character!=0&&character!=5)||any(o.emissionGlass.rgb>0)||any(attributes.encodedPosition<0)||any(attributes.encodedPosition>1);
        if(NrcUpdateOnHit(neural,neuralState,attributes,q.CommittedRayT(),bounce,throughput,radiance)==NrcProgressState::TerminateImmediately)break;
#endif
        if(bounce==0&&giOptions.x>.5&&character==0&&o.emissionGlass.w<.5&&roughness>=.35&&metallic<.5){
            giPrimary.position=p;giPrimary.depth=length(p-eye.xyz);giPrimary.normal=n;giPrimary.roughness=roughness;giPrimary.color=color;giPrimary.metallic=metallic;giPrimary.view=-ray.Direction;giPrimary.objectId=id+1;giPrimary.occlusionLoss=1-occlusion;giPrimary.tangent=PackLobes();
            diSurfaces[uint(diOptions.z)*(uint(parameters.x)*uint(parameters.y))+pixel.y*uint(parameters.x)+pixel.x]=giPrimary;
        }
        // Reconnection reuses smooth outgoing radiance. Glass, emitters and glossy secondary hits keep the ordinary path estimate.
        if(bounce==1&&RAB_IsSurfaceValid(giPrimary)&&character==0&&o.emissionGlass.w<.5&&roughness>=.35&&metallic<.5&&!any(o.emissionGlass.rgb>0)&&all(throughput>1e-6)){
            giCandidate=true;giBase=radiance;giThroughput=throughput;giPosition=p;giNormal=n;giPdf=previousPdf;
        }
        #if SHARC_QUERY
        // Only broad diffuse secondary lobes can tolerate direction-averaged
        // radiance. Primary detail, emitters, glass, metal and sharp reflections
        // continue tracing. The segment footprint must cover the cache cell.
        if(sharcOptions.x>.5&&bounce>0&&mediumDepth==0&&!previousDelta&&
           o.emissionGlass.w<.5&&flags==0&&roughness>=.65&&metallic<.05&&!any(o.emissionGlass.rgb>0)){
            SharcParameters cache=CacheParameters();
            float voxel=HashGridGetVoxelSize(HashGridGetLevel(p,cache.hashGridParameters),cache.hashGridParameters);
            if(coneWidth>=voxel){
                InterlockedAdd(sharcStats[3],1);float3 cached;
                if(SharcGetCachedRadiance(cache,CacheHit(p,geometricNormal),cached,false)&&all(isfinite(cached))){
                    InterlockedAdd(sharcStats[4],1);{float3 added=throughput*max(cached,0);radiance+=added;if(giCandidate)giTail+=added;}break;
                }
            }
        }
#endif
        if(o.emissionGlass.w>.5) {
#if SHARC_UPDATE
            if(!SharcUpdateHit(cache,cacheState,CacheHit(p,geometricNormal),0,Random(seed)))break;
            InterlockedAdd(sharcStats[1],1);
#endif
            if(glassOptions.y>0&&spectralChannel<0){spectralChannel=min(int(Random(seed)*3),2);throughput*=spectralChannel==0?float3(3,0,0):(spectralChannel==1?float3(0,3,0):float3(0,0,3));}
            float ior=max(o.properties.z+(spectralChannel>=0?(float(spectralChannel)-1)*glassOptions.y:0),1.0001),incidentIor=mediumDepth>0?mediumIors[mediumDepth-1]:1;
            int exitIndex=-1;for(int m=int(mediumDepth)-1;m>=0;--m)if(mediumIds[m]==id){exitIndex=m;break;}
            float transmittedIor=front?ior:(exitIndex>=0&&exitIndex<int(mediumDepth)-1?incidentIor:(exitIndex>0?mediumIors[exitIndex-1]:1));
            float3 absorption=-log(clamp(color*o.properties.w,.0001,1))/max(o.optical.x,.0001);
            if(!front&&exitIndex<0&&mediumDepth==0){incidentIor=ior;throughput*=exp(-absorption*q.CommittedRayT());}
            GlassRaySample glass=SampleGlassRay(n,ray.Direction,roughness,incidentIor,transmittedIor,seed);if(!any(glass.weight>0)){
#if E999_NRC_SHADER
            CacheTerminate(neuralState,throughput,NrcDebugPathTerminationReason::BRDFAbsorption);
#endif
            break;
        }bool reflection=glass.reflection;float eta=incidentIor/transmittedIor;throughput*=glass.weight;
            previousDelta=true;if(bounce==0)primarySpecular=true;ray.Direction=glass.direction;coneAngle=max(coneAngle,glass.delta?0:roughness*roughness*.25);
            if(!reflection){
                // Radiance transport eta^2 cancels again at the matching exit.
                // eta^2 was included in the sampled microfacet transport weight.
                if(front&&mediumDepth<8){mediumIds[mediumDepth]=id;mediumIors[mediumDepth]=ior;mediumAbsorption[mediumDepth]=absorption;++mediumDepth;}
                else if(!front&&exitIndex>=0){for(uint m=uint(exitIndex);m+1<mediumDepth;++m){mediumIds[m]=mediumIds[m+1];mediumIors[m]=mediumIors[m+1];mediumAbsorption[m]=mediumAbsorption[m+1];}--mediumDepth;}
            }
            #if SHARC_UPDATE
            SharcSetThroughput(cacheState,throughput);
#endif
            ray.Origin=OffsetRayOrigin(p,dot(ray.Direction,geometricNormal)>0?geometricNormal:-geometricNormal);ray.TMin=.00001;continue;
        }
        if(character==4){// toon: stylised, noise-free; the path ends on the character
            float3 lighting=hitEmission+ToonLighting(o,p,n,geometricNormal,characterTangent,-ray.Direction,color,roughness,uv,seed);
            {float3 added=ClampIndirect(throughput*lighting,bounce);radiance+=added;if(giCandidate)giTail+=added;}
            if(bounce==0){primaryDiffuse=0;primarySpecularRadiance=0;primaryEmission=lighting;primaryDiffuseFraction=0;}
#if E999_NRC_SHADER
            CacheTerminate(neuralState,throughput,NrcDebugPathTerminationReason::BRDFAbsorption);
#endif
            break;
        }
        if(character==3){
            float3 lighting=hitEmission*((!previousDelta&&lightingOptions.x>0)?PowerHeuristic(previousPdf,EmissivePdf(id,(q.CommittedPrimitiveIndex()+q.CommittedGeometryIndex()),previousSurface,p)):1)+CharacterDirect(o,p,n,characterTangent,-ray.Direction,color,roughness,seed,bounce+1<uint(pathOptions.y));
#if SHARC_UPDATE
            if(!SharcUpdateHit(cache,cacheState,CacheHit(p,geometricNormal),lighting,Random(seed)))break;
            InterlockedAdd(sharcStats[1],1);
#endif
            {float3 added=ClampIndirect(throughput*lighting,bounce);radiance+=added;if(giCandidate)giTail+=added;}if(bounce==0){primaryDiffuse=0;primarySpecularRadiance=lighting;primaryEmission=hitEmission;primaryDiffuseFraction=0;primarySpecular=true;}
            if(bounce+1>=uint(pathOptions.y))break;float3 direction,weight;float pdf;
            if(!HairSample(o,n,characterTangent,-ray.Direction,color,roughness,seed,direction,weight,pdf)){
#if E999_NRC_SHADER
            CacheTerminate(neuralState,throughput,NrcDebugPathTerminationReason::BRDFAbsorption);
#endif
            break;
        }
            throughput*=weight;previousPdf=pdf;previousSurface=p;previousDelta=false;
            ray.Direction=normalize(direction);ray.Origin=OffsetRayOrigin(p,dot(direction,geometricNormal)>0?geometricNormal:-geometricNormal);ray.TMin=.00001;
            coneAngle=max(coneAngle,roughness*roughness*.25);if(bounce>=2&&russianRouletteAllowed){float survival=clamp(max(throughput.r,max(throughput.g,throughput.b)),.05,.95);if(Random(seed)>survival){
#if E999_NRC_SHADER
            CacheTerminate(neuralState,throughput,NrcDebugPathTerminationReason::RussianRoulette);
#endif
            break;
        }throughput/=survival;}
#if SHARC_UPDATE
            SharcSetThroughput(cacheState,throughput);
#endif
            continue;
        }
        float emissionWeight=1;/* flag 16384: emissive but not in the light list (particles) */if(!previousDelta&&lightingOptions.x>0&&any(o.emissionGlass.rgb>0)&&(flags&16384)==0)emissionWeight=PowerHeuristic(previousPdf,EmissivePdf(id,(q.CommittedPrimitiveIndex()+q.CommittedGeometryIndex()),previousSurface,p));
        float3 direct=0,directDiffuse=0,emissiveDiffuse=0,skyDiffuse=0;const bool rtxdiDirect=bounce==0&&diOptions.x>.5&&character==0;
        if(rtxdiDirect){RAB_Surface surface=RAB_EmptySurface();surface.position=p;surface.depth=length(p-eye.xyz);surface.normal=n;surface.roughness=roughness;surface.color=color;surface.metallic=metallic;surface.view=-ray.Direction;surface.objectId=id+1;surface.occlusionLoss=1-occlusion;surface.tangent=PackLobes();direct=DirectRtxdi(pixel,surface,previousPosition,directDiffuse);restirPrimaryUsed=true;}
        // With ReSTIR DI, the analytic lights of points reached by at most RT_FULL_LIGHT_LOOP of them are still shaded exactly here.
        if(!rtxdiDirect||RtxdiExactAnalyticLightsAt(p)){float3 analyticDiffuse;rtIndirectLights=bounce>0;direct+=Direct(p,n,-ray.Direction,color,roughness,metallic,seed,analyticDiffuse);rtIndirectLights=false;directDiffuse+=analyticDiffuse;}
        if(!rtxdiDirect){if(pathOptions.x>.5)direct+=DirectEmissive(p,n,-ray.Direction,color,roughness,metallic,seed,bounce+1<(uint)pathOptions.y,emissiveDiffuse);directDiffuse+=emissiveDiffuse;}
        direct+=DirectSky(p,n,-ray.Direction,color,roughness,metallic,seed,bounce+1<(uint)pathOptions.y,skyDiffuse,pathOptions.x>.5);directDiffuse+=skyDiffuse;
        {float3 fireDiffuse;direct+=FluidFireDirect(p,n,-ray.Direction,color,roughness,metallic,seed,fireDiffuse);directDiffuse+=fireDiffuse;}
        bool skinWalk=skinOptions.x>.5&&character==1&&front&&o.materialOptions.x<.5&&pathOptions.x>.5;
        float skinAmount=skinWalk?saturate(o.optical.y):0;
        if(skinWalk){direct-=skinAmount*directDiffuse;directDiffuse*=1-skinAmount;}
        if(character==1&&!skinWalk){float3 sss=SkinDiffusion(o,id,p,n,characterTangent,color,seed);float amount=saturate(o.optical.y);direct+=amount*(sss-directDiffuse);directDiffuse=lerp(directDiffuse,sss,amount);}
        // ReSTIR estimates all primary mesh-light transport. Do not count that same path again.
        if(bounce==1&&restirPrimaryUsed)emissionWeight=0;
        if(bounce==0){primaryDiffuse=directDiffuse+color*(1-metallic)*occlusion*(pathOptions.x>.5?0:.015);primarySpecularRadiance=direct-directDiffuse;primaryEmission=hitEmission;}
        float3 localLighting=hitEmission*emissionWeight+direct+color*(1-metallic)*occlusion*(pathOptions.x>.5?0:.015);
        float specularProbability=pathOptions.x>.5 ? lerp(.25,1,metallic):1;
        float lobeChoice=Random(seed);
        float volumeProbability=(1-specularProbability)*skinAmount;
        bool sampledVolume=skinWalk&&bounce+1<uint(pathOptions.y)&&lobeChoice>=1-volumeProbability;
        SkinWalkResult skinPath=(SkinWalkResult)0;
        if(sampledVolume){
            skinPath=SkinRandomWalk(id,p,geometricNormal,ray.Direction,color,skinOptions.y,skinOptions.z,uint(skinOptions.w),seed);
            localLighting+=skinPath.radiance*skinAmount/max(volumeProbability,1e-6);
        }
#if SHARC_UPDATE
        if(!SharcUpdateHit(cache,cacheState,CacheHit(p,geometricNormal),localLighting,Random(seed)))break;
        InterlockedAdd(sharcStats[1],1);
#endif
        {float3 added=ClampIndirect(throughput*localLighting,bounce);radiance+=added;if(giCandidate)giTail+=added;}
        if(bounce==0&&ptOptions.x>.5&&character==0){RAB_Surface primary=RAB_EmptySurface();primary.position=p;primary.depth=length(p-eye.xyz);primary.normal=n;primary.roughness=roughness;primary.color=color;primary.metallic=metallic;primary.view=-ray.Direction;primary.objectId=id+1;primary.occlusionLoss=1-occlusion;primary.tangent=PackLobes();primary.geometry=float4(geometricNormal,front?1:-1);diSurfaces[uint(diOptions.z)*(uint(parameters.x)*uint(parameters.y))+pixel.y*uint(parameters.x)+pixel.x]=primary;break;}
        if(bounce+1>=(uint)pathOptions.y) break;
        float3 v=-ray.Direction;
        float3 next;
        if(sampledVolume){
            SkinWalkResult walk=skinPath;
            float selectionWeight=skinAmount/max(volumeProbability,1e-6);
            if(bounce==0){primaryDiffuseFraction=1;primarySpecular=false;}
            if(!walk.escaped){
#if E999_NRC_SHADER
                CacheTerminate(neuralState,throughput,NrcDebugPathTerminationReason::BRDFAbsorption);
#endif
                break;
            }
            throughput*=walk.weight*selectionWeight;ray=walk.exitRay;previousSurface=ray.Origin;previousPdf=1;previousDelta=true;
#if E999_NRC_SHADER
            NrcSetBrdfPdf(neuralState,1);
#endif
#if SHARC_UPDATE
            SharcSetThroughput(cacheState,throughput);
#endif
            continue;
        }
        // One VNDF sample serves the base specular and the clear coat (coat chosen with CoatProbability).
        SetLobesAt(o,uv,footprint,n,characterTangent);const bool coatLobe=rtLobes.coat>0&&Random(seed)<CoatProbability();bool sampledSpecular=coatLobe||lobeChoice<specularProbability;if(bounce==0)primarySpecular=sampledSpecular;
        if(sampledSpecular){float3 sampledH=coatLobe?SampleVisibleGgx(CoatNormal(n),v,rtLobes.coatAlpha,seed):SampleBaseGgx(n,v,roughness,seed);next=reflect(ray.Direction,sampledH);}
        else {float3 x=normalize(cross(abs(n.z)<.999?float3(0,0,1):float3(0,1,0),n));float3 y=cross(n,x);float radius=sqrt(Random(seed)),angle=6.2831853*Random(seed);next=x*(radius*cos(angle))+y*(radius*sin(angle))+n*sqrt(max(0,1-radius*radius));}
        float ndl=dot(n,next),ndv=max(dot(n,v),1e-6);
        if(ndl<=0) {
#if E999_NRC_SHADER
            CacheTerminate(neuralState,throughput,NrcDebugPathTerminationReason::BRDFAbsorption);
#endif
            break;
        }
        float3 h=normalize(v+next);float distribution,g1v,g1l;BaseGgx(n,v,next,roughness,distribution,g1v,g1l);
        float3 f0=lerp(.04.xxx,color,metallic),f=f0+(1-f0)*pow(1-saturate(dot(v,h)),5);
        float specularPdf=distribution*g1v/(4*ndv),diffusePdf=ndl/3.14159265;
        float pdf=specularProbability*specularPdf+(1-specularProbability)*(1-skinAmount)*diffusePdf;
        float3 specular=distribution*g1l*g1v*f/(4*ndl*ndv);
        float3 diffuse=pathOptions.x>.5?(1-f)*(1-metallic)*(1-skinAmount)*occlusion*color/3.14159265:0;
        [branch]if(HasLobes())LayerLobes(n,v,next,roughness,specular,diffuse,pdf);
        if(bounce==0)primaryDiffuseFraction=diffuse/max(specular+diffuse,1e-12);
#if E999_NRC_SHADER
        NrcSetBrdfPdf(neuralState,max(pdf,1e-6));
#endif
        previousPdf=pdf;previousSurface=p;previousDelta=pathOptions.x<.5;throughput*=(specular+diffuse)*ndl/max(pdf,1e-12);
        coneAngle=max(coneAngle,roughness*roughness*.25);
        if(bounce>=2&&russianRouletteAllowed){float survival=clamp(max(throughput.r,max(throughput.g,throughput.b)),.05,.95);if(Random(seed)>survival){
#if E999_NRC_SHADER
            CacheTerminate(neuralState,throughput,NrcDebugPathTerminationReason::RussianRoulette);
#endif
            break;
        }throughput/=survival;}
        #if SHARC_UPDATE
        SharcSetThroughput(cacheState,throughput);
#endif
        ray.Direction=normalize(next);
        ray.Origin=OffsetRayOrigin(p,geometricNormal);ray.TMin=.00001;
    }
#if E999_NRC_SHADER
    NrcWriteFinalPathInfo(neural,neuralState,throughput,radiance);
#endif
    if(RAB_IsSurfaceValid(giPrimary)){
        giDiffuseFraction=primaryDiffuseFraction;
        // Split transport into eligible reconnection paths and the untouched residual.
        // Miss/glass/glossy/emissive paths still contribute a zero-weight candidate (M=1),
        // so reuse does not condition the estimator on finding an eligible hit.
        // Light after the reconnection vertex is accumulated on its own (giTail): radiance-giBase cancelled catastrophically
        // when the primary term was large and a throughput channel small, and max(..,0) kept only the positive errors.
        float3 incoming=giCandidate?max(giTail/max(giThroughput,1e-6),0):0;
        float3 samplePosition=giCandidate?giPosition:giPrimary.position+giPrimary.normal;
        float3 sampleNormal=giCandidate?giNormal:-giPrimary.normal;
        radiance=(giCandidate?giBase:radiance)+IndirectRtxdi(pixel,giPrimary,previousPosition,samplePosition,sampleNormal,incoming,giCandidate?giPdf:1,specularDistance);
    }
#if E999_NRC_SHADER
    giDiffuseFraction=primaryDiffuseFraction;
#endif
    rtPrimaryDirectDiffuse=max(primaryDiffuse,0);rtPrimaryDirectSpecular=max(primarySpecularRadiance,0);
    float3 indirect=radiance-primaryDiffuse-primarySpecularRadiance-primaryEmission;diffuseRadiance=max(primaryDiffuse+primaryDiffuseFraction*indirect,0);specularRadiance=max(primarySpecularRadiance+(1-primaryDiffuseFraction)*indirect,0);
    if(nrdOptions.x<.5&&rtLightSpecularPeak>0)specularDistance=rtLightSpecularDistance;
    return min(radiance,10000);
}
float3 Filmic(float3 c) { c=max(c,0); return saturate((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14)); }
float3 Srgb(float3 c) { return float3(c.x<=.0031308?c.x*12.92:1.055*pow(c.x,1/2.4)-.055,c.y<=.0031308?c.y*12.92:1.055*pow(c.y,1/2.4)-.055,c.z<=.0031308?c.z*12.92:1.055*pow(c.z,1/2.4)-.055); }
RayDesc CameraRay(uint2 pixel,inout uint seed){
    float2 randomJitter=float2(Random(seed),Random(seed))-.5;
    // A whole-frame Halton offset is only resolved by DLSS / hair reconstruction
    // (z). NRD-only output would shake by up to half a pixel, so it keeps
    // per-pixel random jitter and receives a zero camera jitter.
    float2 jitter=frameJitter.w>1.5 ? float2(0,0) : frameJitter.z>.5 ? frameJitter.xy:randomJitter;
    float2 ndc=(float2(pixel)+.5+jitter)/parameters.xy*float2(2,-2)+float2(-1,1);
    float4 farPoint=mul(float4(ndc,1,1),inverseVp);
    RayDesc ray; ray.Origin=eye.xyz; ray.Direction=normalize(farPoint.xyz/farPoint.w-eye.xyz); ray.TMin=.01; ray.TMax=RT_FAR_PLANE;
    if(frameJitter.w<1.5&&lensOptions.y>0){float3 forward=normalize(cameraForward.xyz),right=normalize(float3(currentVp._11,currentVp._21,currentVp._31)),up=normalize(float3(currentVp._12,currentVp._22,currentVp._32));const float2 aperture=ApertureSample(seed,ndc)*lensOptions.y;float3 focalPoint=ray.Origin+ray.Direction*(lensOptions.x/max(dot(ray.Direction,forward),1e-5));ray.Origin+=right*aperture.x+up*aperture.y;ray.Direction=normalize(focalPoint-ray.Origin);}
    return ray;
}
#if SHARC_UPDATE
[numthreads(8,8,1)]
void SharcUpdateMain(uint3 dispatch:SV_DispatchThreadID){
    uint frame=uint(parameters.z);uint2 offset=uint2(frame%5,(frame/5)%5);
    uint2 pixel=dispatch.xy*5+offset;if(any(pixel>=uint2(parameters.xy)))return;
    uint seed=(pixel.x+pixel.y*uint(parameters.x)+1)*747796405u+(frame+1)*2891336453u;
    InterlockedAdd(sharcStats[0],1);
    RayDesc ray=CameraRay(pixel,seed);
    float3 normal,previousPosition,diffuseGuide,specularGuide,diffuseRadiance,specularRadiance;
    uint id;float distance,specularDistance,diffuseDistance;float4 materialNormal;float3 giFraction;
    float3 unusedEmission;TraceImage(pixel,ray,seed,normal,id,distance,materialNormal,diffuseGuide,specularGuide,
        specularDistance,previousPosition,diffuseRadiance,specularRadiance,diffuseDistance,giFraction,unusedEmission);
}
#endif
#if E999_NRC_SHADER && NRC_UPDATE
[numthreads(8,8,1)]
void NrcUpdateMain(uint3 tid:SV_DispatchThreadID){
    uint2 pixel=tid.xy;if(any(pixel>=nrcConstants.trainingDimensions))return;
    uint seed=(pixel.x+pixel.y*nrcConstants.trainingDimensions.x+1)*747796405u+(uint(parameters.z)+1)*2891336453u;
    uint2 imagePixel=min(uint2((float2(pixel)+float2(Random(seed),Random(seed)))*parameters.xy/nrcConstants.trainingDimensions),uint2(parameters.xy)-1);
    RayDesc ray=CameraRay(imagePixel,seed);
    float3 normal,previous,diffuseGuide,specularGuide,diffuseRadiance,specularRadiance,fraction;uint id;float distance,specularDistance,diffuseDistance;float4 material;
    float3 unusedEmission;TraceImage(pixel,ray,seed,normal,id,distance,material,diffuseGuide,specularGuide,specularDistance,previous,diffuseRadiance,specularRadiance,diffuseDistance,fraction,unusedEmission);
}
#endif
#if !E999_SER_SHADER
[numthreads(8,8,1)]
#endif
void Main(uint3 dispatch : SV_DispatchThreadID) {
    uint2 pixel=dispatch.xy; if(any(pixel>=uint2(parameters.xy))) return;
    uint seed=(pixel.x+pixel.y*(uint)parameters.x+1)*747796405u+((uint)parameters.z+1)*2891336453u;
    RayDesc ray=CameraRay(pixel,seed);
    float3 primaryNormal;uint primaryId;float primaryDistance;float4 materialNormal;float3 diffuseGuide,specularGuide;float specularDistance,diffuseDistance;float3 previousPosition,diffuseRadiance,specularRadiance,giFraction;StoreEmptyDi(pixel);float3 primaryEmission;float3 color=TraceImage(pixel,ray,seed,primaryNormal,primaryId,primaryDistance,materialNormal,diffuseGuide,specularGuide,specularDistance,previousPosition,diffuseRadiance,specularRadiance,diffuseDistance,giFraction,primaryEmission);
    bool ptPrimary=ptOptions.x>.5&&primaryId!=0&&objects[primaryId-1].emissionGlass.w<.5&&CharacterType(objects[primaryId-1])==0;float3 surfaceColor=color;float surfaceTransmission=1;/* Sky pixels (no hit) get deterministic fog: one free-flight sample over an infinite ray left white grain over the whole sky that no denoiser cleans (no surface). The sky is fogged over SKY_FOG_DISTANCE toward the albedo-scaled horizon sky colour. */if(!ptPrimary&&primaryId!=0)color=CameraFogWithTransmission(color,ray,primaryDistance,seed,surfaceTransmission);else if(!ptPrimary)color=SkyFog(color,ray.Direction);
#if E999_NRC_SHADER
    nrcFactors[pixel]=float4(saturate(giFraction),surfaceTransmission);
#endif
    if(giOptions.z>.5)giWeights[pixel]=float4(giFraction,surfaceTransmission);
    if(nrdOptions.x>.5&&!ptPrimary){float fogTransmission=exp(-fogOptions.x*max(primaryDistance-fogOptions.y,0));diffuseRadiance*=fogTransmission;specularRadiance*=fogTransmission;bool opaque=primaryId!=0&&objects[primaryId-1].emissionGlass.w<.5;/* nrdOptions.y: direct light goes to the DI denoiser (sharp shadows), NRD gets the indirect rest. */const bool splitDi=nrdOptions.y>.5&&opaque;/* Mirror-like specular (roughness < 0.3) stays with NRD, whose hit-distance reprojection follows reflected light shapes; the DI denoiser's short glossy history left sparkles on polished metal. */const float3 directDiffuse=splitDi?min(rtPrimaryDirectDiffuse*fogTransmission,diffuseRadiance):0,directSpecular=splitDi&&materialNormal.w>=.3?min(rtPrimaryDirectSpecular*fogTransmission,specularRadiance):0;
        diInDiffuse[pixel]=float4(directDiffuse/max(diffuseGuide,1e-4),0);diInSpecular[pixel]=float4(directSpecular/max(specularGuide,1e-4),0);
        nrdDiffuse[pixel]=RELAX_FrontEnd_PackRadianceAndHitDist((diffuseRadiance-directDiffuse)/max(diffuseGuide,1e-4),diffuseDistance,true);nrdSpecular[pixel]=RELAX_FrontEnd_PackRadianceAndHitDist((specularRadiance-directSpecular)/max(specularGuide,1e-4),specularDistance,true);nrdViewZ[pixel]=opaque?primaryDistance*max(dot(ray.Direction,cameraForward.xyz),.001):10000;nrdResidual[pixel]=float4(VolumeResidual(pixel,opaque?color-diffuseRadiance-specularRadiance:color),opaque?1:0);}

    if(pathOptions.w>.5||nrdOptions.x>.5){rrNormalRoughness[pixel]=nrdOptions.x>.5?NRD_FrontEnd_PackNormalAndRoughness(primaryId!=0?materialNormal.xyz:float3(0,1,0),primaryId!=0?materialNormal.w:1,0):materialNormal;rrDiffuseAlbedo[pixel]=float4(diffuseGuide,1);rrSpecularAlbedo[pixel]=float4(specularGuide,1);rrSpecularDistance[pixel]=specularDistance;}
    float3 accumulated=parameters.w>0 ? lerp(color,accumulation[pixel].rgb,parameters.w):color;
    if(!ptPrimary)accumulation[pixel]=float4(accumulated,1);
    if(ptPrimary){accumulated=color;if(nrdOptions.y>.5){diInDiffuse[pixel]=0;diInSpecular[pixel]=0;}nrdDiffuse[pixel]=float4(diffuseRadiance,0);nrdSpecular[pixel]=float4(specularRadiance,0);nrdViewZ[pixel]=primaryDistance*max(dot(ray.Direction,cameraForward.xyz),.001);}
    if(frameJitter.z<.5&&pathOptions.z<.5)outputImage[pixel]=float4(Srgb(Filmic(accumulated*SceneExposure())),1);
    if(frameJitter.w>0){
        radianceImage[pixel]=float4(accumulated,1);
        bool hit=primaryId!=0;float3 hitPosition=ray.Origin+ray.Direction*primaryDistance;normalIdImage[pixel]=float4(primaryNormal,primaryId);
        float4 current=mul(float4(hitPosition,1),currentVp);float3 previousPoint=hit?previousPosition:previousEye.xyz+ray.Direction*RT_FAR_PLANE;float4 previous=mul(float4(previousPoint,1),previousVp);
        depthImage[pixel]=hit?saturate(current.z/current.w):1;
        float2 currentUv=current.xy/current.w*float2(.5,-.5)+.5;float2 previousUv=previous.w>1e-6?previous.xy/previous.w*float2(.5,-.5)+.5:currentUv;
        motionImage[pixel]=previousUv-currentUv;
        // A separate pinhole pass precedes beauty. Its temporary history is discarded.
        if(frameJitter.w>1.5){
            accumulation[pixel]=float4(primaryEmission,float(primaryId));
            depthImage[pixel]=hit?current.w:0;
        }
    }
}

#if E999_SER_SHADER
[shader("raygeneration")]
void SerMain(){Main(DispatchRaysIndex());}
#endif

[numthreads(8,8,1)]
void GiSpatialMain(uint3 dispatch:SV_DispatchThreadID){
    uint2 pixel=dispatch.xy;if(any(pixel>=uint2(parameters.xy))||giOptions.z<.5)return;
    uint side=uint(diOptions.z);RTXDI_ReservoirBufferParameters buffers=DiBufferParameters();
    RTXDI_GIReservoir initial=RTXDI_LoadGIReservoir(buffers,pixel,2),result=initial;
    RAB_Surface surface=RAB_GetGBufferSurface(pixel,false);float4 weights=giWeights[pixel];
    if(RAB_IsSurfaceValid(surface)&&weights.x>=0){
        RTXDI_RuntimeParameters runtime=(RTXDI_RuntimeParameters)0;runtime.neighborOffsetMask=255;runtime.frameIndex=uint(parameters.z);
        RTXDI_GISpatialResamplingParameters options=(RTXDI_GISpatialResamplingParameters)0;
        options.depthThreshold=.02;options.normalThreshold=.95;options.numSamples=4;options.samplingRadius=8;
        options.biasCorrectionMode=RTXDI_BIAS_CORRECTION_RAY_TRACED;
        RTXDI_RandomSamplerState rng=RTXDI_InitRandomSampler(pixel,uint(parameters.z),6);
        result=RTXDI_GISpatialResampling(pixel,surface,2,initial,rng,runtime,buffers,options);
        RTXDI_StoreGIReservoir(result,buffers,pixel,side);
        if(pathOptions.w>.5&&RTXDI_GetNextRandom(rng)<.5)result=initial;
        float3 delta=GiShade(surface,result)-GiShade(surface,initial);if(!all(isfinite(delta)))delta=0;
        float3 hdr=clamp(radianceImage[pixel].rgb+delta*(weights.w*(1-parameters.w)),0,10000);
        radianceImage[pixel]=float4(hdr,1);accumulation[pixel]=float4(hdr,1);
        if(nrdOptions.x>.5){
            float guideDistance=nrdViewZ[pixel]/max(dot(-surface.view,cameraForward.xyz),.001);float transmission=exp(-fogOptions.x*max(guideDistance-fogOptions.y,0));
            float4 d=nrdDiffuse[pixel],s=nrdSpecular[pixel];
            nrdDiffuse[pixel]=RELAX_FrontEnd_PackRadianceAndHitDist(max(d.rgb+delta*weights.rgb*transmission/max(rrDiffuseAlbedo[pixel].rgb,1e-4),0),d.w,true);
            nrdSpecular[pixel]=RELAX_FrontEnd_PackRadianceAndHitDist(max(s.rgb+delta*(1-weights.rgb)*transmission/max(rrSpecularAlbedo[pixel].rgb,1e-4),0),s.w,true);
            float3 residualDelta=delta*(weights.w-transmission)*(1-nrdOptions.z);
            nrdResidual[pixel]+=float4(residualDelta,0);
            volumeHistory[pixel]+=float4(residualDelta,0);
        }
        if(frameJitter.z<.5&&pathOptions.z<.5)outputImage[pixel]=float4(Srgb(Filmic(hdr*SceneExposure())),1);
    }else RTXDI_StoreGIReservoir(result,buffers,pixel,side);
}
float3 RawPostHdr(uint2 pixel){[branch]if(frameJitter.z>.5)return upscaledImage[pixel].rgb;[branch]if(pathOptions.z>.5)return filteredImage[pixel].rgb;return radianceImage[pixel].rgb;}
// Firefly removal: a pixel far brighter than its 8 neighbours (an isolated sparse light sample)
// is scaled down to 1.5x the second brightest of them. One noisy neighbour no longer shields a speck,
// while highlights and thin lines always have at least two bright neighbours and are untouched.
// Dark specks (a lone low fog / sky sample while moving) are lifted the same way to 1/1.5 of the
// second darkest neighbour; one-pixel dark lines such as tile seams keep two dark neighbours.
float3 BasePostHdr(uint2 pixel){float3 color=RawPostHdr(pixel);const float l=dot(color,float3(.2126,.7152,.0722));int2 limit=int2(counts.zw)-1;float first=0,second=0,low=1e30,secondLow=1e30;
 [unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x)if(x!=0||y!=0){const float n=dot(RawPostHdr(uint2(clamp(int2(pixel)+int2(x,y),0,limit))),float3(.2126,.7152,.0722));second=max(second,min(first,n));first=max(first,n);secondLow=min(secondLow,max(low,n));low=min(low,n);}
 const float cap=second*1.5+1e-4;if(l>cap)return color*(cap/max(l,1e-8));
 const float floorValue=secondLow/1.5;if(l<floorValue&&floorValue>1e-4)return l>1e-6?color*(floorValue/l):floorValue.xxx;return color;}
float3 PostHdr(uint2 pixel){if(motionOptions.x>0)return motionBlurImage[pixel].rgb;return BasePostHdr(pixel);}
float3 MotionColorAt(float2 pixel){float2 fraction=frac(pixel);int2 p=int2(floor(pixel)),limit=int2(counts.zw)-1;return lerp(lerp(RawPostHdr(clamp(p,0,limit)),RawPostHdr(clamp(p+int2(1,0),0,limit)),fraction.x),lerp(RawPostHdr(clamp(p+int2(0,1),0,limit)),RawPostHdr(clamp(p+1,0,limit)),fraction.x),fraction.y);}
[numthreads(8,8,1)]void MotionBlurMain(uint3 thread:SV_DispatchThreadID){uint2 pixel=thread.xy;if(any(pixel>=uint2(counts.zw)))return;int2 input=clamp(int2((float2(pixel)+.5)*parameters.xy/counts.zw),0,int2(parameters.xy)-1);float2 velocity=motionImage[input]*counts.zw*motionOptions.x;float magnitude=length(velocity);velocity*=min(1,motionOptions.y/max(magnitude,1e-6));if(magnitude<.5){motionBlurImage[pixel]=float4(BasePostHdr(pixel),1);return;}float centerDepth=depthImage[input];float3 sum=BasePostHdr(pixel);float total=1;uint samples=min(16u,max(4u,uint(ceil(min(magnitude,motionOptions.y)))));for(uint i=0;i<samples;++i){float t=(float(i)+.5)/float(samples)-.5;float2 samplePixel=float2(pixel)+velocity*t;int2 guide=clamp(int2((samplePixel+.5)*parameters.xy/counts.zw),0,int2(parameters.xy)-1);float depth=depthImage[guide];float weight=exp(-abs(depth-centerDepth)*2000)*(.5+.5*(1-abs(t)*2));sum+=MotionColorAt(samplePixel)*weight;total+=weight;}motionBlurImage[pixel]=float4(sum/total,1);}
float3 BloomPrefilter(float3 color){float brightness=dot(color,float3(.2126,.7152,.0722)),knee=postOptions.z;float soft=clamp(brightness-postOptions.y+knee,0,2*knee);soft=soft*soft/(4*knee+1e-6);return color*(max(soft,brightness-postOptions.y)/max(brightness,1e-6));}
[numthreads(8,8,1)]
void BloomMain(uint3 dispatch:SV_DispatchThreadID){
    uint2 pixel=dispatch.xy;uint width,height;bloomLevels[bloomLevel].GetDimensions(width,height);if(any(pixel>=uint2(width,height)))return;
    float3 sum=0;uint2 size=uint2(counts.zw);if(bloomLevel>0)bloomLevels[bloomLevel-1].GetDimensions(size.x,size.y);
    // Alpha carries the mean log2 exposed luminance (unthresholded) for local exposure (LocalExposure).
    float logSum=0;
    for(uint y=0;y<2;++y)for(uint x=0;x<2;++x){uint2 q=min(pixel*2+uint2(x,y),size-1);[branch]if(bloomLevel==0){const float3 c=PostHdr(q)*SceneExposure();sum+=BloomPrefilter(c);logSum+=log2(max(dot(c,float3(.2126,.7152,.0722)),1e-6));}else{const float4 v=bloomLevels[bloomLevel-1][q];sum+=v.rgb;logSum+=v.a;}}
    bloomLevels[bloomLevel][pixel]=float4(sum*.25,logSum*.25);
}
float3 BloomAt(uint level,float2 uv){
    uint width,height;bloomLevels[level].GetDimensions(width,height);float2 coord=uv*float2(width,height)-.5,fraction=frac(coord);int2 base=int2(floor(coord)),size=int2(width,height)-1;
    float3 a=bloomLevels[level][clamp(base,0,size)].rgb,b=bloomLevels[level][clamp(base+int2(1,0),0,size)].rgb,c=bloomLevels[level][clamp(base+int2(0,1),0,size)].rgb,d=bloomLevels[level][clamp(base+1,0,size)].rgb;
    return lerp(lerp(a,b,fraction.x),lerp(c,d,fraction.x),fraction.y);
}
// One group: 4096 stratified samples of the post input, centre weighted, binned into a log2
// luminance histogram. The meter averages only the samples between the EXPOSURE_LOW and
// EXPOSURE_HIGH weighted percentiles (like Unreal's histogram auto exposure): a plain log
// average let large dark corners push the EV up until sunlit stone and sky clipped to white,
// and let a few tiny highlights pull it down. Each bin also keeps the exact sum of its
// samples' logs, so a uniform view still meters exactly. The EV moves toward key 0.18
// (+compensation) with exponential adaptation; the first frame or a reset snaps.
#define EXPOSURE_BINS 64
#define EXPOSURE_MIN_LOG -14.0
#define EXPOSURE_RANGE_LOG 24.0
#define EXPOSURE_LOW .45
#define EXPOSURE_HIGH .97
#define EXPOSURE_MAX_EV 4.0
groupshared uint exposureBinWeight[EXPOSURE_BINS];groupshared int exposureBinLog[EXPOSURE_BINS];
// Emissive triangle cache (see RtxdiBridge.hlsli): one thread per emissive triangle.
[numthreads(64,1,1)]void EmissiveCacheMain(uint3 thread:SV_DispatchThreadID){/* triangle count from the frame (a root SRV has no size for GetDimensions) */if(thread.x>=uint(diOptions.w))return;
    const uint2 triangleData=emissiveTriangles[thread.x];const ObjectData o=objects[triangleData.x];const uint mesh=uint(o.uvMesh.z),t=triangleData.y*3;
    const uint i[3]={indices[NonUniformResourceIndex(mesh)][t],indices[NonUniformResourceIndex(mesh)][t+1],indices[NonUniformResourceIndex(mesh)][t+2]};
    [unroll]for(uint k=0;k<3;++k){emissiveCache[thread.x*6+k]=float4(mul(float4(VertexPosition(mesh,i[k]),1),o.world).xyz,0);emissiveCache[thread.x*6+3+k]=float4(mul(float4(VertexPreviousPosition(mesh,i[k]),1),o.previousWorld).xyz,0);}}
// Light grid build: one group per 4x4x4 block of cells. Each chunk of 64 lights is culled against the block
// (one light per thread), the survivors are compacted in light order into shared memory, and every thread
// then tests them against its own cell. A light belongs to a cell when its current or previous range sphere
// (padded by RT_LIGHT_GRID_PAD) touches the cell, so lists stay complete for both frames' temporal reuse.
groupshared float4 gridCurrent[64],gridPrevious[64];groupshared uint gridIndex[64],gridWaveTotals[64];
float4 GridSphere(LightData l){return float4(l.positionRange.xyz,l.colorIntensity.w>0&&l.positionRange.w>0?l.positionRange.w+RT_LIGHT_GRID_PAD:-1);}
bool GridTouches(float4 sphere,float3 lo,float3 hi){if(sphere.w<0)return false;const float3 d=max(max(lo-sphere.xyz,sphere.xyz-hi),0);return dot(d,d)<=sphere.w*sphere.w;}
[numthreads(64,1,1)]void LightGridMain(uint3 group:SV_GroupID,uint thread:SV_GroupIndex){
    const uint3 blocks=uint3(RT_LIGHT_GRID_X,RT_LIGHT_GRID_Y,RT_LIGHT_GRID_Z)/4;const uint perLevel=blocks.x*blocks.y*blocks.z,level=group.x/perLevel,b=group.x%perLevel;
    const int3 block=int3(b%blocks.x,(b/blocks.x)%blocks.y,b/(blocks.x*blocks.y))*4,cell=block+int3(thread%4,(thread/4)%4,thread/16);
    const float size=LightGridCellSize(level);const int3 origin=LightGridOrigin(level);
    // A little slack so points on a cell face (floor() rounding in LightGridList) never miss a light.
    const float slack=size*1e-3;const float3 blockLo=float3(origin+block)*size-slack,blockHi=blockLo+4*size+2*slack,lo=float3(origin+cell)*size-slack,hi=lo+size+2*slack;
    const uint first=LightGridIndex(level,cell)*RT_LIGHT_GRID_STRIDE,total=uint(counts.x),lanes=WaveGetLaneCount(),wave=thread/lanes,waves=(64+lanes-1)/lanes;uint count=0;
    for(uint chunk=0;chunk<total;chunk+=64){
        const uint i=chunk+thread;float4 current=-1,previous=-1;if(i<total){current=GridSphere(lights[i]);previous=GridSphere(previousLights[i]);}
        const bool touches=GridTouches(current,blockLo,blockHi)||GridTouches(previous,blockLo,blockHi);
        const uint offset=WavePrefixCountBits(touches),waveTotal=WaveActiveCountBits(touches);if(WaveIsFirstLane())gridWaveTotals[wave]=waveTotal;
        GroupMemoryBarrierWithGroupSync();
        uint before=0,survivors=0;for(uint w=0;w<waves;++w){if(w<wave)before+=gridWaveTotals[w];survivors+=gridWaveTotals[w];}
        if(touches){gridCurrent[before+offset]=current;gridPrevious[before+offset]=previous;gridIndex[before+offset]=i;}
        GroupMemoryBarrierWithGroupSync();
        for(uint k=0;k<survivors;++k)if(GridTouches(gridCurrent[k],lo,hi)||GridTouches(gridPrevious[k],lo,hi)){if(count<RT_LIGHT_GRID_CAPACITY)lightGrid[first+1+count]=gridIndex[k];++count;}
        GroupMemoryBarrierWithGroupSync();
    }
    lightGrid[first]=count;
}
[numthreads(256,1,1)]
void ExposureMain(uint3 thread:SV_GroupThreadID){
    uint i=thread.x;uint2 size=uint2(counts.zw);if(i<EXPOSURE_BINS){exposureBinWeight[i]=0;exposureBinLog[i]=0;}GroupMemoryBarrierWithGroupSync();
    for(uint s=0;s<16;++s){uint index=i*16+s;float2 uv=(float2(index%64,index/64)+.5)/64;uint2 pixel=min(uint2(uv*float2(size)),size-1);
        float luminance=dot(PostHdr(pixel),float3(.2126,.7152,.0722));float2 d=uv-.5;
        if(isfinite(luminance)){const float l=clamp(log2(max(luminance,1e-5)),EXPOSURE_MIN_LOG,EXPOSURE_MIN_LOG+EXPOSURE_RANGE_LOG);const uint w=uint(exp(-dot(d,d)*6)*256+.5);
            const uint bin=min(uint((l-EXPOSURE_MIN_LOG)/EXPOSURE_RANGE_LOG*EXPOSURE_BINS),EXPOSURE_BINS-1);InterlockedAdd(exposureBinWeight[bin],w);InterlockedAdd(exposureBinLog[bin],int(round(l*64))*int(w));}}
    GroupMemoryBarrierWithGroupSync();
    if(i==0){
        float total=0;for(uint b=0;b<EXPOSURE_BINS;++b)total+=float(exposureBinWeight[b]);
        const float low=total*EXPOSURE_LOW,high=total*EXPOSURE_HIGH;float below=0,kept=0,logSum=0;
        for(uint b=0;b<EXPOSURE_BINS;++b){const float w=float(exposureBinWeight[b]);if(w>0){const float overlap=clamp(min(below+w,high)-max(below,low),0,w);kept+=overlap;logSum+=float(exposureBinLog[b])/64*(overlap/w);}below+=w;}
        // At night (nightOptions.x) the eye keeps the scene 1.5 EV darker than the meter asks, so moonlight reads as night.
        // The meter may brighten a dark view by at most EXPOSURE_MAX_EV (before compensation): unbounded, a night sky or an
        // unlit room was pushed to daylight brightness with a pure black sky. Darkening stays free for bright scenes.
        float average=kept>0?logSum/kept:log2(.18);float target=clamp(min(log2(.18)-average,EXPOSURE_MAX_EV)+exposureOptions.z-1.5*nightOptions.x,-14,14);
        float4 state=exposureState[0];bool valid=state.w>.5&&exposureOptions.w<.5&&isfinite(state.y);
        float ev=valid?state.y+(target-state.y)*saturate(1-exp(-exposureOptions.x*exposureOptions.y)):target;
        exposureState[0]=float4(exp2(ev),ev,exp2(average),1);
    }
}
// Display-linear grading after the filmic curve: white balance keeps luminance, then
// saturation around luminance and contrast around middle grey.
float3 WhiteBalance(float3 color){if(gradeOptions.w<.5)return color;float3 balance=float3(1+.2*gradeOptions.z,1,1-.2*gradeOptions.z);return color*balance/dot(balance,float3(.2126,.7152,.0722));}
float3 Grade(float3 color){if(gradeOptions.w<.5)return color;float luminance=dot(color,float3(.2126,.7152,.0722));color=max(luminance+(color-luminance)*gradeOptions.x,0);return saturate(.18*pow(max(color,0)/.18,gradeOptions.y));}
// HDR tone curve in paper-white units: the SDR filmic curve (unclamped) up to a knee of 0.6,
// then the brightest channel expands smoothly (matching slope) towards hdrOptions.z (peak /
// paper white), hue kept. Shadows and mid tones therefore match the SDR image. Grading as SDR
// but without the [0,1] clamp.
float3 HdrDisplay(float3 color){
    color=max(color,0);float3 c=(color*(2.51*color+.03))/(color*(2.43*color+.59)+.14);
    const float limit=hdrOptions.z,knee=.6,top=1.0329,peak=max(c.r,max(c.g,c.b));
    [branch]if(peak>knee){const float a=(top-knee)/(limit-knee),u=saturate((peak-knee)/(top-knee));c*=(knee+(limit-knee)*a*u/(1-(1-a)*u))/peak;}
    [branch]if(gradeOptions.w>.5){const float l=dot(c,float3(.2126,.7152,.0722));c=max(l+(c-l)*gradeOptions.x,0);c=.18*pow(max(c,0)/.18,gradeOptions.y);}
    return min(c,limit);
}
// Static triangular dither of +-1 8-bit step: dark smooth gradients otherwise quantise into contour
// blotches (visible since RR output became smoother in 1.1.0). Fixed per pixel, so it adds no flicker.
float Dither(uint2 p){uint h=p.x*1973u+p.y*9277u+0x68e31da4u;h=(h^(h>>16))*0x7feb352du;h=(h^(h>>15))*0x846ca68bu;h^=h>>16;return (float(h&0xffffu)+float(h>>16))/65535.-1;}
// Local exposure (Unreal-style contrast scales, hdrOptions.w = strength 0..1): the local mean log luminance is blended
// from the 1/8..1/64 pyramid levels, each weighted by how close its mean is to this pixel (a cheap edge stop: next to a
// bright sky a dark facade takes the finer, darker level, so the lift does not halo across the edge). Below middle grey
// the local contrast shrinks by the strength (shade lifts), above it by half (sunlit areas keep their punch); detail
// around the local mean is kept. At most 2 EV either way.
float LocalExposure(float2 uv,float3 color){
    const float strength=hdrOptions.w;[branch]if(strength<=0)return 1;
    const float pixelLog=log2(max(dot(color,float3(.2126,.7152,.0722)),1e-6)),middle=log2(.18);float local=0,total=0;
    [unroll]for(uint level=2;level<6;++level){uint width,height;bloomLevels[level].GetDimensions(width,height);float2 coord=uv*float2(width,height)-.5,f=frac(coord);int2 b=int2(floor(coord)),s=int2(width,height)-1;
        const float mean=lerp(lerp(bloomLevels[level][clamp(b,0,s)].a,bloomLevels[level][clamp(b+int2(1,0),0,s)].a,f.x),lerp(bloomLevels[level][clamp(b+int2(0,1),0,s)].a,bloomLevels[level][clamp(b+1,0,s)].a,f.x),f.y);
        const float d=mean-pixelLog,w=exp2(float(level))*exp(-d*d*.5);local+=mean*w;total+=w;}
    local=total>1e-6?local/total:pixelLog;
    const float lift=(local<middle?strength:strength*.5)*(middle-local);
    return exp2(clamp(lift,-2,2));
}
// Toon outline (RT, like the Raster inverted hull), at render resolution before DLSS / output: a pixel within properties.z
// metres of a toon object that lies in front of it (sky, background or a farther part) takes a dark tint of that object's
// lit colour. Writes the image DLSS or the tone pass reads (filteredImage when filtered / NRD, else radianceImage).
float LinearRtDepth(float z){return .1*RT_FAR_PLANE/max(RT_FAR_PLANE-z*(RT_FAR_PLANE-.1),.0001);}
float3 ToonImage(uint2 p){return pathOptions.z>.5?filteredImage[p].rgb:radianceImage[p].rgb;}
[numthreads(8,8,1)]
void ToonOutlineMain(uint3 dispatch:SV_DispatchThreadID){
    const uint2 pixel=dispatch.xy;if(any(pixel>=uint2(parameters.xy))||toonOptions.x<.5)return;const int2 limit=int2(parameters.xy)-1;
    const uint centerId=uint(normalIdImage[pixel].w+.5);const float centerDepth=centerId?LinearRtDepth(depthImage[pixel]):1e6;
    float cover=0;int2 source=pixel;
    [loop]for(uint k=0;k<16;++k){const float angle=k*.3926991;const float2 dir=float2(cos(angle),sin(angle));
        [loop]for(uint r=1;r<=8;++r){const int2 q=clamp(int2(floor(float2(pixel)+.5+dir*r)),0,limit);const uint id=uint(normalIdImage[q].w+.5);if(id==0||all(q==int2(pixel)))continue;
            const ObjectData o=objects[id-1];if(CharacterType(o)!=4||o.properties.z<=0)continue;
            const float depth=LinearRtDepth(depthImage[q]),gap=centerDepth-depth;if(gap<(id==centerId?max(.03,depth*.05):.01))continue;
            const float reach=min(o.properties.z*toonOptions.y/max(depth,.05),8),c=saturate(reach-length(float2(q-int2(pixel)))+1);if(c>cover){cover=c;source=q;}break;}}
    [branch]if(cover<=0)return;
    const float3 lit=ToonImage(source),color=ToonImage(pixel),outline=lerp(color,lit*(lit/max(max(lit.r,max(lit.g,lit.b)),1e-4)*.07+.02)*2,cover);
    if(pathOptions.z>.5)filteredImage[pixel]=float4(outline,1);else radianceImage[pixel]=float4(outline,1);
    // DLSS RR: the line is a dark material, not dark lighting it would smooth away as noise.
    if(pathOptions.w>.5){rrDiffuseAlbedo[pixel]=float4(lerp(rrDiffuseAlbedo[pixel].rgb,.04.xxx,cover),1);rrSpecularAlbedo[pixel]=float4(lerp(rrSpecularAlbedo[pixel].rgb,0,cover),1);}
}
#include "RtLook.hlsli"
[numthreads(8,8,1)]
void ToneMain(uint3 dispatch:SV_DispatchThreadID){
    uint2 pixel=dispatch.xy;if(any(pixel>=uint2(counts.zw)))return;const float2 uv=(float2(pixel)+.5)/counts.zw;float3 color=LensHdr(pixel);
    // Falling rain / snow over the scene, hidden behind the first surface (depth at render resolution).
    [branch]if(weatherFall.x>0||weatherFall.y>0){const uint2 source=min(uint2(uv*parameters.xy),uint2(parameters.xy)-1);const float viewZ=LinearRtDepth(depthImage[source]);const float2 ndc=uv*float2(2,-2)+float2(-1,1);const float4 far=mul(float4(ndc,1,1),inverseVp);const float3 dir=normalize(far.xyz/far.w-eye.xyz);
        const float4 a=mul(float4(0,0,1,1),inverseVp),b=mul(float4(2/counts.w,0,1,1),inverseVp);const float pixelAngle=acos(saturate(dot(normalize(a.xyz/a.w-eye.xyz),normalize(b.xyz/b.w-eye.xyz))));
        const float4 fall=Precipitation(eye.xyz,dir,viewZ/max(dot(dir,normalize(cameraForward.xyz)),.05),float3(weatherFall.xy,weatherOptions.w),weatherLight.rgb,pixelAngle);color=color*(1-fall.a)+fall.rgb;}
    color*=SceneExposure();
    color*=LocalExposure(uv,color);
    if(postOptions.x>0){float3 bloom=0;for(uint level=0;level<6;++level)bloom+=BloomAt(level,uv);color+=bloom*(postOptions.x/6);}
    color=LookScene((color+LensFlare(uv))*Vignette(uv));
    [branch]if(hdrOptions.x>.5){outputImage[pixel]=float4(HdrDisplay(WhiteBalance(color))*hdrOptions.y,1);return;}
    outputImage[pixel]=float4(saturate(Srgb(LookDisplay(Grade(Filmic(WhiteBalance(color))),pixel))+Dither(pixel)/255),1);
}

// RT-owned edge-aware spatial filter. Raw accumulation is never fed back from filtered pixels.
[numthreads(8,8,1)]
void DenoiseMain(uint3 dispatch:SV_DispatchThreadID){
 uint2 pixel=dispatch.xy;if(any(pixel>=uint2(parameters.xy)))return;
 float4 guide=normalIdImage[pixel];float centerDepth=depthImage[pixel];float centerLinear=LinearRtDepth(centerDepth);float3 result=0;float total=0;
 for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){int2 q=clamp(int2(pixel)+int2(x,y),0,int2(parameters.xy)-1);float4 other=normalIdImage[q];if(other.w!=guide.w)continue;float normalWeight=guide.w>0?pow(saturate(dot(guide.xyz,other.xyz)),32):1;float z=depthImage[q],linearDepth=LinearRtDepth(z);float depthWeight=exp(-abs(linearDepth-centerLinear)*64/max(centerLinear,.1));float weight=exp(-.5*(x*x+y*y))*normalWeight*depthWeight;result+=radianceImage[q].rgb*weight;total+=weight;}
 filteredImage[pixel]=float4(result/max(total,1e-6),1);
}

[numthreads(8,8,1)]void NrdCompositeMain(uint3 thread:SV_DispatchThreadID){uint2 pixel=thread.xy;if(any(pixel>=uint2(parameters.xy)))return;float4 residual=nrdResidual[pixel];
/* The residual (fog in-scatter, sky, glass, emission) is not denoised by NRD: clamp a lone sample to 1.15x (opaque) / 1.05x (sky, glass) the second
   brightest / darkest neighbour of the same kind (opaque vs. not); light strips and edges span several pixels and stay. */
{int2 limit=int2(parameters.xy)-1;float first=0,second=0,low=1e30,secondLow=1e30;uint same=0;const float l=dot(residual.rgb,float3(.2126,.7152,.0722));
 [unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x)if(x!=0||y!=0){const float4 q=nrdResidual[uint2(clamp(int2(pixel)+int2(x,y),0,limit))];if((q.w>.5)!=(residual.w>.5))continue;++same;const float n=dot(q.rgb,float3(.2126,.7152,.0722));second=max(second,min(first,n));first=max(first,n);secondLow=min(secondLow,max(low,n));low=min(low,n);}
 if(same>=4){/* Sky / glass are smooth: tighter. */const float k=residual.w>.5?1.15:1.05,hi=second*k+1e-5,lo=secondLow/k;if(l>hi)residual.rgb*=hi/l;else if(l<lo)residual.rgb=l>1e-6?residual.rgb*(lo/l):lo.xxx;}}/* Non-opaque pixels (glass, sky) carry their full, progressively averaged colour in the residual. */float3 color=residual.rgb;if(residual.w>.5)color=nrdOutDiffuse[pixel].rgb*rrDiffuseAlbedo[pixel].rgb+nrdOutSpecular[pixel].rgb*rrSpecularAlbedo[pixel].rgb+residual.rgb;
 if(nrdOptions.y>.5){if(residual.w>.5)color+=diADiffuse[pixel].rgb*rrDiffuseAlbedo[pixel].rgb+diASpecular[pixel].rgb*rrSpecularAlbedo[pixel].rgb;const float4 guide=NRD_FrontEnd_UnpackNormalAndRoughness(rrNormalRoughness[pixel]);diPreviousGuide[pixel]=float4(guide.xyz,residual.w>.5?nrdViewZ[pixel]:-1);diPreviousMoments[pixel]=diMoments[pixel];}/* A still camera averages the composite progressively (the undenoised residual converges too). */if(parameters.w>0)color=lerp(color,filteredImage[pixel].rgb,parameters.w);filteredImage[pixel]=float4(max(color,0),1);}

/* ---- DI denoiser (Engine999; the NRD path without DLSS Ray Reconstruction) ----
   Direct light from ReSTIR DI is already low in noise; its shadows and highlights must stay sharp. NRD RELAX (6 A-trous
   passes) is tuned for indirect light and smeared them, so direct light is filtered here instead:
   DiTemporalMain - reprojects last frame's filtered DI (motion vectors, normal and view-Z tests per bilinear tap), clips it to
     the current 5x5 neighbourhood (mean +- gamma sigma) and blends; the history length (w) sets the blend.
   DiAtrousMain   - three edge-stopping A-trous passes (step 1, 2, 4; b1 = step): view Z, normal and a luminance test scaled
     by the local deviation, so penumbrae keep their width; glossy specular filters less. Step 1 writes the history. */
float DiLuminance(float3 c){return dot(c,float3(.2126,.7152,.0722));}
float4 DiGuideAt(int2 p){return NRD_FrontEnd_UnpackNormalAndRoughness(rrNormalRoughness[p]);}
bool DiOpaque(int2 p){return nrdResidual[p].w>.5;}
float2 DiTemporalSignal(int2 pixel,float2 previousPixel,float3 normal,float viewZ,float maximumLength,bool reset,uint channel,RWTexture2D<float4> noisy,RWTexture2D<float4> history,RWTexture2D<float4> destination){
    const int2 size=int2(parameters.xy);const float3 current=noisy[pixel].rgb;
    // 5x5 neighbourhood statistics of the noisy input (luminance) for history clipping.
    float mean=0,square=0,count=0;
    [unroll]for(int y=-2;y<=2;++y)[unroll]for(int x=-2;x<=2;++x){const int2 q=clamp(pixel+int2(x,y),0,size-1);if(!DiOpaque(q))continue;const float l=DiLuminance(noisy[q].rgb);mean+=l;square+=l*l;count+=1;}
    mean/=max(count,1);const float sigma=sqrt(max(square/max(count,1)-mean*mean,0));
    const float lc=DiLuminance(current);float3 previous=0;float2 moments=0;float length=0,weight=0;
    if(!reset){
        const float2 base=floor(previousPixel-.5);const float2 f=previousPixel-.5-base;
        [unroll]for(int t=0;t<4;++t){const int2 o=int2(t&1,t>>1);const int2 q=int2(base)+o;if(any(q<0)||any(q>=size))continue;
            const float4 guide=diPreviousGuide[q];if(guide.w<0)continue;
            if(dot(guide.xyz,normal)<.9||abs(guide.w-viewZ)>.05*viewZ+.02)continue;
            const float w=(o.x?f.x:1-f.x)*(o.y?f.y:1-f.y);const float4 h=history[q];const float4 pm=diPreviousMoments[q];previous+=h.rgb*w;length+=h.w*w;moments+=(channel?pm.zw:pm.xy)*w;weight+=w;}
    }
    // Few frames of history: the moments come from the 5x5 neighbourhood instead.
    if(weight<.05){destination[pixel]=float4(current,1);return float2(mean,mean*mean+sigma*sigma);}
    previous/=weight;length=length/weight;moments/=weight;
    // Clip the history luminance to the neighbourhood (moving lights and shadows do not ghost).
    const float gamma=2.,lo=max(mean-gamma*sigma,0),hi=mean+gamma*sigma,l=DiLuminance(previous);
    if(l>hi)previous*=hi/max(l,1e-6);else if(l<lo)previous=l>1e-6?previous*(lo/l):lo.xxx;
    length=min(length+1,maximumLength);
    destination[pixel]=float4(lerp(previous,current,1/length),length);
    moments=lerp(moments,float2(lc,lc*lc),max(1/length,.1));
    return length<4?float2(mean,mean*mean+sigma*sigma):moments;
}
[numthreads(8,8,1)]void DiTemporalMain(uint3 thread:SV_DispatchThreadID){const int2 pixel=int2(thread.xy);if(any(pixel>=int2(parameters.xy)))return;
    if(!DiOpaque(pixel)){diADiffuse[pixel]=0;diASpecular[pixel]=0;diMoments[pixel]=0;return;}
    const float4 guide=DiGuideAt(pixel);const float viewZ=nrdViewZ[pixel];
    const float2 previousPixel=(float2(pixel)+.5)+motionImage[pixel]*parameters.xy;const bool reset=nrdOptions.w>.5;
    const float2 d=DiTemporalSignal(pixel,previousPixel,guide.xyz,viewZ,24,reset,0,diInDiffuse,diHistoryDiffuse,diADiffuse);
    // Glossy highlights move with the view: shorter history.
    const float2 s=DiTemporalSignal(pixel,previousPixel,guide.xyz,viewZ,lerp(6,24,saturate(guide.w*2)),reset,1,diInSpecular,diHistorySpecular,diASpecular);
    diMoments[pixel]=float4(d,s);
}
void DiAtrousSignal(int2 pixel,int step,float3 normal,float viewZ,float strength,uint channel,RWTexture2D<float4> source,RWTexture2D<float4> destination){
    const int2 size=int2(parameters.xy);const float4 center=source[pixel];const float lc=DiLuminance(center.rgb);
    // Noise deviation from the temporal luminance moments (3x3 average; SVGF): low at a still shadow edge, so the edge stays.
    // Each wider pass sees an already smoothed image: the stop tightens with the step.
    float2 moments=0;float c=0;[unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x){const int2 q=clamp(pixel+int2(x,y),0,size-1);if(!DiOpaque(q))continue;const float4 m=diMoments[q];moments+=channel?m.zw:m.xy;c+=1;}
    moments/=max(c,1);/* The history average of n samples has 1/n of the sample variance. */const float deviation=sqrt(max(moments.y-moments.x*moments.x,0)/(float(step)*max(center.w,1)));
    const float phiL=4*deviation*strength+1e-4;const float kernel[3]={3./8,1./4,1./16};
    float3 sum=0;float total=0;
    [unroll]for(int y=-2;y<=2;++y)[unroll]for(int x=-2;x<=2;++x){const int2 q=pixel+int2(x,y)*step;if(any(q<0)||any(q>=size)||!DiOpaque(q))continue;
        const float4 g=DiGuideAt(q);const float z=nrdViewZ[q];const float3 v=source[q].rgb;
        float w=kernel[abs(x)]*kernel[abs(y)];
        w*=pow(saturate(dot(g.xyz,normal)),64);
        w*=exp(-abs(z-viewZ)/(.02*viewZ*step+1e-3));
        w*=exp(-abs(DiLuminance(v)-lc)/phiL);
        sum+=v*w;total+=w;}
    destination[pixel]=float4(total>1e-6?sum/total:center.rgb,center.w);
}
void DiAtrousPass(int2 pixel,int step,RWTexture2D<float4> sd,RWTexture2D<float4> ss,RWTexture2D<float4> dd,RWTexture2D<float4> ds){
    if(!DiOpaque(pixel)){dd[pixel]=sd[pixel];ds[pixel]=ss[pixel];return;}
    const float4 guide=DiGuideAt(pixel);const float viewZ=nrdViewZ[pixel];
    DiAtrousSignal(pixel,step,guide.xyz,viewZ,1,0,sd,dd);
    // Mirror-like specular keeps its detail (reflected light shapes).
    DiAtrousSignal(pixel,step,guide.xyz,viewZ,lerp(.1,1,saturate(guide.w*3)),1,ss,ds);
}
[numthreads(8,8,1)]void DiAtrousMain(uint3 thread:SV_DispatchThreadID){const int2 pixel=int2(thread.xy);if(any(pixel>=int2(parameters.xy)))return;
    if(bloomLevel==1)DiAtrousPass(pixel,1,diADiffuse,diASpecular,diHistoryDiffuse,diHistorySpecular);
    else if(bloomLevel==2)DiAtrousPass(pixel,2,diHistoryDiffuse,diHistorySpecular,diBDiffuse,diBSpecular);
    else DiAtrousPass(pixel,4,diBDiffuse,diBSpecular,diADiffuse,diASpecular);
}

#ifdef E999_RESTIR_PT_SHADER
#include "RtxdiPtBridge.hlsli"
#endif


#if E999_HISTORY_SURFACE_PROBE
RWStructuredBuffer<float4> historySurfaceProbe:register(u4,space1);
[numthreads(1,1,1)]void HistorySurfaceMain(uint3 tid:SV_DispatchThreadID){
    RayDesc ray;ray.Origin=eye.xyz;ray.Direction=normalize(cameraForward.xyz);ray.TMin=.01;ray.TMax=RT_FAR_PLANE;
    RAB_PathTracerUserData data=RAB_EmptyPathTracerUserData();
    RAB_PathTracerUserDataSetPathType(data,RTXDI_PTPathTraceInvocationType_Temporal);
    RAB_RayPayload current=RAB_TraceSurfaceFrame(ray,1,rtPreviousPath);
    RAB_PathTracerUserDataSetPathType(data,RTXDI_PTPathTraceInvocationType_TemporalInverse);
    RAB_RayPayload previous=RAB_TraceSurfaceFrame(ray,1,rtPreviousPath);
    historySurfaceProbe[0]=float4(current.surface.normal,current.surface.objectId);
    historySurfaceProbe[1]=float4(previous.surface.normal,previous.surface.objectId);
    historySurfaceProbe[2]=float4(current.surface.position,current.distance);
    historySurfaceProbe[3]=float4(previous.surface.position,previous.distance);
}
#endif
