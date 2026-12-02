#ifndef E999_PT_SUFFIX_TRANSPORT
#define E999_PT_SUFFIX_TRANSPORT
struct PtSuffixEvaluation {float3 radiance;float logMeasure;float rcPdf;bool valid;};
RAB_Surface PtRecordedSurface(uint4 vertex,float3 from,bool previous){
 RAB_Surface empty=RAB_EmptySurface();if(vertex.x==0)return empty;float3 position=PtRecordedPosition(vertex,previous),delta=position-from;float distance=length(delta);if(distance<1e-5)return empty;RayDesc ray;ray.Direction=delta/distance;ray.Origin=from+ray.Direction*.00005;ray.TMin=.000001;ray.TMax=distance+.001;RAB_RayPayload hit=RAB_TraceSurfaceFrame(ray,1,previous);
 if(hit.surface.objectId!=vertex.x||hit.primitive!=vertex.y||length(hit.surface.position-position)>.001)return empty;
 hit.surface.position=position;hit.surface.view=-ray.Direction;return hit.surface;
}
PtSuffixEvaluation PtEvaluateSuffix(PtRecordedPath path,RTXDI_PTReservoir reservoir,float3 receiver,bool previous){
 PtSuffixEvaluation result=(PtSuffixEvaluation)0;uint rc=reservoir.rcVertexLength;if(rc<2||rc>8||path.light.x<1||path.light.x>3)return result;uint first=rc-1,last=path.light.x==1?path.light.w-1:path.light.x==2?path.light.w-1:reservoir.pathLength-2;if(last>=8||first>last)return result;
 float3 throughput=1,from=receiver;float previousPdf=1;result.rcPdf=1;
 for(uint vertexIndex=first;vertexIndex<=last;++vertexIndex){uint4 vertex=path.vertices[vertexIndex];RAB_Surface surface=PtRecordedSurface(vertex,from,previous);if(!RAB_IsSurfaceValid(surface))return result;ObjectData object=objects[vertex.x-1];if(object.emissionGlass.w>.5||CharacterType(object)==3)return result;
  if(vertexIndex==last&&path.light.x==1){RTXDI_SampledLightData data;data.lightData=path.light.y;data.uvData=path.light.z;uint index=RTXDI_SampledLightData_GetLightIndex(data),count=uint(counts.x+diOptions.w);bool sun=PtSunLight(index);if(!sun&&(index>=count||count==0))return result;RAB_LightSample light=RAB_SamplePolymorphicLight(RAB_LoadLightInfo(index,previous),surface,RTXDI_SampledLightData_GetUVDataFloat2(data));ApplyEmissionMap(light,index,RTXDI_SampledLightData_GetUVDataFloat2(data));float pdf=RAB_SurfaceEvaluateBrdfPdf(surface,normalize(light.position-surface.position));float selection=sun?1:PtLightSelectionPdfAt(index,surface.position),lightPdf=light.solidAnglePdf*selection;float mis=index<uint(counts.x)?1:PowerHeuristic(lightPdf,pdf);result.radiance=throughput*light.contribution*(mis/selection)*(light.shadow?ShadowTransmittanceFrame(OffsetRayOrigin(surface.position,surface.geometry.xyz),light.position,previous):1);result.valid=all(isfinite(result.radiance));return result;}
  if(vertexIndex==last&&path.light.x==2){float lightPdf=(uint(object.uvMesh.w)&16384)!=0?0:EmissivePdfFrame(vertex.x-1,vertex.y,from,surface.position,previous);if(path.light.w>2)lightPdf*=lightingOptions.x*object.materialOptions.w*PtLightSelectionPdf(uint(counts.x));float mis=PowerHeuristic(previousPdf,lightPdf);if(path.light.w==2&&diOptions.x>.5)mis=0;result.radiance=throughput*EmissionAtTriangle(object,vertex.y,asfloat(vertex.zw))*mis;result.valid=all(isfinite(result.radiance));return result;}
  bool environment=vertexIndex==last&&path.light.x==3;float3 direction;float geometryMeasure=1;
  if(environment){direction=normalize(asfloat(path.light.yzw));RayDesc ray;ray.Origin=OffsetRayOrigin(surface.position,surface.geometry.xyz);ray.Direction=direction;ray.TMin=.00001;ray.TMax=RT_FAR_PLANE;if(RAB_IsSurfaceValid(RAB_TraceSurfaceFrame(ray,1,previous).surface))return result;}
  else {uint4 next=path.vertices[vertexIndex+1];if(next.x==0)return result;float3 nextPosition=PtRecordedPosition(next,previous),delta=nextPosition-surface.position;float distanceSquared=dot(delta,delta);if(distanceSquared<1e-10)return result;direction=delta*rsqrt(distanceSquared);RAB_Surface nextSurface=PtRecordedSurface(next,surface.position,previous);if(!RAB_IsSurfaceValid(nextSurface))return result;geometryMeasure=abs(dot(nextSurface.geometry.xyz,-direction))*PtRecordedArea(next,previous)/distanceSquared;}
  float pdf;SetSurfaceLobes(surface.objectId,surface.tangent);float3 brdf=EvaluateBrdfAo(surface.normal,surface.view,direction,surface.color,surface.roughness,surface.metallic,1-surface.occlusionLoss,pdf);if(pdf<=1e-12||geometryMeasure<=1e-20)return result;throughput*=brdf*max(dot(surface.normal,direction),0)/pdf;result.logMeasure+=log2(pdf*geometryMeasure);if(vertexIndex==first)result.rcPdf=pdf;previousPdf=pdf;
  if(environment){float mis=reservoir.pathLength>2?1:PowerHeuristic(pdf,SkyPdf(direction));result.radiance=throughput*(Sky(direction)*mis+SunMiss(direction,pdf,false));result.valid=all(isfinite(result.radiance));return result;}
  from=surface.position;
 }
 return result;
}
#endif
