// GPU cloth (Engine/physics/ClothGpu.cpp): the XPBD ClothSolver step on the GPU, one thread per particle / constraint.
// Not a ray tracing shader; it lives here to use the DXC build. One entry point, the pass is a root constant:
// 0 wind, 1 predict, 2 tethers + grab, 3 links of one colour (no two share a particle), 4 strain limit of one colour,
// 5 collisions, 6 clear self-collision grid, 7 insert, 8 self-collision (Jacobi), 9 copy back, 10 velocities.
struct Link{uint a,b;float rest,compliance;}; // compliance: 0 stretch link, 1 bend link (values from the settings)
struct Capsule{float4 a,b;};      // a.w radius
struct Box{float4 center,axisX,axisY,axisZ;}; // axes unit, .w half extent
cbuffer Pass:register(b0){uint passIndex,first,count,unused;};
cbuffer Settings:register(b1){
 uint particles,capsules,boxes,buckets;
 float dt,inverseDt2,maxStretch,thickness;
 float friction,keep,surfaceDepth,selfDistance;
 float4 gravity; // w attach compliance
 float4 wind;    // w 1 = windy
 float4 grabPoint; // w grab compliance
 int grab;uint ground;float groundHeight;uint stretchColours; // stretch colours come first in Colours
 float stretchCompliance,bendCompliance;uint substeps,colours;
};
RWStructuredBuffer<float4> X:register(u0);        // w inverse mass
RWStructuredBuffer<float4> Previous:register(u1); // w attach strength
RWStructuredBuffer<float4> V:register(u2);
RWStructuredBuffer<float4> Temp:register(u3);
RWStructuredBuffer<uint> GridCount:register(u4);
RWStructuredBuffer<uint> GridItems:register(u5);
StructuredBuffer<float4> Target:register(t0);
StructuredBuffer<float4> TargetNormal:register(t1);
StructuredBuffer<Link> Links:register(t2);
StructuredBuffer<Capsule> Capsules:register(t3);
StructuredBuffer<Box> Boxes:register(t4);
StructuredBuffer<uint> NeighbourOffsets:register(t5); // particles + 1
StructuredBuffer<uint> Neighbours:register(t6);       // sorted per particle
StructuredBuffer<uint> TriangleOffsets:register(t7);  // particle -> its triangles
StructuredBuffer<uint> TriangleItems:register(t8);
StructuredBuffer<uint> Triangles:register(t9);
StructuredBuffer<uint2> Colours:register(t10);       // first, count of each link colour (stretch, then bend)
static const uint BucketSize=8;
bool Finite3(float3 v){return all(isfinite(v))&&all(abs(v)<1e6);}
float3 Friction(float3 x,float3 n,uint i){const float3 moved=x-Previous[i].xyz;return x-(moved-n*dot(moved,n))*friction;}
int3 Cell(float3 p){return int3(floor(p/selfDistance));}
uint Bucket(int3 c){return (uint(c.x)*73856093u^uint(c.y)*19349663u^uint(c.z)*83492791u)&(buckets-1);}
void LinkStep(Link l,float compliance){
 const float wa=X[l.a].w,wb=X[l.b].w,w=wa+wb;if(w==0)return;const float3 d=X[l.a].xyz-X[l.b].xyz;const float length=sqrt(dot(d,d));if(length<1e-9)return;
 const float lambda=-(length-l.rest)/(w+compliance*inverseDt2);const float3 n=d/length;X[l.a].xyz+=n*(wa*lambda);X[l.b].xyz-=n*(wb*lambda);
}
void Tether(uint i,float3 target,float compliance){const float w=X[i].w;if(w==0)return;const float3 d=X[i].xyz-target;const float length=sqrt(dot(d,d));if(length<1e-9)return;X[i].xyz+=d*(w*(-length/(w+compliance*inverseDt2))/length);}
void Phase(uint pass,uint k,uint first,uint count){
 if(pass==3||pass==4){if(k>=count)return;const Link l=Links[first+k];
  if(pass==3){LinkStep(l,l.compliance<.5?stretchCompliance:bendCompliance);return;}
  const float wa=X[l.a].w,wb=X[l.b].w,w=wa+wb;if(w==0)return;const float3 d=X[l.a].xyz-X[l.b].xyz;const float length=sqrt(dot(d,d)),most=l.rest*maxStretch;if(length<=most||length<1e-9)return;
  const float3 n=d/length;const float c=length-most;X[l.a].xyz-=n*(c*wa/w);X[l.b].xyz+=n*(c*wb/w);return;}
 if(pass==6){if(k<buckets)GridCount[k]=0;return;}
 const uint i=k;if(i>=particles)return;
 if(pass==0){// wind: each of the particle's triangles pushes along its normal by the normal component of (wind - its velocity) / 3
  float3 push=0;for(uint t=TriangleOffsets[i];t<TriangleOffsets[i+1];++t){const uint tri=TriangleItems[t]*3;const uint a=Triangles[tri],b=Triangles[tri+1],c=Triangles[tri+2];float3 n=cross(X[b].xyz-X[a].xyz,X[c].xyz-X[a].xyz);const float len=length(n);if(len<1e-12)continue;n/=len;
   const float3 velocity=(V[a].xyz+V[b].xyz+V[c].xyz)/3;push+=n*(dot(wind.xyz-velocity,n)/3);}
  Temp[i]=float4(push,0);return;}
 if(pass==1){Previous[i].xyz=X[i].xyz;if(X[i].w==0){X[i].xyz=Target[i].xyz;return;}float3 v=V[i].xyz+gravity.xyz*dt;if(wind.w>.5)v+=Temp[i].xyz*dt;V[i].xyz=v;X[i].xyz+=v*dt;return;}
 if(pass==2){const float s=Previous[i].w;if(int(i)==grab){Tether(i,grabPoint.xyz,grabPoint.w);return;}if(s>0&&X[i].w!=0)Tether(i,Target[i].xyz,gravity.w*(1-s)/s);return;}
 if(pass==5){if(X[i].w==0)return;float3 x=X[i].xyz;
  for(uint c=0;c<capsules;++c){const Capsule cap=Capsules[c];const float3 ab=cap.b.xyz-cap.a.xyz;const float ab2=dot(ab,ab);const float t=ab2>1e-12?saturate(dot(x-cap.a.xyz,ab)/ab2):0;const float3 closest=cap.a.xyz+ab*t;const float3 d=x-closest;const float len=length(d),reach=cap.a.w+thickness;if(len>=reach)continue;
   const float3 n=len>1e-7?d/len:float3(0,1,0);x=Friction(closest+n*reach,n,i);}
  if(surfaceDepth>0&&int(i)!=grab){const float3 nt=TargetNormal[i].xyz;const float d=dot(x-Target[i].xyz,nt);if(d<-surfaceDepth)x+=nt*(-surfaceDepth-d);}
  for(uint b=0;b<boxes;++b){const Box box=Boxes[b];const float3 local=x-box.center.xyz;const float3 p=float3(dot(local,box.axisX.xyz),dot(local,box.axisY.xyz),dot(local,box.axisZ.xyz));const float3 half=float3(box.axisX.w,box.axisY.w,box.axisZ.w)+thickness;const float3 inside=half-abs(p);if(any(inside<=0))continue;
   // push out through the nearest face
   float3 n;float depth;if(inside.x<inside.y&&inside.x<inside.z){n=box.axisX.xyz*(p.x<0?-1:1);depth=inside.x;}else if(inside.y<inside.z){n=box.axisY.xyz*(p.y<0?-1:1);depth=inside.y;}else{n=box.axisZ.xyz*(p.z<0?-1:1);depth=inside.z;}
   x=Friction(x+n*depth,n,i);}
  if(ground&&x.y<groundHeight+thickness){x.y=groundHeight+thickness;const float3 moved=x-Previous[i].xyz;x.xz-=moved.xz*friction;}
  X[i].xyz=x;return;}
 if(pass==7){const uint b=Bucket(Cell(X[i].xyz));uint slot;InterlockedAdd(GridCount[b],1,slot);if(slot<BucketSize)GridItems[b*BucketSize+slot]=i;return;}
 if(pass==8){const float wi=X[i].w;float3 x=X[i].xyz;float3 delta=0;if(wi==0){Temp[i]=float4(x,0);return;}const int3 cell=Cell(x);const float d2=selfDistance*selfDistance;
  for(int cz=-1;cz<=1;++cz)for(int cy=-1;cy<=1;++cy)for(int cx=-1;cx<=1;++cx){const uint b=Bucket(cell+int3(cx,cy,cz));const uint n=min(GridCount[b],BucketSize);
   for(uint s=0;s<n;++s){const uint j=GridItems[b*BucketSize+s];if(j==i)continue;const float4 other=X[j];const float w=wi+other.w;const float3 between=x-other.xyz;const float l2=dot(between,between);if(l2>=d2||l2<1e-14)continue;
    // rest neighbours (one and two edges away) never self-collide: binary search the sorted list
    uint lo=NeighbourOffsets[i],hi=NeighbourOffsets[i+1];bool near=false;while(lo<hi){const uint mid=(lo+hi)/2;const uint m=Neighbours[mid];if(m==j){near=true;break;}if(m<j)lo=mid+1;else hi=mid;}if(near)continue;
    const float len=sqrt(l2);delta+=between/len*((selfDistance-len)*wi/w);}}
  Temp[i]=float4(x+delta,0);return;}
 if(pass==9){if(X[i].w!=0)X[i].xyz=Temp[i].xyz;return;}
 if(pass==10){if(X[i].w==0){V[i].xyz=0;return;}const float3 x=X[i].xyz,v=(x-Previous[i].xyz)*(keep/dt);if(!Finite3(x)||!Finite3(v)){X[i].xyz=Target[i].xyz;Previous[i].xyz=Target[i].xyz;V[i].xyz=0;return;}V[i].xyz=v;return;}
}
// One thread per particle / link. Fused passes: 11 predict + tethers, 12 copy back + velocities, 13 collisions + velocities.
[numthreads(64,1,1)]
void ClothMain(uint3 thread:SV_DispatchThreadID){
 const uint k=thread.x;
 if(passIndex==11){Phase(1,k,0,0);Phase(2,k,0,0);return;}
 if(passIndex==12){Phase(9,k,0,0);Phase(10,k,0,0);return;}
 if(passIndex==13){Phase(5,k,0,0);Phase(10,k,0,0);return;}
 Phase(passIndex,k,first,count);
}