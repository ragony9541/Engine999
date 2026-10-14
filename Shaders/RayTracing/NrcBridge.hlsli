#include <Nrc.hlsli>
RWStructuredBuffer<NrcPackedQueryPathInfo> nrcQueryPaths:register(u0,space2);
RWStructuredBuffer<NrcPackedTrainingPathInfo> nrcTrainingPaths:register(u1,space2);
RWStructuredBuffer<NrcPackedPathVertex> nrcVertices:register(u2,space2);
RWStructuredBuffer<NrcRadianceParams> nrcParameters:register(u3,space2);
RWStructuredBuffer<uint> nrcCounters:register(u4,space2);
RWStructuredBuffer<float3> nrcPredictions:register(u5,space2);
cbuffer NrcFrame:register(b0,space2){NrcConstants nrcConstants;}
NrcContext CacheContext(uint2 pixel){NrcBuffers buffers;buffers.queryPathInfo=nrcQueryPaths;buffers.trainingPathInfo=nrcTrainingPaths;buffers.trainingPathVertices=nrcVertices;buffers.queryRadianceParams=nrcParameters;buffers.countersData=nrcCounters;return NrcCreateContext(nrcConstants,buffers,pixel);}
void CacheTerminate(inout NrcPathState state,inout float3 throughput,NrcDebugPathTerminationReason reason){
    // Absorption / roulette has no remaining transport. Do not bootstrap a
    // cache query from a path that was already killed by this estimator.
    throughput=0;NrcUpdateOnMiss(state);NrcSetDebugPathTerminationReason(state,reason);
}

[numthreads(8,8,1)]
void NrcCompositeMain(uint3 tid:SV_DispatchThreadID){
    uint2 pixel=tid.xy;if(any(pixel>=nrcConstants.frameDimensions))return;
    NrcQueryPathInfo path=NrcUnpackQueryPathInfo(nrcQueryPaths[pixel.y*nrcConstants.frameDimensions.x+pixel.x]);
    if(path.queryBufferIndex==0xffffffff)return;
    float4 factors=nrcFactors[pixel];
    float3 value=max(NrcUnpackQueryRadiance(nrcConstants,nrcPredictions[path.queryBufferIndex])*path.prefixThroughput,0)*factors.w;
    if(!all(isfinite(value)))return;
    radianceImage[pixel]=float4(min(radianceImage[pixel].rgb+value,10000),1);
    if(nrdOptions.x>.5&&nrdResidual[pixel].w>.5){
        nrdDiffuse[pixel].rgb=min(nrdDiffuse[pixel].rgb+value*factors.rgb/max(rrDiffuseAlbedo[pixel].rgb,1e-4),60000);
        nrdSpecular[pixel].rgb=min(nrdSpecular[pixel].rgb+value*(1-factors.rgb)/max(rrSpecularAlbedo[pixel].rgb,1e-4),60000);
    }
}
