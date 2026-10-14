// Full-resolution triangle packing for native MegaGeometry CLAS builds.
ByteAddressBuffer vertices:register(t0);
Buffer<uint> indices:register(t1);
RWByteAddressBuffer packedPositions:register(u0);
cbuffer Pack:register(b0){uint indexCount;uint vertexStride;};
[numthreads(64,1,1)]void Main(uint3 tid:SV_DispatchThreadID){if(tid.x<indexCount)packedPositions.Store3(tid.x*12,vertices.Load3(indices[tid.x]*vertexStride));}
