Texture2D<float4> hdrScene : register(t0);
Texture2D<float4> bloomTexture : register(t1);
Texture2D<float4> motionTexture : register(t2);
Texture2D<float4> historyTexture : register(t3);
SamplerState linearClamp : register(s0);

cbuffer PostSettings : register(b0)
{
    float exposureMultiplier;
    float bloomStrength;
    float bloomThreshold;
    float bloomKnee;
    float2 blurStep;
    float motionDebug;
    float filmicToneMapping;
    float4 colorGrade;
};

struct FullscreenInput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

FullscreenInput PostVS(uint id : SV_VertexID)
{
    float2 uv = float2((id << 1) & 2, id & 2);
    FullscreenInput output;
    output.position = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    output.uv = uv;
    return output;
}

float3 ExtractBright(float3 color)
{
    color = max(color, 0) * exposureMultiplier;
    float brightness = max(color.r, max(color.g, color.b));
    float soft = clamp(brightness - bloomThreshold + bloomKnee, 0, 2 * bloomKnee);
    soft = soft * soft / max(4 * bloomKnee, 0.00001);
    float contribution = max(brightness - bloomThreshold, soft) / max(brightness, 0.00001);
    return min(color * contribution, 65504);
}

float4 BloomExtractPS(FullscreenInput input) : SV_TARGET
{
    uint width, height;
    hdrScene.GetDimensions(width, height);
    float2 texel = 0.5 / float2(width, height);
    float3 color = ExtractBright(hdrScene.SampleLevel(linearClamp, input.uv + texel * float2(-1,-1), 0).rgb);
    color += ExtractBright(hdrScene.SampleLevel(linearClamp, input.uv + texel * float2(1,-1), 0).rgb);
    color += ExtractBright(hdrScene.SampleLevel(linearClamp, input.uv + texel * float2(-1,1), 0).rgb);
    color += ExtractBright(hdrScene.SampleLevel(linearClamp, input.uv + texel * float2(1,1), 0).rgb);
    return float4(color * 0.25, 1);
}

float4 BloomBlurPS(FullscreenInput input) : SV_TARGET
{
    float3 color = hdrScene.SampleLevel(linearClamp, input.uv, 0).rgb * 0.227027027;
    const float weights[4] = {0.194594595, 0.121621622, 0.054054054, 0.016216216};
    [unroll]
    for (int i = 1; i <= 4; ++i)
    {
        color += hdrScene.SampleLevel(linearClamp, input.uv + blurStep * i, 0).rgb * weights[i-1];
        color += hdrScene.SampleLevel(linearClamp, input.uv - blurStep * i, 0).rgb * weights[i-1];
    }
    return float4(color, 1);
}

float4 PostPS(FullscreenInput input) : SV_TARGET
{
    if (motionDebug > 0.5)
    {
        float4 motion = motionTexture.Load(int3(int2(input.position.xy), 0));
        return float4(saturate(float3(0.5 + motion.xy * 16, motion.z < 0 ? 1 : 0)), 1);
    }
    float3 radiance = max(hdrScene.Load(int3(int2(input.position.xy), 0)).rgb, 0);
    float3 exposed = radiance * exposureMultiplier;
    if (bloomStrength > 0) exposed += bloomTexture.SampleLevel(linearClamp, input.uv, 0).rgb * bloomStrength;
    exposed*=exp2(float3(colorGrade.x*.35-colorGrade.y*.1,colorGrade.y*.2,-colorGrade.x*.35-colorGrade.y*.1));
    float luminance=dot(exposed,float3(.2126,.7152,.0722));
    exposed=max(lerp(luminance.xxx,exposed,colorGrade.z),0);
    float3 mapped;
    if (filmicToneMapping>.5)
    {
        float y=luminance;
        float filmic=saturate((y*(2.51*y+.03))/(y*(2.43*y+.59)+.14));
        mapped=saturate(exposed*(filmic/max(y,.00001)));
    }
    else mapped=exposed/(1+exposed);
    mapped=saturate((mapped-.18)*colorGrade.w+.18);
    return float4(mapped,1); // The sRGB RTV supplies the only output transfer.
}

float4 OitComposePS(FullscreenInput input) : SV_TARGET
{
    int3 pixel=int3(int2(input.position.xy),0);
    float4 accumulated=bloomTexture.Load(pixel);
    float reveal=saturate(motionTexture.Load(pixel).r);
    float3 transparent=accumulated.rgb/max(accumulated.a,.00001);
    return float4(min(hdrScene.Load(pixel).rgb*reveal+transparent*(1-reveal),65504),1);
}

float MeterPS(FullscreenInput input) : SV_TARGET
{
    float3 color = max(hdrScene.SampleLevel(linearClamp, input.uv, 0).rgb, 0.0);
    return log2(clamp(dot(color, float3(0.2126, 0.7152, 0.0722)), 0.0001, 65504.0));
}

float3 ToTemporalColor(float3 c)
{
    c = max(c, 0);
    return c / (1 + max(c.r, max(c.g, c.b)));
}

float3 FromTemporalColor(float3 c)
{
    return c / max(1 - max(c.r, max(c.g, c.b)), 0.0001);
}

float3 SampleTemporalColor(float2 uv, float2 size)
{
    float2 p = uv*size-0.5;
    int2 base = int2(floor(p));
    float2 f = frac(p);
    float3 result = 0;
    [unroll] for (int y=0;y<2;++y)
    [unroll] for (int x=0;x<2;++x)
    {
        int2 q=clamp(base+int2(x,y),int2(0,0),int2(size)-1);
        float weight=(x ? f.x : 1-f.x)*(y ? f.y : 1-f.y);
        // Compress before filtering, so a bright subpixel highlight does not
        // change the reconstruction footprint with its raster sample phase.
        result += ToTemporalColor(hdrScene.Load(int3(q,0)).rgb)*weight;
    }
    return result;
}

float4 CubicWeights(float f)
{
    float f2=f*f, f3=f2*f;
    return float4(-0.5*f+f2-0.5*f3,1-2.5*f2+1.5*f3,
        0.5*f+2*f2-1.5*f3,-0.5*f2+0.5*f3);
}

float3 ReconstructTemporalColor(float2 uv, float2 size)
{
    float2 p=uv*size-0.5;
    int2 base=int2(floor(p));
    float4 wx=CubicWeights(frac(p.x)), wy=CubicWeights(frac(p.y));
    float3 result=0, low=1, high=0;
    [unroll] for (int y=0;y<4;++y)
    [unroll] for (int x=0;x<4;++x)
    {
        int2 q=clamp(base+int2(x-1,y-1),int2(0,0),int2(size)-1);
        float3 c=ToTemporalColor(hdrScene.Load(int3(q,0)).rgb);
        result+=c*wx[x]*wy[y];
        if (x>=1 && x<=2 && y>=1 && y<=2) { low=min(low,c); high=max(high,c); }
    }
    // Bound negative cubic lobes at high-contrast edges to avoid halos.
    return clamp(result,low,high);
}

float4 TaaPS(FullscreenInput input) : SV_TARGET
{
    uint width, height;
    hdrScene.GetDimensions(width, height);
    const float2 size = float2(width,height);
    // Rasterization jitters, but the displayed image and accumulated history
    // must remain on a fixed grid. These constants are TAA-specific meanings
    // of blurStep and bloomThreshold/Knee, shared with the post root layout.
    float2 currentUv = input.uv + blurStep;
    int2 pixel = clamp(int2(currentUv*size),int2(0,0),int2(width-1,height-1));
    float4 motion = motionTexture.Load(int3(pixel, 0));
    bool transparentSurface=motion.z < -2;
    if(transparentSurface) motion.z=-motion.z-2;
    float4 centerMotion = motion;
    float minDepth = motion.w > 0 ? motion.w : 1e20;
    float maxDepth = max(motion.w,0);
    bool missingSurface = motion.w <= 0;
    bool canDilateMotion = !transparentSurface && (motion.z > 0 || motion.w <= 0);
    // Use the nearest surface around silhouettes. Point-sampling the motion
    // buffer otherwise alternates foreground/background with the raster jitter
    // and repeatedly rejects valid history at thin geometry edges.
    [unroll] for (int my=-1;my<=1;++my)
    [unroll] for (int mx=-1;mx<=1;++mx)
    {
        int2 q=clamp(pixel+int2(mx,my),int2(0,0),int2(width-1,height-1));
        float4 candidate=motionTexture.Load(int3(q,0));
        if (candidate.w > 0) { minDepth=min(minDepth,candidate.w); maxDepth=max(maxDepth,candidate.w); }
        else missingSurface=true;
        if (canDilateMotion && candidate.z > 0 && candidate.w > 0 && (motion.w <= 0 || candidate.w < motion.w))
            motion=candidate;
    }
    float2 previousJitterUv = float2(bloomThreshold,bloomKnee);
    float speed = length((motion.xy + blurStep - previousJitterUv) * size);
    bool silhouette = missingSurface || maxDepth-minDepth > max(0.02,minDepth*0.01);
    float movingEdge = silhouette ? smoothstep(0.05,0.75,speed) : 0;
    // Dilation stabilizes stationary subpixel coverage, but on moving edges
    // the center surface must own both reprojection and stored history depth.
    if (movingEdge > 0 && centerMotion.z > 0 && centerMotion.w > 0)
        motion=centerMotion;
    float3 reconstructed = lerp(ReconstructTemporalColor(currentUv,size),
        SampleTemporalColor(currentUv,size),movingEdge);
    float3 current = FromTemporalColor(reconstructed);
    float2 previousUv = currentUv + motion.xy - previousJitterUv;
    float2 border = 0.5 / float2(width, height);
    if (exposureMultiplier < 0.5 || motion.z <= 0 || any(previousUv < border) || any(previousUv > 1 - border))
        return float4(current, motion.w);
    float2 historyPosition = previousUv * float2(width,height) - 0.5;
    int2 historyBase = int2(floor(historyPosition));
    float2 fraction = frac(historyPosition);
    float3 historyRadiance = 0;
    float historyCoverage = 0;
    [unroll] for (int hy=0;hy<2;++hy)
    [unroll] for (int hx=0;hx<2;++hx)
    {
        int2 q = clamp(historyBase+int2(hx,hy),int2(0,0),int2(width-1,height-1));
        float4 sample = historyTexture.Load(int3(q,0));
        float weight = (hx ? fraction.x : 1-fraction.x)*(hy ? fraction.y : 1-fraction.y);
        float tolerance = max(0.05,motion.z*0.01);
        weight *= 1-smoothstep(tolerance,tolerance*2,abs(sample.a-motion.z));
        historyRadiance += sample.rgb*weight;
        historyCoverage += weight;
    }
    if (historyCoverage < 0.05) return float4(current,motion.w);
    historyRadiance /= historyCoverage;
    float3 low = 1, high = 0, mean = 0, squareMean = 0;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            float3 c = SampleTemporalColor(currentUv+float2(x,y)/size,size);
            low = min(low,c); high = max(high,c);
            mean += c / 9; squareMean += c*c / 9;
        }
    }
    float3 sigma = sqrt(max(squareMean - mean*mean, 0));
    float gamma = lerp(transparentSurface ? 3.0 : 2.0,1.25,saturate(speed));
    low = max(low, mean - sigma * gamma);
    high = min(high, mean + sigma * gamma);
    float3 history = ToTemporalColor(historyRadiance);
    history = clamp(history, low, high);
    float3 now = ToTemporalColor(current);
    float weight = lerp(0.96, 0.5, saturate(speed / 8)) * saturate(historyCoverage*2);
    // The refracted background is not described by the glass surface's
    // velocity. Keep stationary jitter accumulation, respond sooner in motion.
    if(transparentSurface) weight=lerp(.98,.35,saturate(speed/2))*saturate(historyCoverage*2);
    // Do not allow the broad neighborhood to pull a moving silhouette into
    // an old foreground/background mixture. Interiors retain accumulation.
    weight *= lerp(1,0.15,movingEdge);
    low=lerp(low,max(low,reconstructed-0.06),movingEdge);
    high=lerp(high,min(high,reconstructed+0.06),movingEdge);
    history=clamp(history,low,high);
    // Extra history rejection by colour difference only while the pixel moves: on a still image the neighbourhood
    // clamp already bounds the history, and this term let every jittered edge (difference between the jitter
    // positions) through to the screen - the whole frame shimmered along silhouettes (2026-12-05: 1.66% of
    // Zero Day pixels changed by more than 8/255 between still frames, RT 0.22%).
    weight *= 1 - saturate(length(history-now) * lerp(0.5,2.0,saturate(speed/2)) * smoothstep(0.05,0.5,speed));
    return float4(min(FromTemporalColor(lerp(now,history,weight)),65504), motion.w);
}
