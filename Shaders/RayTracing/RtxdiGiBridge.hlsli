// Engine-owned ReSTIR GI bridge; NVIDIA RTXDI algorithms remain unmodified.
#include <Rtxdi/GI/ReSTIRGIParameters.h>
RWStructuredBuffer<RTXDI_PackedGIReservoir> giReservoirs : register(u14);
#define RTXDI_GI_RESERVOIR_BUFFER giReservoirs
float3 RAB_GetSurfaceWorldPos(RAB_Surface surface){return surface.position;}
float3 GiReflectedRadiance(float3 position,float3 radiance,RAB_Surface surface){
    float3 delta=position-surface.position;float distanceSquared=dot(delta,delta);if(distanceSquared<1e-10||!RAB_IsSurfaceValid(surface))return 0;
    float3 direction=delta*rsqrt(distanceSquared);float pdf;
    SetSurfaceLobes(surface.objectId,surface.tangent);return max(radiance*EvaluateBrdfAo(surface.normal,surface.view,direction,surface.color,surface.roughness,surface.metallic,1-surface.occlusionLoss,pdf)*max(dot(surface.normal,direction),0),0);
}
float RAB_GetGISampleTargetPdfForSurface(float3 position,float3 radiance,RAB_Surface surface){return dot(GiReflectedRadiance(position,radiance,surface),float3(.2126,.7152,.0722));}
bool RAB_ValidateGISampleWithJacobian(inout float jacobian){return isfinite(jacobian)&&jacobian>.1&&jacobian<10;}
bool RAB_GetConservativeVisibility(RAB_Surface surface,float3 position){return (rtPreviousPath?PreviousVisibility(OffsetRayOrigin(surface.position,surface.normal),position,false):OpaqueVisibility(OffsetRayOrigin(surface.position,surface.normal),position))>0;}
bool RAB_GetTemporalConservativeVisibility(RAB_Surface current,RAB_Surface previous,float3 position){return PreviousVisibility(OffsetRayOrigin(previous.position,previous.normal),position,false)>0;}
#include <Rtxdi/GI/SpatioTemporalResampling.hlsli>
float3 GiShade(RAB_Surface surface,RTXDI_GIReservoir reservoir){
    if(!RTXDI_IsValidGIReservoir(reservoir)||reservoir.weightSum<=0||!any(reservoir.radiance>0))return 0;
    return GiReflectedRadiance(reservoir.position,reservoir.radiance,surface)*reservoir.weightSum*ShadowTransmittance(OffsetRayOrigin(surface.position,surface.normal),reservoir.position);
}
float3 IndirectRtxdi(uint2 pixel,RAB_Surface surface,float3 previousPosition,float3 position,float3 normal,float3 radiance,float pdf,inout float specularDistance){
    RTXDI_GIReservoir initial=RTXDI_MakeGIReservoir(position,normal,radiance,pdf),reservoir=initial;
    RTXDI_RandomSamplerState rng=RTXDI_InitRandomSampler(pixel,uint(parameters.z),5);
    uint side=uint(diOptions.z);RTXDI_ReservoirBufferParameters buffers=DiBufferParameters();
    if(diOptions.y>.5&&giOptions.y<.5&&giOptions.w>.5){
        float4 current=mul(float4(surface.position,1),currentVp),previous=mul(float4(previousPosition,1),previousVp);
        float2 uv=current.xy/current.w*float2(.5,-.5)+.5,prevUv=previous.w>1e-6?previous.xy/previous.w*float2(.5,-.5)+.5:uv;
        float3 motion=float3((prevUv-uv)*parameters.xy,length(previousPosition-previousEye.xyz)-surface.depth);
        RTXDI_RuntimeParameters runtime=(RTXDI_RuntimeParameters)0;runtime.neighborOffsetMask=255;runtime.frameIndex=uint(parameters.z);
        RTXDI_GISpatioTemporalResamplingParameters reuse=(RTXDI_GISpatioTemporalResamplingParameters)0;
        reuse.depthThreshold=.02;reuse.normalThreshold=.95;reuse.biasCorrectionMode=RTXDI_BIAS_CORRECTION_RAY_TRACED;
        /* one spatial sample: four spread a lucky path over a blotch that boils under RR */reuse.numSamples=1;reuse.samplingRadius=8;reuse.maxHistoryLength=2;/* Never reject by age (packed age saturates at 255): dropping a neighbour because its sample survived 8 frames biased the estimate (+10% indirect light at rest in Sponza, LevelBenchmark HDR mean 1.108e-3 against 1.009e-3 for plain path tracing; equal with this). Lighting, material, object and sky changes already reset GI reuse. */reuse.maxReservoirAge=256;
        // Match RR's decorrelation requirement with a frame-wide permutation key.
        reuse.enablePermutationSampling=pathOptions.w>.5;
        reuse.uniformRandomNumber=RTXDI_JenkinsHash(uint(parameters.z));
        reservoir=RTXDI_GISpatioTemporalResampling(pixel,surface,side^1,motion,initial,rng,runtime,buffers,reuse);
    }
    // Final visibility reuse (as for DI): a sample this pixel cannot see is stored without weight
    // (M kept), so temporal / spatial reuse stops spreading occluded bounce light.
    const bool valid=RTXDI_IsValidGIReservoir(reservoir)&&reservoir.weightSum>0&&any(reservoir.radiance>0);
    const float3 visibility=valid?ShadowTransmittance(OffsetRayOrigin(surface.position,surface.normal),reservoir.position):0;
    RTXDI_GIReservoir stored=reservoir;if(valid&&!any(visibility>0))stored.weightSum=0;
    RTXDI_StoreGIReservoir(stored,buffers,pixel,side);
    if(giOptions.z>.5)RTXDI_StoreGIReservoir(initial,buffers,pixel,2);
    if(!valid)return 0;
    if(specularDistance>0)specularDistance=length(reservoir.position-surface.position);
    return GiReflectedRadiance(reservoir.position,reservoir.radiance,surface)*reservoir.weightSum*visibility;
}


