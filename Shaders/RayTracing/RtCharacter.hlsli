// Engine bridge to the unmodified RTX Character Rendering 1.4.1 material library.
#include "../../out/deps/RTXCR-Material-Library-eb184f96/shaders/include/rtxcr/HairFarFieldBCSDF.hlsli"
#include "../../out/deps/RTXCR-Material-Library-eb184f96/shaders/include/rtxcr/SubsurfaceScattering.hlsli"

uint CharacterType(ObjectData o){return lightingOptions.z>.5?(uint(o.uvMesh.w)>>4)&15:0;}
float3 CharacterTangent(float3 n,float3 p0,float3 p1,float3 p2,float2 uv0,float2 uv1,float2 uv2){
 float2 a=uv1-uv0,b=uv2-uv0;float d=a.x*b.y-a.y*b.x;
 float3 t=abs(d)>1e-8?((p2-p0)*a.x-(p1-p0)*b.x)/d:float3(0,1,0);
 t-=n*dot(t,n);if(dot(t,t)<1e-10)t=cross(abs(n.z)<.9?float3(0,0,1):float3(0,1,0),n);return normalize(t);
}
RTXCR_HairMaterialInteractionBcsdf HairMaterial(ObjectData o,float3 color,float roughness){
 RTXCR_HairMaterialData m=(RTXCR_HairMaterialData)0;m.baseColor=clamp(color,.001,1);m.longitudinalRoughness=roughness;m.azimuthalRoughness=roughness;
 m.ior=1.55;m.eta=1/m.ior;m.fresnelApproximation=1;m.absorptionModel=RTXCR_HairAbsorptionModel_Color;m.cuticleAngleInDegrees=3;
 return RTXCR_CreateHairMaterialInteractionBcsdf(m,0,0,clamp(roughness*(1-.65*saturate(o.optical.w)),.04,1));
}
RTXCR_HairInteractionSurface HairSurface(float3 n,float3 t,float3 v){
 RTXCR_HairInteractionSurface s;s.incidentRayDirection=v;s.shadingNormal=n;s.tangent=t;return s;
}
float3 HairEvaluate(ObjectData o,float3 n,float3 t,float3 v,float3 l,float3 color,float roughness,out float pdf){
 float3 spec,diff;RTXCR_HairFarFieldBcsdfEval(HairSurface(n,t,v),HairMaterial(o,color,roughness),l,v,spec,diff,pdf);return max(spec+diff,0);
}
bool HairSample(ObjectData o,float3 n,float3 t,float3 v,float3 color,float roughness,inout uint seed,out float3 direction,out float3 weight,out float pdf){
 float3 randoms[2]={float3(Random(seed),Random(seed),Random(seed)),float3(Random(seed),Random(seed),0)};float3 spec,diff;
 bool valid=RTXCR_SampleFarFieldBcsdf(HairSurface(n,t,v),HairMaterial(o,color,roughness),v,2*Random(seed)-1,randoms,direction,spec,diff,pdf);
 weight=max(spec+diff,0)/max(pdf,1e-12);return valid&&all(isfinite(weight))&&all(isfinite(direction));
}
float3 CharacterDirect(ObjectData o,float3 p,float3 n,float3 t,float3 v,float3 color,float roughness,inout uint seed,bool continuation){
 float3 result=0;const LightList lightList=LightListAt(p);const uint lightLoops=LightLoopCount(lightList);for(uint k=0;k<lightLoops;++k){float lightWeight;uint i=LightLoopIndex(k,lightList,p,seed,lightWeight);if(lightWeight<=0)continue;LightData light=lights[i];float3 delta=light.positionRange.xyz-p;float d=length(delta);if(d<.001||d>=light.positionRange.w)continue;
 float3 l=delta/d;float cone=light.options.x>.5?smoothstep(light.options.y,light.directionInner.w,dot(-l,light.directionInner.xyz)):1;
 float fade=saturate(1-pow(d/light.positionRange.w,4)),pdf;float3 f=HairEvaluate(o,n,t,v,l,color,roughness,pdf);
 result+=lightWeight*f*light.colorIntensity.rgb*light.colorIntensity.w*(fade*fade/max(d*d,.04))*cone*(light.options.z>.5?ShadowTransmittance(OffsetRayOrigin(p,dot(l,n)>0?n:-n),light.positionRange.xyz):1);
 }
 float pdf;[loop]for(uint k=SkyLightFirst();k<2;++k){float3 l,skyRadiance;float skyPdf,skyDistance;SkyLightSample(k,seed,l,skyRadiance,skyPdf,skyDistance);float3 f=HairEvaluate(o,n,t,v,l,color,roughness,pdf);result+=f*skyRadiance*((continuation?PowerHeuristic(skyPdf,pdf):1)/skyPdf)*ShadowTransmittance(OffsetRayOrigin(p,dot(l,n)>0?n:-n),p+l*skyDistance);}
 uint count=uint(lightingOptions.x);if(count){uint id=emissiveObjects[min(uint(Random(seed)*count),count-1)];ObjectData emitter=objects[id];uint mesh=uint(emitter.uvMesh.z),tri=min(uint(Random(seed)*emitter.materialOptions.w),uint(emitter.materialOptions.w)-1),index=tri*3;float u=sqrt(Random(seed)),w=Random(seed);float3 bary=float3(1-u,u*(1-w),u*w);if(AcceptAlpha(id,tri,bary.yz)){
 float3 target=mul(float4(VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][index])*bary.x+VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][index+1])*bary.y+VertexPosition(mesh,indices[NonUniformResourceIndex(mesh)][index+2])*bary.z,1),emitter.world).xyz;
 float3 delta=target-p;if(dot(delta,delta)>1e-8){float lightPdf=EmissivePdf(id,tri,p,target);float3 value=HairEvaluate(o,n,t,v,normalize(delta),color,roughness,pdf);if(lightPdf>0)result+=value*EmissionAtTriangle(emitter,tri,bary.yz)*((continuation?PowerHeuristic(lightPdf,pdf):1)/lightPdf)*ShadowTransmittance(OffsetRayOrigin(p,dot(delta,n)>0?n:-n),target);}}
 }return result;
}
// Burley disk sampling is projected back onto the same closed skin mesh.
// This is a direct-light diffusion estimator; it is not a volumetric random walk.
float3 SkinDiffusion(ObjectData o,uint id,float3 p,float3 n,float3 t,float3 color,inout uint seed){
 RTXCR_SubsurfaceMaterialData m;m.transmissionColor=clamp(color,.01,.95);m.scatteringColor=float3(1,.45,.25);m.g=0;m.scale=max(o.optical.y,.01)*3;
 float radius=.12;RTXCR_SubsurfaceSample s;RTXCR_EvalBurleyDiffusionProfile(m,RTXCR_CreateSubsurfaceInteraction(p,n,t,cross(n,t)),radius,false,float2(Random(seed),Random(seed)),s);
 RayDesc ray;ray.Origin=s.samplePosition;ray.Direction=-n;ray.TMin=.00001;ray.TMax=2*radius;
 RAB_RayPayload hit=RAB_TraceSurface(ray,1);if(hit.surface.objectId!=id+1)return 0;
 float3 result=0;const LightList lightList=LightListAt(hit.surface.position);const uint lightLoops=LightLoopCount(lightList);for(uint k=0;k<lightLoops;++k){float lightWeight;uint i=LightLoopIndex(k,lightList,hit.surface.position,seed,lightWeight);if(lightWeight<=0)continue;LightData light=lights[i];float3 delta=light.positionRange.xyz-hit.surface.position;float d=length(delta);if(d<.001||d>=light.positionRange.w)continue;float3 l=delta/d;float cosine=max(dot(hit.surface.normal,l),0);
 float cone=light.options.x>.5?smoothstep(light.options.y,light.directionInner.w,dot(-l,light.directionInner.xyz)):1;float fade=saturate(1-pow(d/light.positionRange.w,4));
 float3 incident=light.colorIntensity.rgb*light.colorIntensity.w*(fade*fade/max(d*d,.04))*cone*(light.options.z>.5?ShadowTransmittance(OffsetRayOrigin(hit.surface.position,hit.surface.geometry.xyz),light.positionRange.xyz):1);
 result+=lightWeight*RTXCR_EvalBssrdf(s,incident,cosine);
 }return all(isfinite(result))?max(result,0):0;
}
