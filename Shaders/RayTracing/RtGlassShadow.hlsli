// Colored straight-line glass shadows. Absorption integrates segment lengths; shadow rays do not bend.
// Fast path first: the full walk below reconstructs every surface it crosses
// (vertices, normals, four material maps). One first-hit query that skips glass
// returns 0 for an opaque blocker and 1 for a path without glass, so only rays
// that really cross glass pay for the transmittance walk (was ~3.4 ms at 4K).
float GlassShadowPrepass(float3 origin,float3 target,bool previous,out bool crossesGlass){
 crossesGlass=false;float3 delta=target-origin;float distance=length(delta);
 RayDesc ray;ray.Origin=origin;ray.Direction=delta/max(distance,.001);ray.TMin=.00001;ray.TMax=max(distance-max(.00001,distance*.000001),.00001);
 RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;if(previous)q.TraceRayInline(previousScene,RAY_FLAG_NONE,2,ray);else q.TraceRayInline(scene,RAY_FLAG_NONE,2,ray);
 while(q.Proceed())if(q.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE){uint id=q.CandidateInstanceID();if(objects[id].emissionGlass.w>.5)crossesGlass=true;else if(AcceptAlphaLod(id,q.CandidatePrimitiveIndex()+q.CandidateGeometryIndex(),q.CandidateTriangleBarycentrics(),SHADOW_ALPHA_LOD))q.CommitNonOpaqueTriangleHit();}
 return q.CommittedStatus()==COMMITTED_NOTHING?1:0;
}
float3 ShadowTransmittanceFrame(float3 origin,float3 target,bool previous){if(glassOptions.x<.5)return previous?PreviousVisibility(origin,target,false):OpaqueVisibility(origin,target);float3 delta=target-origin;float distance=length(delta);if(distance<=1e-6)return 1;
 {bool crossesGlass;if(GlassShadowPrepass(origin,target,previous,crossesGlass)<.5)return 0;if(!crossesGlass)return 1;}RayDesc ray;ray.Origin=origin;ray.Direction=delta/distance;ray.TMin=.00001;float remaining=distance,transmission=1;float3 throughput=1;uint ids[8];float iors[8];float3 absorption[8];uint depth=0;
 for(uint boundary=0;boundary<32;++boundary){ray.TMax=max(remaining-max(.00001,remaining*.000001),.00001);RAB_RayPayload hit=RAB_TraceSurfaceFrame(ray,2,previous);float segment=RAB_IsSurfaceValid(hit.surface)?hit.distance:remaining;if(depth)throughput*=exp(-absorption[depth-1]*segment);if(!RAB_IsSurfaceValid(hit.surface)||hit.distance>=ray.TMax)return throughput;ObjectData o=objects[hit.surface.objectId-1];if(o.emissionGlass.w<.5)return 0;bool front=hit.surface.geometry.w>0;int exitIndex=-1;for(int i=int(depth)-1;i>=0;--i)if(ids[i]==hit.surface.objectId){exitIndex=i;break;}float ni=depth?iors[depth-1]:1,nt=front?max(o.properties.z,1.0001):(exitIndex>=0&&exitIndex<int(depth)-1?ni:(exitIndex>0?iors[exitIndex-1]:1));float3 extinction=-log(clamp(hit.surface.color*o.properties.w,.0001,1))/max(o.optical.x,.0001);if(!front&&!depth){ni=max(o.properties.z,1.0001);throughput*=exp(-extinction*segment);}throughput*=1-DielectricFresnel(saturate(dot(hit.surface.normal,-ray.Direction)),ni,nt);if(max(throughput.r,max(throughput.g,throughput.b))<1e-5)return 0;if(front&&depth<8){ids[depth]=hit.surface.objectId;iors[depth]=nt;absorption[depth]=extinction;++depth;}else if(!front){for(int i=int(depth)-1;i>=0;--i)if(ids[i]==hit.surface.objectId){for(uint j=uint(i);j+1<depth;++j){ids[j]=ids[j+1];iors[j]=iors[j+1];absorption[j]=absorption[j+1];}--depth;break;}}remaining-=segment;ray.Origin=OffsetRayOrigin(hit.surface.position,-hit.surface.geometry.xyz);if(remaining<=.00001)return throughput;
 }return 0;
}

// Current-frame shadows also pass through NVIDIA Flow smoke (RtFluid.hlsli).
// Rays toward the sun (20 km samples) also pass under the volumetric cloud layer (RtCinema.hlsli).
float3 ShadowTransmittance(float3 origin,float3 target){float3 v=ShadowTransmittanceFrame(origin,target,false);[branch]if(any(v>0)){v*=FluidShadow(origin,target);[branch]if(CloudsOn()&&dot(target-origin,target-origin)>1e8)v*=CloudShadow(origin);}return v;}
