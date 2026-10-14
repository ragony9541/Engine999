#ifndef E999_COLLABORATIVE_FILTER
#define E999_COLLABORATIVE_FILTER
// The caller includes the pinned RTXTF sampler library. Its MinMaxV2 CTF
// shares texels across a wave and assumes one texture, base mip and 32 lanes.
// RT waves may contain different materials or divergent secondary rays.
bool TryCollaborativeFilter(Texture2D<float4> texture, uint textureKey,
                            float2 uv, float lod, float4 randoms,
                            uint filterType, out float4 value) {
    value = 0;
    uint width, height, levels;
    texture.GetDimensions(0, width, height, levels);
    float2 wrapped = frac(uv), texel = wrapped * float2(width, height);
    bool interior = all(texel >= .5) && all(texel <= float2(width, height) - .5);
    // Uniform guards are essential: sharing a red material's texels with a
    // different descriptor is a correctness error even when UVs agree.
    if (WaveGetLaneCount() != 32 || !WaveActiveAllEqual(textureKey) ||
        !WaveActiveAllTrue(lod <= .00001 && interior && filterType == 1))
        return false;
    STF_SamplerState sampler = STF_SamplerState::Create(randoms);
    sampler.SetFilterType(STF_FILTER_TYPE_LINEAR);
    sampler.SetMagMethod(STF_MAGNIFICATION_METHOD_MIN_MAX_V2);
    sampler.SetFallbackMethod(STF_MAGNIFICATION_FALLBACK_METHOD_BL1STFILTER_FAST);
    value = sampler.Texture2DLoadLevel(texture, wrapped, 0);
    // SDK alpha contains lookup statistics. Material alpha/cutouts must keep
    // their deterministic sampling; this helper only supplies RGB channels.
    return true;
}
#endif
