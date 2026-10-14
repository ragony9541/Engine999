RaytracingAccelerationStructure scene : register(t0);
RWStructuredBuffer<float4> hits : register(u0);
[numthreads(8,8,1)]
void Main(uint3 id:SV_DispatchThreadID){
    if(any(id.xy>=16))return;
    RayDesc ray;ray.Origin=float3((id.x+.37)*4,5,(id.y+.61)*4);ray.Direction=float3(0,-1,0);ray.TMin=0;ray.TMax=10;
    RayQuery<RAY_FLAG_FORCE_OPAQUE|RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    query.TraceRayInline(scene,RAY_FLAG_NONE,0xff,ray);while(query.Proceed()){}
    hits[id.y*16+id.x]=query.CommittedStatus()==COMMITTED_TRIANGLE_HIT
        ?float4(query.CommittedRayT(),query.CommittedPrimitiveIndex()+query.CommittedGeometryIndex(),query.CommittedTriangleBarycentrics())
        :float4(-1,0,0,0);
}
