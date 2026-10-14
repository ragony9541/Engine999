RaytracingAccelerationStructure currentScene : register(t0);
RaytracingAccelerationStructure previousScene : register(t1);
RWStructuredBuffer<uint> results : register(u0);
bool Hit(RaytracingAccelerationStructure acceleration){
 RayDesc ray;ray.Origin=float3(0,0,-3);ray.Direction=float3(0,0,1);ray.TMin=.001;ray.TMax=10;
 RayQuery<RAY_FLAG_FORCE_OPAQUE|RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
 query.TraceRayInline(acceleration,RAY_FLAG_NONE,1,ray);while(query.Proceed()){}
 return query.CommittedStatus()!=COMMITTED_NOTHING;
}
[numthreads(1,1,1)]void Main(){results[0]=Hit(currentScene);results[1]=Hit(previousScene);}
