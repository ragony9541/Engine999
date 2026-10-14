// NVIDIA SHaRC 1.8.3; the ordinary integrator is compiled without this header.
#define HASH_GRID_ENABLE_64_BIT_ATOMICS 0
#define SHARC_ENABLE_RESPONSIVE_LIGHTING 0
#define SHARC_ENABLE_CACHE_RESAMPLING 0
#define SHARC_PROPAGATION_DEPTH 8
#define SHARC_SAMPLE_NUM_THRESHOLD 8
// Resolve reads adjacent entries: disable in-place cross-entry blending to avoid
// concurrent resolve read/write races. Camera level changes use a fresh lookup.
#define SHARC_BLEND_ADJACENT_LEVELS 0
#define SHARC_LINEAR_PROBE_WINDOW_SIZE 0
#include <SharcCommon.h>
RWStructuredBuffer<HashGridKey> sharcHash : register(u0,space1);
RWStructuredBuffer<uint> sharcLocks : register(u1,space1);
RWStructuredBuffer<SharcAccumulationData> sharcAccumulation : register(u2,space1);
RWStructuredBuffer<SharcPackedData> sharcResolved : register(u3,space1);
RWStructuredBuffer<uint> sharcStats : register(u4,space1);
SharcParameters CacheParameters(){
    SharcParameters p;
    p.hashGridParameters.cameraPosition=eye.xyz;
    p.hashGridParameters.logarithmBase=SHARC_GRID_LOGARITHM_BASE;
    p.hashGridParameters.sceneScale=sharcOptions.z;
    p.hashGridParameters.levelBias=0;
    p.hashGridData.capacity=uint(sharcOptions.y);
    p.hashGridData.hashEntriesBuffer=sharcHash;
    p.hashGridData.lockBuffer=sharcLocks;
    // Conservative quantization for bright HDR samples; cache is an approximation.
    p.radianceScale=100;
    p.accumulationBuffer=sharcAccumulation;p.resolvedBuffer=sharcResolved;
    return p;
}
SharcHitData CacheHit(float3 position,float3 geometricNormal){
    SharcHitData h;h.positionWorld=position;h.normalWorld=geometricNormal;return h;
}
[numthreads(64,1,1)]
void SharcClearMain(uint3 dispatch:SV_DispatchThreadID){
    uint i=dispatch.x;
    if(i<16)sharcStats[i]=0;
    if(i>=uint(sharcOptions.y)||sharcOptions.w<.5)return;
    sharcHash[i]=0;sharcLocks[i]=0;
    sharcAccumulation[i]=(SharcAccumulationData)0;
    sharcResolved[i]=(SharcPackedData)0;
}
[numthreads(64,1,1)]
void SharcResolveMain(uint3 dispatch:SV_DispatchThreadID){
    uint i=dispatch.x;if(i>=uint(sharcOptions.y))return;
    SharcResolveParameters r;r.cameraPositionPrev=previousEye.xyz;
    r.accumulationFrameNum=32;r.responsiveFrameNum=1;r.staleFrameNumMax=32;
    r.frameIndex=uint(parameters.z);
    SharcResolveEntry(i,CacheParameters(),r);
    if(sharcHash[i]!=0){InterlockedAdd(sharcStats[2],1);
        if(SharcGetVoxelData(sharcResolved,i).accumulatedSampleNum>SHARC_SAMPLE_NUM_THRESHOLD)InterlockedAdd(sharcStats[5],1);
    }
}
