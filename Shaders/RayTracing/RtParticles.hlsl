#include "../../Engine/renderer/D3D12/RtSceneLimits.h"
// Expands particle centres into octahedra in the RT deformed-vertex layout (stride
// RT_DEFORMED_VERTEX_STRIDE: position, colour, normal, uv, skin words, previous position,
// previous normal). Free particles get NaN positions, which makes their triangles inactive
// in the BLAS build (DXR ignores triangles with a NaN vertex X).
struct Particle{float4 position;float4 previous;};
StructuredBuffer<Particle> particles:register(t0);
RWByteAddressBuffer outputVertices:register(u0);
cbuffer Parameters:register(b0){uint capacity;float radius;uint still;uint padding;};
static const float3 Directions[6]={float3(1,0,0),float3(-1,0,0),float3(0,1,0),float3(0,-1,0),float3(0,0,1),float3(0,0,-1)};
[numthreads(64,1,1)]void Main(uint3 thread:SV_DispatchThreadID){
 uint index=thread.x;if(index>=capacity*6)return;uint particle=index/6,corner=index%6,dst=index*RT_DEFORMED_VERTEX_STRIDE;
 Particle p=particles[particle];float3 direction=Directions[corner];
 float3 position=p.position.w>.5?p.position.xyz+direction*radius:asfloat(0x7fc00000u).xxx;
 float3 previous=still?position:(p.previous.w>.5?p.previous.xyz+direction*radius:position);
 outputVertices.Store3(dst,asuint(position));outputVertices.Store4(dst+12,asuint(float4(1,1,1,1)));outputVertices.Store3(dst+28,asuint(direction));
 outputVertices.Store2(dst+40,asuint(float2(.5+.5*direction.x,.5-.5*direction.y)));outputVertices.Store4(dst+48,0);outputVertices.Store4(dst+64,0);
 outputVertices.Store3(dst+80,asuint(previous));outputVertices.Store3(dst+92,asuint(direction));outputVertices.Store2(dst+104,0);
}
