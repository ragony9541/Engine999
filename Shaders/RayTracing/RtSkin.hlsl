#include "../../Engine/renderer/D3D12/RtSceneLimits.h"
ByteAddressBuffer sourceVertices:register(t0);
ByteAddressBuffer morphVertices:register(t1);
struct BoneData{row_major float4x4 matrix;};
StructuredBuffer<BoneData> bones:register(t2);
RWByteAddressBuffer outputVertices:register(u0);
cbuffer Parameters:register(b0){uint vertexCount,hasMorph,hasSkin,padding;float4 weights[3],previousWeights[3];float4 wind,oldWind;};
float2 WindBend(float height,float time,float strength,float phaseOffset){float h=max(height+.5,0),phase=time*1.7+phaseOffset+h*.8,wave=sin(phase)+.25*sin(time*4.3+phaseOffset*1.9);return strength*float2(h*h*wave,2*h*wave+h*h*.8*cos(phase));}
[numthreads(64,1,1)]void Main(uint3 thread:SV_DispatchThreadID){
 uint index=thread.x;if(index>=vertexCount)return;uint src=index*96,dst=index*RT_DEFORMED_VERTEX_STRIDE; // source MeshVertex is 96 B; the first 80 B are copied
 for(uint word=0;word<80;word+=16)outputVertices.Store4(dst+word,sourceVertices.Load4(src+word));
 float3 position=asfloat(sourceVertices.Load3(src)),previous=position,normal=asfloat(sourceVertices.Load3(src+28)),previousNormal=normal;
 float2 bend=WindBend(position.y,wind.x,wind.z,wind.w);float2 oldBend=WindBend(previous.y,oldWind.x,oldWind.y,oldWind.z);
 position+=float3(.35*bend.x,0,bend.x);previous+=float3(.35*oldBend.x,0,oldBend.x);normal.y-=bend.y*(.35*normal.x+normal.z);previousNormal.y-=oldBend.y*(.35*previousNormal.x+previousNormal.z);
 // hasMorph 2 = cloth (P5): simulated position / previous / normal per vertex (three float4) replace the source.
 if(hasMorph==2){position=asfloat(morphVertices.Load3(index*48));previous=asfloat(morphVertices.Load3(index*48+16));normal=asfloat(morphVertices.Load3(index*48+32));previousNormal=normal;}
 if(hasMorph==1)for(uint m=0;m<12;++m){float3 delta=asfloat(morphVertices.Load3(index*288+m*12)),dn=asfloat(morphVertices.Load3(index*288+144+m*12));position+=delta*weights[m/4][m%4];previous+=delta*previousWeights[m/4][m%4];normal+=dn*weights[m/4][m%4];previousNormal+=dn*previousWeights[m/4][m%4];}
 if(hasSkin){uint4 joints=min(sourceVertices.Load4(src+48),255);float4 blend=asfloat(sourceVertices.Load4(src+64));float3 p=0,old=0,n=0,pn=0;float sum=dot(blend,1);if(sum>1e-6){for(uint j=0;j<4;++j)if(blend[j]>0){p+=mul(float4(position,1),bones[joints[j]].matrix).xyz*blend[j];old+=mul(float4(previous,1),bones[256+joints[j]].matrix).xyz*blend[j];n+=mul(normal,(float3x3)bones[512+joints[j]].matrix)*blend[j];pn+=mul(previousNormal,(float3x3)bones[768+joints[j]].matrix)*blend[j];}position=p;previous=old;normal=n;previousNormal=pn;}}
 normal=dot(normal,normal)>1e-12?normalize(normal):float3(0,1,0);outputVertices.Store3(dst,asuint(position));outputVertices.Store3(dst+28,asuint(normal));outputVertices.Store3(dst+80,asuint(previous));previousNormal=dot(previousNormal,previousNormal)>1e-12?normalize(previousNormal):float3(0,1,0);outputVertices.Store3(dst+92,asuint(previousNormal));outputVertices.Store2(dst+104,0);
}
