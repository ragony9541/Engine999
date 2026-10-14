#ifndef E999_PT_MOTION_METADATA
#define E999_PT_MOTION_METADATA
#include "PtMotionKey.hlsli"
struct PtRecordedPath {
 uint4 vertices[8]; // object ID, primitive ID, two full precision barycentrics
 uint4 light;       // event type, packed light data, packed UV, selected depth
 uint4 identity;    // replay seed, original frame, path length, RC length
};
RWStructuredBuffer<PtRecordedPath> ptRecordedPaths : register(u33);
RWStructuredBuffer<float4> ptRcPreviousPositions : register(u34);
uint PtMotionRing(){return uint(ptOptions.w)/16;}
uint PtMotionRingSlot(){return uint(ptOptions.w)%16;}
uint PtRecordedAddress(uint2 pixel,uint age){uint ring=PtMotionRing();uint slot=(PtMotionRingSlot()+ring-age%ring)%ring;return slot*uint(parameters.x*parameters.y)+pixel.y*uint(parameters.x)+pixel.x;}
float3 PtRecordedPosition(uint4 vertex,bool previous){
 ObjectData object=objects[vertex.x-1];uint mesh=uint(object.uvMesh.z);uint triangleOffset=vertex.y*3;
 uint i0=indices[NonUniformResourceIndex(mesh)][triangleOffset],i1=indices[NonUniformResourceIndex(mesh)][triangleOffset+1],i2=indices[NonUniformResourceIndex(mesh)][triangleOffset+2];float2 uv=asfloat(vertex.zw);float3 bary=float3(1-uv.x-uv.y,uv);
 float3 position=previous?VertexPreviousPosition(mesh,i0)*bary.x+VertexPreviousPosition(mesh,i1)*bary.y+VertexPreviousPosition(mesh,i2)*bary.z:VertexPosition(mesh,i0)*bary.x+VertexPosition(mesh,i1)*bary.y+VertexPosition(mesh,i2)*bary.z;
 return mul(float4(position,1),previous?object.previousWorld:object.world).xyz;
}
float PtRecordedArea(uint4 vertex,bool previous){
 ObjectData object=objects[vertex.x-1];uint mesh=uint(object.uvMesh.z);uint triangleOffset=vertex.y*3;uint i0=indices[NonUniformResourceIndex(mesh)][triangleOffset],i1=indices[NonUniformResourceIndex(mesh)][triangleOffset+1],i2=indices[NonUniformResourceIndex(mesh)][triangleOffset+2];
 float3 p0=previous?VertexPreviousPosition(mesh,i0):VertexPosition(mesh,i0),p1=previous?VertexPreviousPosition(mesh,i1):VertexPosition(mesh,i1),p2=previous?VertexPreviousPosition(mesh,i2):VertexPosition(mesh,i2);float4x4 world=previous?object.previousWorld:object.world;p0=mul(float4(p0,1),world).xyz;p1=mul(float4(p1,1),world).xyz;p2=mul(float4(p2,1),world).xyz;return .5*length(cross(p1-p0,p2-p0));
}
float3 PtRecordedGeometricNormal(uint4 vertex,bool previous){ObjectData object=objects[vertex.x-1];uint mesh=uint(object.uvMesh.z),offset=vertex.y*3;uint i0=indices[NonUniformResourceIndex(mesh)][offset],i1=indices[NonUniformResourceIndex(mesh)][offset+1],i2=indices[NonUniformResourceIndex(mesh)][offset+2];float3 p0=previous?VertexPreviousPosition(mesh,i0):VertexPosition(mesh,i0),p1=previous?VertexPreviousPosition(mesh,i1):VertexPosition(mesh,i1),p2=previous?VertexPreviousPosition(mesh,i2):VertexPosition(mesh,i2);float4x4 world=previous?object.previousWorld:object.world;return normalize(cross(mul(float4(p1-p0,0),world).xyz,mul(float4(p2-p0,0),world).xyz));}
bool PtFindRecordedPath(RTXDI_PTReservoir reservoir,bool previousFrame,out PtRecordedPath path){
 path=(PtRecordedPath)0;uint age=reservoir.age+(previousFrame?1u:0u),ring=PtMotionRing();if(age>=ring)return false;uint originalFrame=(uint(parameters.z)-age)&0xffffffu;uint2 pixel=RTXDI_LinearIndexToZCurve(PtOriginalMorton(reservoir.randomSeed,originalFrame,22));if(any(pixel>=uint2(parameters.xy)))return false;path=ptRecordedPaths[PtRecordedAddress(pixel,age)];return path.identity.x==reservoir.randomSeed&&path.identity.y==originalFrame&&path.identity.z==reservoir.pathLength&&path.identity.w==reservoir.rcVertexLength;
}
#endif


