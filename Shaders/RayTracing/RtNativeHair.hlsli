#ifndef E999_NATIVE_HAIR_SURFACE
#define E999_NATIVE_HAIR_SURFACE
// Native LSS is intersected by hardware. Surface attributes are reconstructed
// from the same GPU endpoint buffer used for the BLAS, avoiding vendor query
// getter instrumentation that does not preserve attributes under GPU validation.
float LssSurfaceParameter(float3 hit,float4 a,float4 b){
 float3 axis=b.xyz-a.xyz;float lengthAxis=length(axis),dr=b.w-a.w;
 if(lengthAxis<=abs(dr)+1e-8)return dr>0?1:0;
 axis/=lengthAxis;float x=dot(hit-a.xyz,axis),y=length(hit-a.xyz-axis*x),slope=dr/lengthAxis;
 return saturate((x+slope*y/sqrt(max(1-slope*slope,1e-8)))/lengthAxis);
}
float3 LssTransportDirection(float3 direction,float3 currentAxis,float3 previousAxis){
 float cosine=clamp(dot(currentAxis,previousAxis),-1,1);float3 axis=cross(currentAxis,previousAxis);
 if(cosine>-.9999)return direction+cross(axis,direction)+cross(axis,cross(axis,direction))/max(1+cosine,1e-5);
 float3 perpendicular=normalize(cross(abs(currentAxis.z)<.9?float3(0,0,1):float3(0,1,0),currentAxis));return 2*perpendicular*dot(perpendicular,direction)-direction;
}
struct NativeHairSurface {float3 normal;float3 previousPosition;float3 p0,p1,p2;float2 uv;float parameter;};
NativeHairSurface NativeHairHit(ObjectData object,uint mesh,uint primitive,float3 localHit,bool previous){
 uint i0=primitive*2,i1=i0+1;float3 a=previous?VertexPreviousPosition(mesh,i0):VertexPosition(mesh,i0),b=previous?VertexPreviousPosition(mesh,i1):VertexPosition(mesh,i1);
 float r0=VertexUv(mesh,i0).y,r1=VertexUv(mesh,i1).y;float u=LssSurfaceParameter(localHit,float4(a,r0),float4(b,r1));
 float3 axis=normalize(b-a),center=lerp(a,b,u),normal=normalize(localHit-center);
 float3 basis=normalize(cross(abs(axis.z)<.9?float3(0,0,1):float3(0,1,0),axis)),crossBasis=cross(axis,basis);
 NativeHairSurface result;result.parameter=u;result.uv=float2(u,atan2(dot(normal,crossBasis),dot(normal,basis))/6.2831853+.5)*object.uvMesh.xy;
 result.normal=previous?PreviousWorldNormal(normal,object):normalize(mul(normal,(float3x3)object.normalMatrix));
 float3 oldA=VertexPreviousPosition(mesh,i0),oldB=VertexPreviousPosition(mesh,i1),oldAxis=normalize(oldB-oldA);float3 oldNormal=LssTransportDirection(normal,axis,oldAxis);
 result.previousPosition=mul(float4(lerp(oldA,oldB,u)+oldNormal*lerp(r0,r1,u),1),object.previousWorld).xyz;
 result.p0=mul(float4(a,1),previous?object.previousWorld:object.world).xyz;result.p1=mul(float4(b,1),previous?object.previousWorld:object.world).xyz;
 float3 side=cross(result.normal,normalize(result.p1-result.p0));if(dot(side,side)<1e-10)side=normalize(mul(basis,(float3x3)(previous?object.previousWorld:object.world)));else side=normalize(side);
 result.p2=result.p0+side*max(2*max(r0,r1),1e-5);
 return result;
}
#endif
