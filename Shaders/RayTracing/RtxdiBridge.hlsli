// Engine-owned application bridge; SDK algorithms are included without modification.
// This software contains source code provided by NVIDIA Corporation.
#define RTXDI_ENABLE_PRESAMPLING 1
#define RTXDI_REGIR_MODE 1
#include <Rtxdi/ReGIR/ReGIRParameters.h>
#include <Rtxdi/RtxdiParameters.h>
#include <Rtxdi/DI/ReSTIRDIParameters.h>
#include <Rtxdi/Utils/RandomSamplerState.hlsli>
#include <Rtxdi/DI/Reservoir.hlsli>
struct RAB_Surface {
    float3 position; float depth;
    float3 normal; float roughness;
    float3 color; float metallic;
    float3 view; uint objectId;
    float3 tangent;float occlusionLoss; // 1 - material AO (0 = none). AO scales indirect diffuse only, as in the path tracer.
    float4 geometry; // oriented geometric normal, front-facing sign
};
struct RAB_LightInfo { uint index; bool previous; };
struct RAB_LightSample { float3 position;float3 receiverOrigin; float3 contribution;float3 diffuse;float3 incident;float3 radiance;float solidAnglePdf;float bsdfPdf;bool shadow; };
RWStructuredBuffer<RTXDI_PackedDIReservoir> diReservoirs : register(u12);
RWStructuredBuffer<RAB_Surface> diSurfaces : register(u13);
StructuredBuffer<float2> diNeighborOffsets : register(RT_NEIGHBOR_REGISTER);
StructuredBuffer<uint2> emissiveTriangles : register(RT_TRIANGLE_REGISTER);
// World-space vertices of every emissive triangle, written by EmissiveCacheMain before the main pass
// each frame: [6t .. 6t+2] current a, b, c and [6t+3 .. 6t+5] previous. Light candidates read these
// instead of indices, vertex buffers and two object matrices per candidate.
RWStructuredBuffer<float4> emissiveCache : register(u0, space10);
#define RTXDI_LIGHT_RESERVOIR_BUFFER diReservoirs
#define RTXDI_NEIGHBOR_OFFSETS_BUFFER diNeighborOffsets
RAB_Surface RAB_EmptySurface(){return (RAB_Surface)0;}
RAB_LightSample RAB_EmptyLightSample(){return (RAB_LightSample)0;}
bool RAB_IsSurfaceValid(RAB_Surface s){return s.objectId!=0;}
float3 RAB_GetSurfaceNormal(RAB_Surface s){return s.normal;}
float RAB_GetSurfaceLinearDepth(RAB_Surface s){return s.depth;}
uint RAB_GetMaterial(RAB_Surface s){return s.objectId;}
bool RAB_AreMaterialsSimilar(uint a,uint b){return a==b;}
int2 RAB_ClampSamplePositionIntoView(int2 pixel,bool previous){return clamp(pixel,0,int2(parameters.xy)-1);}
RAB_Surface RAB_GetGBufferSurface(int2 pixel,bool previous){
    if(any(pixel<0)||any(pixel>=int2(parameters.xy)))return RAB_EmptySurface();
    uint side=uint(diOptions.z)^(previous?1:0);
    return diSurfaces[side*(uint(parameters.x)*uint(parameters.y))+uint(pixel.y)*uint(parameters.x)+uint(pixel.x)];
}
// Up to RT_FULL_LIGHT_LOOP (32) analytic lights are shaded exactly by Direct() (one shadow ray each for lights in range), so
// ReSTIR DI resamples only the mesh lights after them. Picking one of a handful of spot lights per
// pixel left coarse noise in lit floor pools that DLSS RR smeared into wrinkles while the camera moved.
uint RtxdiFirstLight(){return uint(counts.x)<=RT_FULL_LIGHT_LOOP?uint(counts.x):0;}
// Per point with the light grid: where at most RT_FULL_LIGHT_LOOP analytic lights reach p (its cell list), Direct() shades them
// exactly and ReSTIR DI leaves them out (zero target there, see RAB_SamplePolymorphicLight), so 10000 street lamps a few of
// which reach each point are noise-free like a 15-lamp room.
bool RtxdiExactAnalyticLightsAt(float3 p){const LightList list=LightListAt(p);return list.count<=LightListExact(list);}
// Set while DirectRtxdi runs: analytic lights then have zero target at surfaces where Direct() shades them exactly.
static bool rtDiAnalyticExclusion=false;
// ReSTIR PT samples the sun as one virtual light after the analytic and mesh lights (PT next-event estimation and
// its reuse only; DI/ReGIR never select it). Without it bounce light from the sun reached secondary vertices only
// when a BSDF ray happened to hit the 0.5 degree sun disk, so sun-lit scenes lost their indirect light under PT.
uint PtSunLightIndex(){return uint(counts.x+diOptions.w);}
bool PtSunLight(uint index){return sunIrradiance.w>.5&&index==PtSunLightIndex();}
// ReSTIR PT light choice: half of the light samples go to the analytic lights and half to the emissive triangles,
// uniform within each set. One uniform choice over both made 22 lamps next to thousands of emissive triangles
// (lantern meshes) almost never sampled: lamp bounce light was missing and the rare hits were orange fireflies.
float PtAnalyticChoice(){return counts.x<.5?0:(diOptions.w<.5?1:.5);}
float PtLightSelectionPdf(uint index){float a=PtAnalyticChoice();return index<uint(counts.x)?a/max(counts.x,1):(1-a)/max(diOptions.w,1);}
uint PtChooseLight(float u){float a=PtAnalyticChoice();if(u<a)return min(uint(u/a*counts.x),uint(counts.x)-1);return uint(counts.x)+min(uint((u-a)/(1-a)*diOptions.w),uint(diOptions.w)-1);}
// Same split for one-sample estimators at a point (fog, volume and fluid in-scattering): the analytic half picks from the point's
// light-grid list instead of all lights. An empty complete list returns light 0, which cannot reach p (zero contribution).
// ReSTIR PT keeps PtChooseLight: its shifts re-evaluate the selection pdf at moved vertices.
uint PtChooseLightAt(float u,float3 p){float a=PtAnalyticChoice();if(u>=a)return PtChooseLight(u);const LightList list=LightListAt(p);if(!list.grid)return PtChooseLight(u);if(list.count==0)return 0;return LightListLight(list,min(uint(u/a*float(list.count)),list.count-1));}
float PtLightSelectionPdfAt(uint index,float3 p){if(index>=uint(counts.x))return PtLightSelectionPdf(index);const LightList list=LightListAt(p);return PtAnalyticChoice()/max(float(list.count),1);}
int RAB_TranslateLightIndex(uint index,bool currentToPrevious){return index<uint(counts.x+diOptions.w)||PtSunLight(index)?int(index):-1;}
RAB_LightInfo RAB_LoadLightInfo(uint index,bool previous){RAB_LightInfo light;light.index=index;light.previous=previous;return light;}
RAB_LightSample RAB_SamplePolymorphicLight(RAB_LightInfo light,RAB_Surface surface,float2 uv){
    RAB_LightSample sample=RAB_EmptyLightSample();sample.receiverOrigin=OffsetRayOrigin(surface.position,dot(surface.geometry.xyz,surface.geometry.xyz)>0?surface.geometry.xyz:surface.normal);float3 incident=0;bool sun=PtSunLight(light.index),meshLight=!sun&&light.index>=uint(counts.x);sample.shadow=meshLight||sun;
    if(sun){
        const float c=1-uv.x*(1-sunDirection.w),s=sqrt(max(0,1-c*c)),phi=6.2831853*uv.y;const float3 w=sunDirection.xyz,a=abs(w.y)<.99?float3(0,1,0):float3(1,0,0),t=normalize(cross(a,w)),b=cross(w,t);
        sample.position=surface.position+normalize(t*(s*cos(phi))+b*(s*sin(phi))+w*c)*20000;sample.solidAnglePdf=SunPdf();sample.radiance=sunIrradiance.rgb*sample.solidAnglePdf;incident=sunIrradiance.rgb;
    }else
    if(meshLight){
        const uint emitter=light.index-uint(counts.x);uint2 triangleData=emissiveTriangles[emitter];ObjectData o=objects[triangleData.x];
        float u=sqrt(uv.x);float3 bary=float3(1-u,u*(1-uv.y),u*uv.y);if(!AcceptAlpha(triangleData.x,triangleData.y,bary.yz))return sample;
        const uint cached=emitter*6+(light.previous?3:0);const float3 a=emissiveCache[cached].xyz,b=emissiveCache[cached+1].xyz,c=emissiveCache[cached+2].xyz;
        sample.position=a*bary.x+b*bary.y+c*bary.z;float3 areaNormal=cross(b-a,c-a),delta=sample.position-surface.position;float squaredDistance=dot(delta,delta),twiceArea=length(areaNormal);if(squaredDistance<1e-8||twiceArea<1e-8)return sample;
        // Candidate generation and resampling use the constant emission as target function
        // (map code inside RTXDI's inlined candidate loops cost ~5% frame time); callers that
        // evaluate a final sample apply ApplyEmissionMap, which keeps the estimate unbiased.
        sample.radiance=o.emissionGlass.rgb;sample.solidAnglePdf=squaredDistance/max(.5*abs(dot(areaNormal,delta*rsqrt(squaredDistance))),1e-12);incident=sample.radiance/sample.solidAnglePdf;
    }else{
        if(rtDiAnalyticExclusion&&RtxdiExactAnalyticLightsAt(surface.position))return sample;
        LightData l;if(light.previous)l=previousLights[light.index];else l=lights[light.index];sample.shadow=l.options.z>.5;float z=1-2*uv.x,r=sqrt(max(0,1-z*z)),angle=uv.y*6.2831853;
        sample.position=l.positionRange.xyz+.08*float3(r*cos(angle),z,r*sin(angle));float3 delta=sample.position-surface.position;float distance=length(delta);if(distance<.001||distance>=l.positionRange.w||l.colorIntensity.w<=0)return sample;
        float3 direction=delta/distance;float cone=l.options.x>.5?smoothstep(l.options.y,l.directionInner.w,dot(-direction,l.directionInner.xyz)):1;
        float fade=saturate(1-pow(distance/l.positionRange.w,4));incident=l.colorIntensity.rgb*l.colorIntensity.w*(fade*fade/max(distance*distance,.04))*cone;
    }
    if(!meshLight&&!sun){sample.radiance=incident;sample.solidAnglePdf=1;}sample.incident=incident;
    float3 delta=sample.position-surface.position;float distance=length(delta);if(distance<1e-6)return sample;float3 direction=delta/distance;float cosine=dot(surface.normal,direction);uint character=surface.objectId?CharacterType(objects[max(surface.objectId,1u)-1]):0;if(cosine<=0&&character!=3)return sample;float unusedPdf;
    if(character==3){sample.contribution=HairEvaluate(objects[surface.objectId-1],surface.normal,surface.tangent,surface.view,direction,surface.color,surface.roughness,unusedPdf)*incident;sample.bsdfPdf=unusedPdf;return sample;}
    sample.diffuse=DiffuseBrdf(surface.normal,surface.view,direction,surface.color,surface.metallic)*incident*cosine;
    SetSurfaceLobes(surface.objectId,surface.tangent);sample.contribution=EvaluateBrdf(surface.normal,surface.view,direction,surface.color,surface.roughness,surface.metallic,unusedPdf)*incident*cosine;sample.bsdfPdf=unusedPdf;
    return sample;
}
// Emission-map factor of a final mesh-light sample (1 for analytic lights / untextured emitters).
void ApplyEmissionMap(inout RAB_LightSample sample,uint index,float2 uv){
    [branch]if(index<uint(counts.x)||PtSunLight(index))return;uint2 triangleData=emissiveTriangles[index-uint(counts.x)];ObjectData o=objects[triangleData.x];
    [branch]if((uint(o.uvMesh.w)&4096)==0)return;float u=sqrt(uv.x);float3 map=EmissionMapAtTriangle(o,triangleData.y,float2(u*(1-uv.y),u*uv.y));
    sample.radiance*=map;sample.contribution*=map;sample.diffuse*=map;sample.incident*=map;
}
float RAB_GetLightSampleTargetPdfForSurface(RAB_LightSample light,RAB_Surface surface){return max(dot(light.contribution,float3(.2126,.7152,.0722)),0);}
bool RAB_GetTemporalConservativeVisibility(RAB_Surface current,RAB_Surface previous,RAB_LightSample light){if(!light.shadow)return true;return PreviousVisibility(OffsetRayOrigin(previous.position,previous.normal),light.position,true)>0;}
// ReGIR uses the original SDK presampling and RIS selection routines.
RWStructuredBuffer<uint2> regirRis : register(u27);
#define RTXDI_RIS_BUFFER regirRis
RAB_LightInfo RAB_EmptyLightInfo(){return (RAB_LightInfo)0;}
bool RAB_StoreCompactLightInfo(uint pointer,RAB_LightInfo info){return false;}
RAB_LightInfo RAB_LoadCompactLightInfo(uint pointer){return RAB_LoadLightInfo(regirRis[pointer].x,false);}
float RAB_GetLightTargetPdfForVolume(RAB_LightInfo info,float3 center,float radius){
 float3 power,position;float area=1;
 if(info.index<uint(counts.x)){LightData l=lights[info.index];position=l.positionRange.xyz;power=l.colorIntensity.rgb*l.colorIntensity.w;if(length(position-center)-radius>=l.positionRange.w)return 0;}
 else {uint2 t=emissiveTriangles[info.index-uint(counts.x)];ObjectData o=objects[t.x];uint mesh=uint(o.uvMesh.z),j=t.y*3;float3 a=mul(float4(VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][j]),1),o.world).xyz,b=mul(float4(VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][j+1]),1),o.world).xyz,c=mul(float4(VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][j+2]),1),o.world).xyz;position=(a+b+c)/3;area=.5*length(cross(b-a,c-a));radius+=max(length(a-position),max(length(b-position),length(c-position)));power=o.emissionGlass.rgb;}
 return max(dot(power,float3(.2126,.7152,.0722))*area,0)/max(pow(max(length(position-center)-radius,0),2),.04);
}
#include <Rtxdi/LightSampling/PresamplingFunctions.hlsli>
ReGIR_Parameters RegirParameters(){ReGIR_Parameters p=(ReGIR_Parameters)0;p.commonParams.centerX=eye.x;p.commonParams.centerY=eye.y;p.commonParams.centerZ=eye.z;p.commonParams.lightsPerCell=RT_REGIR_LIGHTS_PER_CELL;p.commonParams.cellSize=4;p.commonParams.samplingJitter=.5;p.commonParams.numRegirBuildSamples=8;p.gridParams.cellsX=p.gridParams.cellsY=p.gridParams.cellsZ=16;return p;}
RTXDI_LightBufferRegion RegirLights(){RTXDI_LightBufferRegion r=(RTXDI_LightBufferRegion)0;r.firstLightIndex=RtxdiFirstLight();r.numLights=uint(counts.x+diOptions.w)-r.firstLightIndex;return r;}
// ReGIR's grid covers only the analytic lights DI samples (point/spot lights with a range, beyond the RT_FULL_LIGHT_LOOP ones shaded
// exactly); emissive triangles are always picked uniformly. Its distance-only cell target suits ranged lights, but for emissive triangles
// a light with a tiny cell probability got a huge RIS weight whenever it was picked, so whole cells flashed on glossy surfaces
// (Bistro interior with RR: one frame up to 2.6x the HDR mean, moving error p99 0.69 against 0.21 without ReGIR; accumulated means were right).
RTXDI_LightBufferRegion RegirAnalyticLights(){RTXDI_LightBufferRegion r=(RTXDI_LightBufferRegion)0;r.firstLightIndex=RtxdiFirstLight();r.numLights=uint(counts.x)-min(r.firstLightIndex,uint(counts.x));return r;}
RTXDI_LightBufferRegion RegirEmissiveLights(){RTXDI_LightBufferRegion r=(RTXDI_LightBufferRegion)0;r.firstLightIndex=uint(counts.x);r.numLights=uint(diOptions.w);return r;}
RTXDI_LocalLightSelectionContext RegirSelection(RAB_Surface surface,inout RTXDI_RandomSamplerState rng){
 RTXDI_LocalLightSelectionContext selection=RTXDI_InitializeLocalLightSelectionContextUniform(RegirAnalyticLights());
 if(regirOptions.x>.5){ReGIR_Parameters p=RegirParameters();float3 jitter=float3(RTXDI_GetNextRandom(rng),RTXDI_GetNextRandom(rng),RTXDI_GetNextRandom(rng))-.5;int cell=RTXDI_ReGIR_WorldPosToCellIndex(p,surface.position+jitter*(p.commonParams.cellSize*p.commonParams.samplingJitter));if(cell>=0){RTXDI_RISTileInfo tile;tile.risTileSize=p.commonParams.lightsPerCell;tile.risTileOffset=uint(cell)*tile.risTileSize;selection=RTXDI_InitializeLocalLightSelectionContextRIS(tile);}}
 return selection;
}
[numthreads(64,1,1)]void RegirMain(uint3 tid:SV_DispatchThreadID){if(tid.x>=RT_REGIR_SLOTS)return;RTXDI_RandomSamplerState rng=RTXDI_InitRandomSampler(uint2(tid.x,0),uint(parameters.z),7),coherent=RTXDI_InitRandomSampler(uint2(tid.x/RT_REGIR_LIGHTS_PER_CELL,0),uint(parameters.z),8);RTXDI_RISBufferSegmentParameters segment=(RTXDI_RISBufferSegmentParameters)0;if(RegirAnalyticLights().numLights==0){regirRis[tid.x]=uint2(0,0);return;}RTXDI_PresampleLocalLightsForReGIR(rng,coherent,tid.x,RegirAnalyticLights(),segment,RegirParameters());}
#include <Rtxdi/DI/SpatioTemporalResampling.hlsli>
RTXDI_ReservoirBufferParameters DiBufferParameters(){RTXDI_ReservoirBufferParameters p=(RTXDI_ReservoirBufferParameters)0;uint blocksX=(uint(parameters.x)+RTXDI_RESERVOIR_BLOCK_SIZE-1)/RTXDI_RESERVOIR_BLOCK_SIZE,blocksY=(uint(parameters.y)+RTXDI_RESERVOIR_BLOCK_SIZE-1)/RTXDI_RESERVOIR_BLOCK_SIZE;p.reservoirBlockRowPitch=blocksX*RTXDI_RESERVOIR_BLOCK_SIZE*RTXDI_RESERVOIR_BLOCK_SIZE;p.reservoirArrayPitch=p.reservoirBlockRowPitch*blocksY;return p;}
#include "RtxdiGiBridge.hlsli"
void StoreEmptyDi(uint2 pixel){if(giOptions.x>.5){RTXDI_StoreGIReservoir(RTXDI_EmptyGIReservoir(),DiBufferParameters(),pixel,uint(diOptions.z));if(giOptions.z>.5)RTXDI_StoreGIReservoir(RTXDI_EmptyGIReservoir(),DiBufferParameters(),pixel,2);}if(diOptions.x<.5&&giOptions.x<.5&&ptOptions.x<.5)return;diSurfaces[uint(diOptions.z)*(uint(parameters.x)*uint(parameters.y))+pixel.y*uint(parameters.x)+pixel.x]=RAB_EmptySurface();if(diOptions.x>.5)RTXDI_StoreDIReservoir(RTXDI_EmptyDIReservoir(),DiBufferParameters(),pixel,uint(diOptions.z));}
// BRDF-ray candidates (RTXDI's initial BRDF samples). The path drops emission found by the first bounce after ReSTIR DI
// (it would be counted twice), so before this the reflections of emissive panels on glossy floors depended on 16 uniform
// picks among thousands of emissive triangles: Zero Day's floor lost the ceiling-light reflections and showed grey
// clouds while moving. Surfaces below this roughness add one VNDF ray; a hit on an emissive triangle is a candidate,
// and both strategies use the balance heuristic in the (light, uv) domain, so the estimate stays unbiased.
#define RT_DI_BRDF_ROUGHNESS .7
// Index of (object, primitive) in emissiveTriangles (sorted by object, then primitive), or -1 when it is not a light.
int EmitterIndex(uint id,uint primitive){
    const uint count=uint(diOptions.w);uint low=0,high=count;
    while(low<high){const uint middle=(low+high)/2;if(emissiveTriangles[middle].x<id)low=middle+1;else high=middle;}
    const uint index=low+primitive;return index<count&&emissiveTriangles[index].x==id&&emissiveTriangles[index].y==primitive?int(index):-1;
}
// Density of the BRDF strategy at a mesh-light sample in the (light, uv) domain: the VNDF pdf of its direction times the
// solid angle per uv area (1 / solidAnglePdf). Uses the lobes set by SetSurfaceLobes for this surface.
float DiBrdfDensity(RAB_Surface surface,RAB_LightSample sample){
    if(sample.solidAnglePdf<=0)return 0;const float3 l=normalize(sample.position-surface.position);if(dot(surface.normal,l)<=0)return 0;
    float distribution,g1v,g1l;BaseGgx(surface.normal,surface.view,l,surface.roughness,distribution,g1v,g1l);
    return distribution*g1v/(4*max(dot(surface.normal,surface.view),1e-6))/sample.solidAnglePdf;
}
float3 DirectRtxdi(uint2 pixel,RAB_Surface surface,float3 previousPosition,out float3 diffuseLight){
    diffuseLight=0;rtDiAnalyticExclusion=true;
    uint side=uint(diOptions.z);diSurfaces[side*(uint(parameters.x)*uint(parameters.y))+pixel.y*uint(parameters.x)+pixel.x]=surface;
    RTXDI_RandomSamplerState rng=RTXDI_InitRandomSampler(pixel,uint(parameters.z),1);RTXDI_DIReservoir initial=RTXDI_EmptyDIReservoir();RAB_LightSample selected=RAB_EmptyLightSample();
    // Analytic candidates: none where Direct() shades this point's lights exactly; else its light-grid list (uniform, every light
    // that can reach it); else (no complete list) the ReGIR cell or all analytic lights. With both analytic and emissive candidates,
    // 8 come from each. The two regions are disjoint, so each candidate's weight is normalised by its own strategy's count
    // (x2 of the 16 that FinalizeResampling divides by).
    const LightList list=LightListAt(surface.position);const bool exact=list.count<=LightListExact(list),gridList=!exact&&list.grid;
    const uint emissiveCount=uint(diOptions.w),analyticCount=exact?0:list.count,lightCount=analyticCount+emissiveCount;
    const bool regir=!exact&&!gridList&&regirOptions.x>.5&&RegirAnalyticLights().numLights>0;const bool split=(regir||gridList)&&emissiveCount>0;
    RTXDI_LocalLightSelectionContext selection,emissive=RTXDI_InitializeLocalLightSelectionContextUniform(RegirEmissiveLights());if(regir)selection=RegirSelection(surface,rng);else if(exact)selection=emissive;else selection=RTXDI_InitializeLocalLightSelectionContextUniform(RegirLights());
    // Grid list: one candidate per stratum of the list (8 strata beside 8 emissive candidates, else 16; a short list is enumerated).
    // FinalizeResampling divides by the total M, so a stratum candidate carries stratum size * M and an emissive one E * M / 8.
    const uint strata=gridList?min(list.count,split?8u:16u):0u,candidates=gridList?strata+(split?8u:0u):16u;
    // Light-strategy density of one emissive triangle (uniform picks: 8 of the split candidates over the emissive set, else all
    // candidates over the set they are drawn from).
    const bool brdfStrategy=emissiveCount>0&&surface.roughness<RT_DI_BRDF_ROUGHNESS;
    const float emissiveDensity=emissiveCount>0?(split?8.:float(candidates))/float(exact||split?emissiveCount:uint(counts.x+diOptions.w)-RtxdiFirstLight()):0;
    if(brdfStrategy)SetSurfaceLobes(surface.objectId,surface.tangent);
    if(lightCount>0)for(uint i=0;i<candidates;++i){uint light;float invSourcePdf;RAB_LightInfo info;const float u=RTXDI_GetNextRandom(rng);
        if(gridList){if(i<strata){const uint begin=i*list.count/strata,size=(i+1)*list.count/strata-begin;light=LightListLight(list,begin+min(uint(u*float(size)),size-1));info=RAB_LoadLightInfo(light,false);invSourcePdf=float(size*candidates);}
                     else{RTXDI_SelectNextLocalLight(emissive,u,info,light,invSourcePdf);invSourcePdf*=float(candidates)/8;}}
        else{if(split&&i>=8)RTXDI_SelectNextLocalLight(emissive,u,info,light,invSourcePdf);else RTXDI_SelectNextLocalLight(selection,u,info,light,invSourcePdf);if(split)invSourcePdf*=2;}float2 uv=float2(RTXDI_GetNextRandom(rng),RTXDI_GetNextRandom(rng));RAB_LightSample candidate=RAB_SamplePolymorphicLight(info,surface,uv);
        // Balance heuristic: candidates / invSourcePdf is this strategy's density; the BRDF strategy's is added for mesh lights.
        if(brdfStrategy&&light>=uint(counts.x))invSourcePdf=float(candidates)/(float(candidates)/invSourcePdf+DiBrdfDensity(surface,candidate));
        if(RTXDI_StreamSample(initial,light,uv,RTXDI_GetNextRandom(rng),RAB_GetLightSampleTargetPdfForSurface(candidate,surface),invSourcePdf))selected=candidate;}
    if(brdfStrategy){
        uint seed=RTXDI_JenkinsHash(uint(RTXDI_GetNextRandom(rng)*16777216.)^(pixel.x*73856093u)^(pixel.y*19349663u));const float3 l=reflect(-surface.view,SampleBaseGgx(surface.normal,surface.view,surface.roughness,seed));
        if(dot(surface.normal,l)>0&&dot(surface.geometry.xyz,l)*sign(dot(surface.geometry.xyz,surface.geometry.xyz))>=0){
            RayDesc ray;ray.Origin=OffsetRayOrigin(surface.position,dot(surface.geometry.xyz,surface.geometry.xyz)>0?surface.geometry.xyz:surface.normal);ray.Direction=l;ray.TMin=0;ray.TMax=RT_FAR_PLANE;
            RayQuery<RAY_FLAG_NONE> q;q.TraceRayInline(scene,RAY_FLAG_NONE,1,ray);while(q.Proceed()){if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE&&AcceptAlpha(q.CandidateInstanceID(),(q.CandidatePrimitiveIndex()+q.CandidateGeometryIndex()),q.CandidateTriangleBarycentrics()))q.CommitNonOpaqueTriangleHit();}
            if(q.CommittedStatus()==COMMITTED_TRIANGLE_HIT&&(uint(objects[q.CommittedInstanceID()].uvMesh.w)&512)==0){
                const int emitter=EmitterIndex(q.CommittedInstanceID(),q.CommittedPrimitiveIndex()+q.CommittedGeometryIndex());
                if(emitter>=0){
                    // Hit barycentrics to the uv of RAB_SamplePolymorphicLight (u = sqrt(uv.x), bary = (1-u, u(1-uv.y), u uv.y)).
                    const float2 b=q.CommittedTriangleBarycentrics();const float s=saturate(b.x+b.y);const float2 uv=float2(s*s,s>1e-6?saturate(b.y/s):0);
                    const uint light=uint(counts.x)+uint(emitter);RAB_LightSample candidate=RAB_SamplePolymorphicLight(RAB_LoadLightInfo(light,false),surface,uv);
                    const float density=emissiveDensity+DiBrdfDensity(surface,candidate);
                    if(density>0&&RTXDI_StreamSample(initial,light,uv,RTXDI_GetNextRandom(rng),RAB_GetLightSampleTargetPdfForSurface(candidate,surface),float(candidates)/density))selected=candidate;
                }
            }
        }
    }
    // The weights above are normalised by the light candidate count; the BRDF candidate does not add to it.
    RTXDI_FinalizeResampling(initial,1,float(candidates));initial.M=min(initial.M,candidates);RTXDI_DIReservoir reservoir=initial;
    RTXDI_ReservoirBufferParameters buffers=DiBufferParameters();
    if(diOptions.y>.5&&lightCount>0){
        float4 currentClip=mul(float4(surface.position,1),currentVp),previousClip=mul(float4(previousPosition,1),previousVp);float2 currentUv=currentClip.xy/currentClip.w*float2(.5,-.5)+.5,previousUv=previousClip.w>1e-6?previousClip.xy/previousClip.w*float2(.5,-.5)+.5:currentUv;
        float3 motion=float3((previousUv-currentUv)*parameters.xy,length(previousPosition-previousEye.xyz)-surface.depth);
        RTXDI_RuntimeParameters runtime=(RTXDI_RuntimeParameters)0;runtime.neighborOffsetMask=255;runtime.frameIndex=uint(parameters.z);
        RTXDI_DISpatioTemporalResamplingParameters reuse=(RTXDI_DISpatioTemporalResamplingParameters)0;reuse.depthThreshold=.03;reuse.normalThreshold=.9;reuse.biasCorrectionMode=RTXDI_BIAS_CORRECTION_RAY_TRACED;/* PAIRWISE measured slower here (trace 7.22 -> 7.80 ms) and larger */reuse.maxHistoryLength=4;reuse.numSamples=1;reuse.numDisocclusionBoostSamples=4;reuse.samplingRadius=8;reuse.enableMaterialSimilarityTest=1;
        // Stored reservoirs carry their final visibility (occluded samples dropped, see the end of this
        // function), which is what the temporal visibility shortcut assumes.
        reuse.enableVisibilityShortcut=1;
        // RR needs temporal variation even when the camera is still. Permute the
        // history lookup rather than repeatedly inheriting the same pixel's sample.
        reuse.enablePermutationSampling=pathOptions.w>.5;
        reuse.uniformRandomNumber=RTXDI_JenkinsHash(uint(parameters.z));
        int2 temporalPixel;reservoir=RTXDI_DISpatioTemporalResampling(pixel,surface,initial,rng,motion,side^1,runtime,buffers,reuse,temporalPixel,selected);
    }
    if(!RTXDI_IsValidDIReservoir(reservoir)){rtDiAnalyticExclusion=false;RTXDI_StoreDIReservoir(reservoir,buffers,pixel,side);return 0;}
    selected=RAB_SamplePolymorphicLight(RAB_LoadLightInfo(RTXDI_GetDIReservoirLightIndex(reservoir),false),surface,RTXDI_GetDIReservoirSampleUV(reservoir));rtDiAnalyticExclusion=false;ApplyEmissionMap(selected,RTXDI_GetDIReservoirLightIndex(reservoir),RTXDI_GetDIReservoirSampleUV(reservoir));
    const float3 visibility=selected.shadow?ShadowTransmittance(OffsetRayOrigin(surface.position,surface.normal),selected.position):1;
    const float invPdf=RTXDI_GetDIReservoirInvPdf(reservoir);
    // Final visibility reuse: the stored reservoir carries this pixel's shadow result and an occluded
    // sample is dropped (M kept). Reusing occluded light samples temporally and spatially made
    // penumbrae and lamp-lit interiors boil (one frame a neighbour's visible light, the next its
    // shadowed one).
    RTXDI_StoreVisibilityInDIReservoir(reservoir,visibility,true);
    RTXDI_StoreDIReservoir(reservoir,buffers,pixel,side);NoteLightHighlight((selected.contribution-selected.diffuse)*invPdf*visibility,length(selected.position-surface.position));
    diffuseLight=selected.diffuse*invPdf*visibility;return selected.contribution*invPdf*visibility;
}


