// Engine-owned RTXDI 3.1 ReSTIR PT bridge. SDK algorithms are unmodified.
#include <Rtxdi/PT/ReSTIRPTParameters.h>
RWStructuredBuffer<RTXDI_PackedPTReservoir> ptReservoirs : register(u28);
#define RTXDI_PT_RESERVOIR_BUFFER ptReservoirs
#define RAB_DISTANT_LIGHT_DISTANCE 300.0
float RAB_GetSurfaceRoughness(RAB_Surface s){if(!RAB_IsSurfaceValid(s))return 0;return CharacterType(objects[max(s.objectId,1u)-1])==3?0:s.roughness;}
float3 RAB_GetSurfaceViewDir(RAB_Surface s){return s.view;}
void RAB_SetSurfaceWorldPos(inout RAB_Surface s,float3 p){s.position=p;}
void RAB_SetSurfaceNormal(inout RAB_Surface s,float3 n){s.normal=n;}
float RAB_SurfaceEvaluateBrdfPdf(RAB_Surface s,float3 direction){if(!RAB_IsSurfaceValid(s))return 0;float pdf;if(CharacterType(objects[max(s.objectId,1u)-1])==3){HairEvaluate(objects[s.objectId-1],s.normal,s.tangent,s.view,direction,s.color,s.roughness,pdf);return pdf;}SetSurfaceLobes(s.objectId,s.tangent);EvaluateBrdf(s.normal,s.view,direction,s.color,s.roughness,s.metallic,pdf);return pdf;}
float3 RAB_GetReflectedBsdfRadianceForSurface(float3 p,float3 radiance,RAB_Surface s){return GiReflectedRadiance(p,radiance,s);}
float3 RAB_GetPTSampleTargetPdfForSurface(float3 p,float3 radiance,RAB_Surface s){return GiReflectedRadiance(p,radiance,s);}
float3 RAB_LightSamplePosition(RAB_LightSample s){return s.position;}
float3 RAB_LightSampleRadiance(RAB_LightSample s){return s.radiance*(s.shadow?ShadowTransmittanceFrame(s.receiverOrigin,s.position,rtPreviousPath):1);}
float RAB_LightSampleSolidAnglePdf(RAB_LightSample s){return s.solidAnglePdf;}
bool RAB_GetConservativeVisibility(RAB_Surface surface,RAB_LightSample light){if(!light.shadow)return true;float3 t=ShadowTransmittanceFrame(light.receiverOrigin,light.position,rtPreviousPath);return max(t.r,max(t.g,t.b))>0;}
float RAB_GetMISWeightForNEE(uint index,RAB_LightSample light,float3 direction,float lightPdf,float scatterPdf){return index<uint(counts.x)?1:PtSunLight(index)?PowerHeuristic(lightPdf,light.bsdfPdf):PowerHeuristic(lightPdf*PtLightSelectionPdf(index),light.bsdfPdf);}
#define RTXDI_LoadPTReservoir PtLoadUnfilteredReservoir
#define RTXDI_StorePTReservoir PtStoreRawReservoir
#define RTXDI_CombinePTReservoirs PtCombineRawReservoirs
#include <Rtxdi/PT/Reservoir.hlsli>
#undef RTXDI_LoadPTReservoir
#undef RTXDI_StorePTReservoir
#undef RTXDI_CombinePTReservoirs
#include "PtMotionMetadata.hlsli"
struct RAB_PathTracerUserData{uint invocation;uint2 pixel;uint replaySeed;uint4 currentVertices[8];uint4 selectedVertices[8];uint4 selectedLight;};
RAB_PathTracerUserData RAB_EmptyPathTracerUserData(){return (RAB_PathTracerUserData)0;}
void RAB_PathTracerUserDataSetPathType(inout RAB_PathTracerUserData data,RTXDI_PTPathTraceInvocationType type){data.invocation=uint(type);rtPreviousPath=type==RTXDI_PTPathTraceInvocationType_TemporalInverse||type==RTXDI_PTPathTraceInvocationType_DebugTemporalRetrace;}
void RAB_LastBounceDenoiserCallback(float3 position,RAB_Surface surface,inout RAB_PathTracerUserData data){}
static float4 ptCandidateRcPrevious=0,ptSelectedRcPrevious=0;
void PtRestoreMotionFields(inout RTXDI_PTReservoir reservoir);
bool RTXDI_CombinePTReservoirs(inout RTXDI_PTReservoir target,RTXDI_PTReservoir candidate,float random,float3 targetFunction){bool selected=PtCombineRawReservoirs(target,candidate,random,targetFunction);if(selected)ptSelectedRcPrevious=ptCandidateRcPrevious;return selected;}
void RTXDI_StorePTReservoir(RTXDI_PTReservoir reservoir,RTXDI_ReservoirBufferParameters params,uint2 pixel,uint bufferIndex){PtRestoreMotionFields(reservoir);PtStoreRawReservoir(reservoir,params,pixel,bufferIndex);ptRcPreviousPositions[RTXDI_ReservoirPositionToPointer(params,pixel,bufferIndex)]=ptSelectedRcPrevious;}
// SDK replay can transport these paths without a cached geometric suffix.
// Geometric reconnection still requires explicit endpoint/suffix motion data.
bool PtMotionReplayable(RTXDI_PTReservoir r){return r.rcVertexLength>r.pathLength||(r.rcVertexLength==r.pathLength&&isinf(r.radiance.x));}
RTXDI_PTReservoir RTXDI_LoadPTReservoir(RTXDI_ReservoirBufferParameters params,uint2 pixel,uint bufferIndex){
 RTXDI_PTReservoir r=PtLoadUnfilteredReservoir(params,pixel,bufferIndex);
 ptCandidateRcPrevious=ptRcPreviousPositions[RTXDI_ReservoirPositionToPointer(params,pixel,bufferIndex)];
 if(ptOptions.y>.5&&bufferIndex==(uint(diOptions.z)^1u)&&!PtMotionReplayable(r)){PtRecordedPath path;if(ptCandidateRcPrevious.w<.5||!PtFindRecordedPath(r,true,path))return RTXDI_EmptyPTReservoir();}
 return r;
}
void RAB_ReconnectionDenoiserCallback(RTXDI_PTReservoir reservoir,RAB_Surface surface,inout RAB_PathTracerUserData data){}
#include <Rtxdi/PT/PathTracerContext.hlsli>
#include <Rtxdi/PT/InitialSamplingPathTracerContext.hlsli>
#include <Rtxdi/PT/HybridShiftPathTracerContext.hlsli>
uint4 PtProbeVertex(RAB_Surface surface){RayDesc ray;ray.Origin=OffsetRayOrigin(surface.position,surface.geometry.xyz);ray.Direction=-surface.geometry.xyz;ray.TMin=.000001;ray.TMax=max(.002,length(ray.Origin-surface.position)*4);RAB_RayPayload hit=RAB_TraceSurfaceFrame(ray,1,false);if(hit.surface.objectId!=surface.objectId)return 0;return uint4(hit.surface.objectId,hit.primitive,asuint(hit.barycentrics));}
void PtSelectRecordedPath(inout RAB_PathTracerUserData user,uint4 light){if(user.invocation!=RTXDI_PTPathTraceInvocationType_Initial)return;for(uint i=0;i<8;++i)user.selectedVertices[i]=user.currentVertices[i];user.selectedLight=light;}
void PtFinishRecordedPath(RTXDI_PathTracerContext<RTXDI_InitialSamplingPathTracerContext> ctx,RAB_PathTracerUserData user){PtRecordedPath path=(PtRecordedPath)0;for(uint i=0;i<8;++i)path.vertices[i]=user.selectedVertices[i];path.light=user.selectedLight;path.identity=uint4(user.replaySeed,uint(parameters.z),ctx.GetSelectedPathLength(),ctx.GetSelectedRcVertexLength());ptRecordedPaths[PtRecordedAddress(user.pixel,0)]=path;uint rc=path.identity.w;ptCandidateRcPrevious=rc>=2&&rc<=8&&path.vertices[rc-2].x?float4(PtRecordedPosition(path.vertices[rc-2],false),1):0;}
void PtFinishRecordedPath(RTXDI_PathTracerContext<RTXDI_HybridShiftPathTracerContext> ctx,RAB_PathTracerUserData user){}
RTXDI_BrdfRaySample PtSampleBsdf(RAB_Surface s,inout RTXDI_RandomSamplerState rng,float incidentIor,float transmittedIor){
 RTXDI_BrdfRaySample sample=RTXDI_EmptyBrdfRaySample();ObjectData o=objects[s.objectId-1];uint seed=asuint(RTXDI_GetNextRandom(rng))^0x9e3779b9; // one replay random controls the VNDF pair
 if(o.emissionGlass.w>.5){GlassRaySample glass=SampleGlassRay(s.normal,-s.view,max(o.properties.x,.045),incidentIor,transmittedIor,seed);if(glass.delta)sample.properties.SetDelta();else sample.properties.SetContinuous();sample.properties.SetSpecular();if(!glass.reflection)sample.properties.SetTransmission();sample.outDirection=glass.direction;sample.outPdf=glass.pdf;sample.brdfTimesNoL=glass.weight*glass.pdf;return sample;}

 if(CharacterType(o)==3){float3 weight;sample.properties.SetContinuous();sample.properties.SetSpecular();if(HairSample(o,s.normal,s.tangent,s.view,s.color,s.roughness,seed,sample.outDirection,weight,sample.outPdf)){sample.brdfTimesNoL=weight*sample.outPdf;if(dot(s.normal,sample.outDirection)<0)sample.properties.SetTransmission();}return sample;}
 SetSurfaceLobes(s.objectId,s.tangent);float chance=lerp(.25,1,s.metallic);bool spec=RTXDI_GetNextRandom(rng)<chance;if(spec){sample.properties.SetSpecular();sample.outDirection=reflect(-s.view,SampleBaseGgx(s.normal,s.view,s.roughness,seed));}else{float3 x=normalize(cross(abs(s.normal.z)<.999?float3(0,0,1):float3(0,1,0),s.normal)),y=cross(s.normal,x);float radius=sqrt(RTXDI_GetNextRandom(rng)),phi=6.2831853*RTXDI_GetNextRandom(rng);sample.outDirection=x*radius*cos(phi)+y*radius*sin(phi)+s.normal*sqrt(max(0,1-radius*radius));}
 SetSurfaceLobes(s.objectId,s.tangent);[branch]if(rtLobes.coat>0&&RTXDI_GetNextRandom(rng)<CoatProbability()){sample.properties.SetSpecular();sample.outDirection=reflect(-s.view,SampleVisibleGgx(CoatNormal(s.normal),s.view,rtLobes.coatAlpha,seed));}
 float3 brdf=EvaluateBrdfAo(s.normal,s.view,sample.outDirection,s.color,s.roughness,s.metallic,1-s.occlusionLoss,sample.outPdf);sample.brdfTimesNoL=brdf*max(dot(s.normal,sample.outDirection),0);return sample;
}
template<typename T>void RAB_PathTrace(inout RTXDI_PathTracerContext<T> ctx,inout RTXDI_PathTracerRandomContext random,inout RAB_PathTracerUserData user){
 uint mediumIds[8];float mediumIors[8];float3 absorption[8];uint mediumDepth=0;int spectralChannel=-1;
 while(ctx.GetBounceDepth()<=ctx.GetMaxPathBounce()){
  ctx.BeginPathState();RAB_Surface previous=ctx.GetIntersectionSurface();ObjectData material=objects[previous.objectId-1];bool glass=material.emissionGlass.w>.5,front=previous.geometry.w>0;float incidentIor=mediumDepth?mediumIors[mediumDepth-1]:1,transmittedIor=1;int exitIndex=-1;for(int i=int(mediumDepth)-1;i>=0;--i)if(mediumIds[i]==previous.objectId){exitIndex=i;break;}
  if(glass&&glassOptions.y>0&&spectralChannel<0){spectralChannel=min(int(RTXDI_GetNextRandom(random.replayRandomSamplerState)*3),2);ctx.MultiplyPathThroughput(spectralChannel==0?float3(3,0,0):(spectralChannel==1?float3(0,3,0):float3(0,0,3)));}
  material.properties.z=max(material.properties.z+(spectralChannel>=0?(float(spectralChannel)-1)*glassOptions.y:0),1.0001);
  if(glass){transmittedIor=front?max(material.properties.z,1.0001):(exitIndex>0?mediumIors[exitIndex-1]:1);if(!front&&exitIndex<0)incidentIor=max(material.properties.z,1.0001);}
  RTXDI_BrdfRaySample sample=PtSampleBsdf(previous,random.replayRandomSamplerState,incidentIor,transmittedIor);ctx.SetBrdfRaySample(sample);if(!ctx.ValidContinuationRayBrdfOverPdf())break;ctx.MultiplyPathThroughput(sample.brdfTimesNoL/max(sample.outPdf,1e-12));
  if(glass&&sample.properties.IsTransmission()){if(front&&mediumDepth<8){mediumIds[mediumDepth]=previous.objectId;mediumIors[mediumDepth]=transmittedIor;absorption[mediumDepth]=-log(clamp(previous.color*material.properties.w,.0001,1))/max(material.optical.x,.0001);++mediumDepth;}else if(!front&&exitIndex>=0){for(uint i=uint(exitIndex);i+1<mediumDepth;++i){mediumIds[i]=mediumIds[i+1];mediumIors[i]=mediumIors[i+1];absorption[i]=absorption[i+1];}--mediumDepth;}}
  RayDesc ray;ray.Origin=OffsetRayOrigin(previous.position,dot(sample.outDirection,previous.geometry.xyz)>0?previous.geometry.xyz:-previous.geometry.xyz);ray.Direction=normalize(sample.outDirection);ray.TMin=.00001;ray.TMax=RT_FAR_PLANE;ctx.SetContinuationRay(ray);if(!ctx.AnalyzePathReconnectibilityBeforeTrace())break;
  RAB_RayPayload hit=RAB_TraceSurfaceFrame(ray,1,rtPreviousPath);ctx.SetTraceResult(hit);if(mediumDepth)ctx.MultiplyPathThroughput(exp(-absorption[mediumDepth-1]*hit.distance));
  if(!RAB_IsSurfaceValid(hit.surface)){ctx.RecordPathRadianceMiss(random.initialRandomSamplerState);uint missDepth=ctx.GetBounceDepth();float mis=(sample.properties.IsDelta()||glass||missDepth>2)?1.f:PowerHeuristic(sample.outPdf,SkyPdf(ray.Direction));/* The sun has next-event estimation at every vertex (main pass at the primary, PtSunLight below), so sun-disk hits are MIS weighted at every depth. */if(ctx.RecordEnvironmentMapLightSample(Sky(ray.Direction)*mis+SunMiss(ray.Direction,sample.outPdf,sample.properties.IsDelta()||glass),previous,random.initialRandomSamplerState))PtSelectRecordedPath(user,uint4(3,asuint(ray.Direction)));break;}
  if(user.invocation==RTXDI_PTPathTraceInvocationType_Initial&&ctx.GetBounceDepth()>=1&&ctx.GetBounceDepth()<=8)user.currentVertices[ctx.GetBounceDepth()-1]=uint4(hit.surface.objectId,hit.primitive,asuint(hit.barycentrics));ctx.RecordPathIntersection(hit.surface);if(ctx.IsPathTerminated())break;ObjectData o=objects[hit.surface.objectId-1];
  if(ctx.ShouldSampleEmissiveSurfaces()&&any(o.emissionGlass.rgb>0)){uint emissionDepth=ctx.GetBounceDepth();float emissivePdf=(uint(o.uvMesh.w)&16384)!=0?0:EmissivePdfFrame(hit.surface.objectId-1,hit.primitive,previous.position,hit.surface.position,rtPreviousPath);if(emissionDepth>2)emissivePdf*=lightingOptions.x*o.materialOptions.w*PtLightSelectionPdf(uint(counts.x));float mis=(sample.properties.IsDelta()||glass)?1:PowerHeuristic(sample.outPdf,emissivePdf);if(ctx.GetBounceDepth()==2&&diOptions.x>.5)mis=0;if(ctx.RecordEmissiveLightSample(EmissionAtTriangle(o,hit.primitive,hit.barycentrics)*mis,previous,random.initialRandomSamplerState))PtSelectRecordedPath(user,uint4(2,hit.surface.objectId,hit.primitive,ctx.GetBounceDepth()));}
  // Next-event estimation: k=0 one analytic or mesh light (PtChooseLightAt: analytic lights from the light grid list at the vertex), k=1 the sun (PtSunLight). [loop] keeps one inlined RecordNeeLightSample.
  if(ctx.ShouldSampleNee()&&o.emissionGlass.w<.5){uint count=uint(counts.x+diOptions.w);[loop]for(uint k=count?0u:1u;k<(sunIrradiance.w>.5?2u:1u);++k){bool sun=k==1;uint index=sun?PtSunLightIndex():PtChooseLightAt(RTXDI_GetNextRandom(random.initialRandomSamplerState),hit.surface.position);float selection=sun?1.f:PtLightSelectionPdfAt(index,hit.surface.position);RTXDI_SampledLightData data=RTXDI_SampledLightData_CreateInvalidData();RTXDI_SampledLightData_SetLightData(data,index);RTXDI_SampledLightData_SetUVData(data,float2(RTXDI_GetNextRandom(random.initialRandomSamplerState),RTXDI_GetNextRandom(random.initialRandomSamplerState)));RAB_LightSample light=RAB_SamplePolymorphicLight(RAB_LoadLightInfo(index,rtPreviousPath),hit.surface,RTXDI_SampledLightData_GetUVDataFloat2(data));ApplyEmissionMap(light,index,RTXDI_SampledLightData_GetUVDataFloat2(data));float pdf=RAB_SurfaceEvaluateBrdfPdf(hit.surface,normalize(light.position-hit.surface.position));float lightPdf=light.solidAnglePdf*selection,mis=index<uint(counts.x)?1:PowerHeuristic(lightPdf,pdf);if(ctx.RecordNeeLightSample(data,light.contribution*(mis/selection)*(light.shadow?ShadowTransmittanceFrame(OffsetRayOrigin(hit.surface.position,hit.surface.geometry.xyz),light.position,rtPreviousPath):1),selection,pdf,light,random.initialRandomSamplerState))PtSelectRecordedPath(user,uint4(1,data.lightData,data.uvData,ctx.GetBounceDepth()));}}
  if(ctx.IsPathTerminated())break;ctx.IncreaseBounceDepth();
 }
 PtFinishRecordedPath(ctx,user);
}
#include <Rtxdi/PT/InitialSampling.hlsli>
#include "PtHybridMotion.hlsli"
#define RTXDI_CalculateTemporalResamplingOffset RTXDI_PtTemporalResamplingOffset
float RAB_GetDuplicationMapCount(int2 pixel){return 0;}
#include <Rtxdi/PT/TemporalResampling.hlsli>
#undef RTXDI_CalculateTemporalResamplingOffset
#include <Rtxdi/PT/SpatialResampling.hlsli>


RTXDI_PTReconnectionParameters PtReconnection(){RTXDI_PTReconnectionParameters p=(RTXDI_PTReconnectionParameters)0;p.reconnectionMode=RTXDI_RESTIRPT_RECONNECTION_MODE_FIXED_THRESHOLD;p.roughnessThreshold=.35;p.distanceThreshold=.02;return p;}
// rt.bounces counts lit surfaces after the camera like the main path (bounces=3: primary + 2 indirect vertices, each with
// next-event estimation). RTXDI path length counts the primary as 1 and includes the light vertex, so it is bounces+1;
// passing bounces directly gave ReSTIR PT one indirect bounce fewer than ReSTIR GI and visibly darker shadowed areas.
uint PtMaxPathLength(){return uint(pathOptions.y)+1;}
RTXDI_PTHybridShiftPerFrameParameters PtHybrid(){RTXDI_PTHybridShiftPerFrameParameters p=(RTXDI_PTHybridShiftPerFrameParameters)0;p.maxBounceDepth=PtMaxPathLength();p.maxRcVertexLength=PtMaxPathLength();return p;}
RTXDI_RuntimeParameters PtRuntime(){RTXDI_RuntimeParameters p=(RTXDI_RuntimeParameters)0;p.frameIndex=uint(parameters.z);p.neighborOffsetMask=255;return p;}
RTXDI_PTBufferIndices PtBuffers(){RTXDI_PTBufferIndices p=(RTXDI_PTBufferIndices)0;p.initialPathTracerOutputBufferIndex=2;p.initialPathTracerPreservedBufferIndex=2;p.temporalResamplingInputBufferIndex=uint(diOptions.z)^1;p.temporalResamplingOutputBufferIndex=3;p.spatialResamplingInputBufferIndex=3;p.spatialResamplingOutputBufferIndex=uint(diOptions.z);p.finalShadingInputBufferIndex=uint(diOptions.z);return p;}
[numthreads(8,8,1)]void PtInitialMain(uint3 tid:SV_DispatchThreadID){uint2 pixel=tid.xy;if(any(pixel>=uint2(parameters.xy)))return;RAB_Surface surface=RAB_GetGBufferSurface(pixel,false);RTXDI_PTReservoir sample=RTXDI_EmptyPTReservoir();
 if(RAB_IsSurfaceValid(surface)&&ptOptions.x>.5){RTXDI_PTInitialSamplingParameters p=(RTXDI_PTInitialSamplingParameters)0;p.numInitialSamples=1;p.maxBounceDepth=PtMaxPathLength();p.maxRcVertexLength=p.maxBounceDepth;RTXDI_PTInitialSamplingRuntimeParameters r=(RTXDI_PTInitialSamplingRuntimeParameters)0;r.cameraPos=eye.xyz;r.prevCameraPos=previousEye.xyz;r.prevPrevCameraPos=previousEye.xyz;RAB_PathTracerUserData data=RAB_EmptyPathTracerUserData();data.pixel=pixel;data.replaySeed=RTXDI_InitRandomSampler(pixel,uint(parameters.z),22).seed;data.currentVertices[0]=PtProbeVertex(surface);sample=GenerateInitialSamples(p,r,PtReconnection(),RTXDI_InitializePathTracerRandomContext(pixel,uint(parameters.z),21,22),surface,data);}
 RTXDI_StorePTReservoir(sample,DiBufferParameters(),pixel,2);
}
// History 2 and one spatial sample match ReSTIR GI (RtxdiGiBridge.hlsli): history 8 and two spatial samples spread a lucky
// path over a blotch that boiled under RR while the camera moved (lamp-lit Sponza, 2026-11-10).
[numthreads(8,8,1)]void PtTemporalMain(uint3 tid:SV_DispatchThreadID){uint2 pixel=tid.xy;if(any(pixel>=uint2(parameters.xy)))return;RTXDI_PTReservoir result=RTXDI_LoadPTReservoir(DiBufferParameters(),pixel,2);ptSelectedRcPrevious=ptCandidateRcPrevious;
 if(diOptions.y>.5&&ptOptions.z>.5&&ptOptions.x>.5&&RAB_IsSurfaceValid(RAB_GetGBufferSurface(pixel,false))){RTXDI_PTTemporalResamplingParameters p=(RTXDI_PTTemporalResamplingParameters)0;p.depthThreshold=.02;p.normalThreshold=.95;p.maxHistoryLength=2;p.maxReservoirAge=8;p.enablePermutationSampling=1;p.enableVisibilityBeforeCombine=1;p.enableAgeBasedRejection=1;p.uniformRandomNumber=uint(parameters.z)*747796405u;RTXDI_PTTemporalResamplingRuntimeParameters r=(RTXDI_PTTemporalResamplingRuntimeParameters)0;r.pixelPosition=r.reservoirPosition=pixel;r.motionVector=float3(motionImage[pixel]*parameters.xy,0);r.cameraPos=eye.xyz;r.prevCameraPos=previousEye.xyz;r.prevPrevCameraPos=previousEye.xyz;bool selected=false;RAB_PathTracerUserData data=RAB_EmptyPathTracerUserData();result=RTXDI_PTTemporalResampling(p,r,PtHybrid(),PtReconnection(),PtRuntime(),DiBufferParameters(),RTXDI_InitRandomSampler(pixel,uint(parameters.z),23),PtBuffers(),selected,data);}
 RTXDI_StorePTReservoir(result,DiBufferParameters(),pixel,3);
}
[numthreads(8,8,1)]void PtSpatialMain(uint3 tid:SV_DispatchThreadID){uint2 pixel=tid.xy;if(any(pixel>=uint2(parameters.xy)))return;RTXDI_PTReservoir result=RTXDI_EmptyPTReservoir();
 if(ptOptions.x>.5&&RAB_IsSurfaceValid(RAB_GetGBufferSurface(pixel,false))){RTXDI_PTSpatialResamplingRuntimeParameters r=(RTXDI_PTSpatialResamplingRuntimeParameters)0;r.pixelPosition=r.reservoirPosition=pixel;r.viewportSize=uint2(parameters.xy);r.cameraPos=eye.xyz;r.prevCameraPos=previousEye.xyz;r.prevPrevCameraPos=previousEye.xyz;RTXDI_PTSpatialResamplingParameters p=(RTXDI_PTSpatialResamplingParameters)0;p.numSpatialSamples=1;p.numDisocclusionBoostSamples=4;p.maxTemporalHistory=2;p.samplingRadius=8;p.normalThreshold=.95;p.depthThreshold=.02;bool resampled=false;RAB_PathTracerUserData data=RAB_EmptyPathTracerUserData();result=RTXDI_PTSpatialResampling(r,p,PtHybrid(),PtReconnection(),DiBufferParameters(),PtBuffers(),PtRuntime(),RTXDI_InitRandomSampler(pixel,uint(parameters.z),24),resampled,data);}
 RTXDI_StorePTReservoir(result,DiBufferParameters(),pixel,uint(diOptions.z));
}
[numthreads(8,8,1)]void PtFinalMain(uint3 tid:SV_DispatchThreadID){uint2 pixel=tid.xy;if(any(pixel>=uint2(parameters.xy))||ptOptions.x<.5)return;RAB_Surface surface=RAB_GetGBufferSurface(pixel,false);if(!RAB_IsSurfaceValid(surface))return;
 RTXDI_PTReservoir reservoir=RTXDI_LoadPTReservoir(DiBufferParameters(),pixel,uint(diOptions.z));RTXDI_RandomSamplerState rng=RTXDI_InitRandomSampler(pixel,uint(parameters.z),25);if((pathOptions.w>.5||nrdOptions.x>.5)&&RTXDI_GetNextRandom(rng)<.5)reservoir=RTXDI_LoadPTReservoir(DiBufferParameters(),pixel,2);
 float3 indirect=reservoir.weightSum*reservoir.targetFunction;if(!all(isfinite(indirect)))indirect=0;indirect=max(indirect,0);float3 diffuseFraction=0;float hitDistance=0;
 if(any(indirect>0)){float3 direction;if(reservoir.rcVertexLength==2)direction=normalize(reservoir.translatedWorldPosition-surface.position);else{RTXDI_RandomSamplerState replay;replay.seed=reservoir.randomSeed;replay.index=reservoir.randomIndex;direction=PtSampleBsdf(surface,replay,1,1).outDirection;}float pdf;SetSurfaceLobes(surface.objectId,surface.tangent);float3 brdf=EvaluateBrdfAo(surface.normal,surface.view,direction,surface.color,surface.roughness,surface.metallic,1-surface.occlusionLoss,pdf);diffuseFraction=DiffuseBrdf(surface.normal,surface.view,direction,surface.color,surface.metallic)/max(brdf,1e-12);hitDistance=length(reservoir.translatedWorldPosition-surface.position);}
 float3 diffuse=nrdDiffuse[pixel].rgb+diffuseFraction*indirect,specular=nrdSpecular[pixel].rgb+(1-diffuseFraction)*indirect,color=radianceImage[pixel].rgb+indirect;
 RayDesc cameraRay;cameraRay.Origin=eye.xyz;cameraRay.Direction=normalize(surface.position-eye.xyz);cameraRay.TMin=.00001;cameraRay.TMax=RT_FAR_PLANE;uint fogSeed=uint(pixel.x*1973+pixel.y*9277+uint(parameters.z)*26699+911);color=CameraFog(color,cameraRay,surface.depth,fogSeed);
 if(nrdOptions.x>.5){float transmission=exp(-fogOptions.x*max(surface.depth-fogOptions.y,0));diffuse*=transmission;specular*=transmission;nrdDiffuse[pixel]=RELAX_FrontEnd_PackRadianceAndHitDist(diffuse/max(rrDiffuseAlbedo[pixel].rgb,1e-4),hitDistance,true);nrdSpecular[pixel]=RELAX_FrontEnd_PackRadianceAndHitDist(specular/max(rrSpecularAlbedo[pixel].rgb,1e-4),hitDistance,true);nrdResidual[pixel]=float4(VolumeResidual(pixel,color-diffuse-specular),1);}
 rrSpecularDistance[pixel]=hitDistance;color=min(color,10000);float3 accumulated=parameters.w>0?lerp(color,accumulation[pixel].rgb,parameters.w):color;accumulation[pixel]=float4(accumulated,1);radianceImage[pixel]=float4(accumulated,1);if(frameJitter.z<.5)outputImage[pixel]=float4(Srgb(Filmic(accumulated*SceneExposure())),1);
}




