#ifndef E999_PT_HYBRID_MOTION
#define E999_PT_HYBRID_MOTION
#include "PtSuffixTransport.hlsli"
#define RTXDI_ComputeHybridShift PtComputeHybridShiftRaw
#include <Rtxdi/PT/HybridShift.hlsli>
#undef RTXDI_ComputeHybridShift
static bool ptInverseRestorePending=false;
static RTXDI_PTReservoir ptInverseRestore;
void PtRestoreMotionFields(inout RTXDI_PTReservoir reservoir){if(ptInverseRestorePending&&reservoir.randomSeed==ptInverseRestore.randomSeed&&reservoir.randomIndex==ptInverseRestore.randomIndex&&reservoir.pathLength==ptInverseRestore.pathLength){reservoir.translatedWorldPosition=ptInverseRestore.translatedWorldPosition;reservoir.worldNormal=ptInverseRestore.worldNormal;reservoir.radiance=ptInverseRestore.radiance;reservoir.rcWiPdf=ptInverseRestore.rcWiPdf;reservoir.partialJacobian=ptInverseRestore.partialJacobian;ptInverseRestorePending=false;}}
void RTXDI_ComputeHybridShift(inout RAB_Surface surface, inout RTXDI_PTReservoir reservoir,RTXDI_PTHybridShiftPerFrameParameters frame,RTXDI_PTHybridShiftRuntimeParameters runtime,RTXDI_PTReconnectionParameters reconnect,inout float3 targetFunction,inout float jacobian,inout RAB_PathTracerUserData user){
 PtRestoreMotionFields(reservoir);
 bool inverse=user.invocation==RTXDI_PTPathTraceInvocationType_TemporalInverse||user.invocation==RTXDI_PTPathTraceInvocationType_SpatialInverse;
 bool temporalForward=user.invocation==RTXDI_PTPathTraceInvocationType_Temporal;
 bool temporalInverse=user.invocation==RTXDI_PTPathTraceInvocationType_TemporalInverse;
 bool sourcePrevious=temporalForward,destinationPrevious=temporalInverse;
 /* The SDK reconnection (stored suffix radiance) is exact when the suffix geometry did not move. The suffix transport below
    re-evaluates the suffix and is only for paths that touch geometry moved this frame: running it on static scenes made
    ReSTIR PT 13..21% darker than plain path tracing (Sponza HDR mean 0.80e-3..0.875e-3 against 1.009e-3; 1.03e-3 with this). */
 PtRecordedPath path;float4 sourceReceiver=inverse?ptSelectedRcPrevious:ptCandidateRcPrevious;bool raw=PtMotionReplayable(reservoir)||ptOptions.y<.5;
 if(!raw){if(sourceReceiver.w<.5||!PtFindRecordedPath(reservoir,false,path)||reservoir.rcVertexLength<2||reservoir.rcVertexLength>8){targetFunction=0;jacobian=0;return;}
  raw=true;[loop]for(uint i=reservoir.rcVertexLength-1;i<8;++i){uint4 v=path.vertices[i];if(v.x==0)break;if(length(PtRecordedPosition(v,true)-PtRecordedPosition(v,false))>1e-5){raw=false;break;}}}
 if(raw){PtComputeHybridShiftRaw(surface,reservoir,frame,runtime,reconnect,targetFunction,jacobian,user);ptCandidateRcPrevious=float4(surface.position,1);return;}
 uint4 endpoint=path.vertices[reservoir.rcVertexLength-1];if(endpoint.x==0){targetFunction=0;jacobian=0;return;}
 RTXDI_PTReservoir original=reservoir;float3 oldPosition=PtRecordedPosition(endpoint,sourcePrevious);if(length(oldPosition-original.translatedWorldPosition)>.005){targetFunction=0;jacobian=0;return;}
 PtSuffixEvaluation oldSuffix=PtEvaluateSuffix(path,original,sourceReceiver.xyz,sourcePrevious);if(!oldSuffix.valid){targetFunction=0;jacobian=0;return;}
 float3 destination=PtRecordedPosition(endpoint,destinationPrevious),normal=PtRecordedGeometricNormal(endpoint,destinationPrevious);if(dot(original.worldNormal,PtRecordedGeometricNormal(endpoint,sourcePrevious))<0)normal=-normal;
 RAB_Surface endpointSurface=PtRecordedSurface(endpoint,destination+normal*.0005,destinationPrevious);if(!RAB_IsSurfaceValid(endpointSurface)){targetFunction=0;jacobian=0;return;}
 reservoir.translatedWorldPosition=destination;reservoir.worldNormal=endpointSurface.normal;
 PtComputeHybridShiftRaw(surface,reservoir,frame,runtime,reconnect,targetFunction,jacobian,user);
 PtSuffixEvaluation newSuffix=PtEvaluateSuffix(path,reservoir,surface.position,destinationPrevious);
 float3 oldDelta=oldPosition-sourceReceiver.xyz,newDelta=destination-surface.position;float oldDistanceSquared=dot(oldDelta,oldDelta),newDistanceSquared=dot(newDelta,newDelta);
 float oldGeometry=oldDistanceSquared>1e-10?abs(dot(PtRecordedGeometricNormal(endpoint,sourcePrevious),oldDelta*rsqrt(oldDistanceSquared)))/oldDistanceSquared:0;
 float newGeometry=newDistanceSquared>1e-10?abs(dot(PtRecordedGeometricNormal(endpoint,destinationPrevious),newDelta*rsqrt(newDistanceSquared)))/newDistanceSquared:0;
 float areaRatio=PtRecordedArea(endpoint,destinationPrevious)/max(PtRecordedArea(endpoint,sourcePrevious),1e-20);
 float transport=exp2(newSuffix.logMeasure-oldSuffix.logMeasure)*areaRatio*newGeometry/max(oldGeometry,1e-20);
 if(!newSuffix.valid||!isfinite(transport)||transport<.0001||transport>10000||jacobian<=0){targetFunction=0;jacobian=0;reservoir=original;return;}
 jacobian=transport;reservoir.radiance=newSuffix.radiance;reservoir.rcWiPdf=newSuffix.rcPdf;
 if(inverse){ptInverseRestore=original;ptInverseRestorePending=true;}else ptCandidateRcPrevious=float4(surface.position,temporalForward&&length(destination-oldPosition)>.00001?2:sourceReceiver.w);
}
#endif
