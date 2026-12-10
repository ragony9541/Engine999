cbuffer Transform : register(b0)
{
    row_major float4x4 worldViewProjection;
    row_major float4x4 normalTransform;
    row_major float4x4 worldLightViewProjection;
    row_major float4x4 world;
    float4 baseColor;
    float4 textureSettings;
    float4 materialSettings;
    float4 cameraPosition;
    float4 glassSettings;
    row_major float4x4 sceneViewProjection;
    float4 emissive;
    row_major float4x4 previousWorldViewProjection;
    float4 subsurface;
    float4 wind;
    float4 characterSettings,morphWeights[3],previousMorphWeights[3];float4 mapSettings;float4 characterPadding[8];
    row_major float4x4 bones[256],previousBones[256],boneNormals[256]; // MaxSkeletonBones
};

Texture2DArray<float> shadowMap : register(t0);
SamplerComparisonState shadowSampler : register(s0);
// Material maps (bindless, 2026-12-05): one table over every object's 12 map descriptors; the object
// constants hold this object's first slot (characterPadding[3].w as uint), so draws never switch tables
// and the camera passes run as ExecuteIndirect. Slots: albedo, normal, roughness, metallic, emission
// (sRGB, multiplies the emissive colour, flag 4096), occlusion (red, strength mapSettings.x, flag 8192),
// C-9 height (red, white = high, flag 16384; depth mapSettings.y), coat RG, sheen RGBA, anisotropy RGB
// (characterPadding[1].w flags), detail and wrinkle normal maps.
#ifdef E999_D3D11
// D3D11 (SM 5.0, no register spaces or unbounded tables): each draw binds its 12 maps at t24..t35.
Texture2D<float4> albedoTexture : register(t24);
Texture2D<float4> normalTexture : register(t25);
Texture2D<float4> roughnessTexture : register(t26);
Texture2D<float4> metallicTexture : register(t27);
Texture2D<float4> emissiveTexture : register(t28);
Texture2D<float4> occlusionTexture : register(t29);
Texture2D<float4> heightTexture : register(t30);
Texture2D<float4> coatTexture : register(t31);
Texture2D<float4> sheenTexture : register(t32);
Texture2D<float4> anisotropyTexture : register(t33);
Texture2D<float4> detailTexture : register(t34);
Texture2D<float4> wrinkleTexture : register(t35);
#else
Texture2D<float4> materialMaps[] : register(t0, space2);
uint MaterialSlot(uint slot) { return asuint(characterPadding[3].w) + slot; }
#define albedoTexture materialMaps[MaterialSlot(0)]
#define normalTexture materialMaps[MaterialSlot(1)]
#define roughnessTexture materialMaps[MaterialSlot(2)]
#define metallicTexture materialMaps[MaterialSlot(3)]
#define emissiveTexture materialMaps[MaterialSlot(4)]
#define occlusionTexture materialMaps[MaterialSlot(5)]
#define heightTexture materialMaps[MaterialSlot(6)]
#define coatTexture materialMaps[MaterialSlot(7)]
#define sheenTexture materialMaps[MaterialSlot(8)]
#define anisotropyTexture materialMaps[MaterialSlot(9)]
#define detailTexture materialMaps[MaterialSlot(10)]
#define wrinkleTexture materialMaps[MaterialSlot(11)]
#endif
// Baked lighting (high preset): order-1 SH irradiance / pi per channel, (a, bx, by, bz).
Texture3D<float4> bakedRed : register(t18);
Texture3D<float4> bakedGreen : register(t19);
Texture3D<float4> bakedBlue : register(t20);
SamplerState albedoSampler : register(s1);
TextureCube<float4> environmentMap : register(t5);
TextureCube<float4> irradianceMap : register(t6);
Texture2D<float4> brdfLut : register(t7);
Texture2D<float4> sceneColor : register(t8);
Texture2D<float> sceneDepth : register(t9);
Texture2DArray<float> localShadowMap : register(t10);
Texture2D<float4> halfFog : register(t11);
Texture2D<uint2> aoGeometry : register(t12); // PackGeometry: read with LoadGeometry
Texture2D<float> aoRaw : register(t13);
Texture2D<float> aoFiltered : register(t14);
SamplerState environmentSampler : register(s2);

cbuffer SkyTransform : register(b1)
{
    row_major float4x4 inverseViewProjection;
    float4 skyCameraPosition;
};

struct LocalLight
{
    float4 positionRange;
    float4 colorIntensity;
    float4 directionInner;
    float4 outerType;
};
struct ProjectedDecal
{
    row_major float4x4 worldToDecal;
    float4 color;
    float4 settings;
};

cbuffer Lighting : register(b2)
{
    float4 lightCount;
    LocalLight localLights[8];
    row_major float4x4 localShadowMatrices[48];
    row_major float4x4 cascadeMatrices[4];
    float4 cascadeSplits;
    float4 cascadeOptions;
    float4 fogColorDensity;
    float4 fogHeight;
    float4 fogDistance;
    row_major float4x4 frameViewProjection;
    float4 probePosition;
    float4 probeMinimum;
    float4 probeMaximum;
    float4 aoKernelOptions;
    float4 aoKernel[64];
    float4 decalCount;
    ProjectedDecal decals[16];
    float4 sunLight; // direction towards the sun (raster sky / default)
    float4 sunTint;  // sun colour (physical sky: sunset red, night 0)
    float4 bakedMinimum;
    float4 bakedMaximum; // w: baked lighting enabled
    float4 bakedCells;
    row_major float4x4 rainMatrix; // top-down rain cover map (shadowMap slice 4)
    float4 weatherOptions; // wetness, snow cover, rain (ripples), time
    float4 weatherFall; // falling rain, falling snow, puddles, weather active
    float4 weatherLight; // radiance lighting rain streaks and snow flakes
    float4 waterOptions, waterArea; // visible water: height, 1 = on, effects clock (s), waves; area x0 z0 x1 z1
    float4 waterRipples[16]; // rings: x, z, start (s), strength
    float4 stainOptions; // stain count, effects clock (s)
    float4 stains[64], stainColors[64]; // xyz radius; rgb time made
    float4 weatherLightning; // storm: bolt azimuth (rad), bolt seed, bolt brightness 0..1, sky flash 0..1
    float4 hybridOptions; // hybrid tier: RT shadows (0/1), RT AO radius (0 = screen-space AO), RT reflections (0/1), frame
    // Reflection probe grid (RasterRenderer.h ProbeGridX..): base node position (w = on), spacing (w = last mip), base node
    // index, slots holding the node the window gives them (bits).
    float4 probeGridOrigin, probeGridSpacing;
    int4 probeGridBase;
    uint4 probeGridMask;
};
// Interleaved gradient noise, turned each frame (TAA averages the jitter).
float HybridNoise(float2 pixel, float salt)
{
    pixel += (hybridOptions.w + salt) * float2(47, 17) * 0.695;
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}
// hybridOptions.x = RT shadows (1) + GI (2) + screen-space GI (4, with GI).
bool HybridShadowsOn() { return frac(hybridOptions.x * 0.5) >= 0.25; }
bool HybridGiOn() { return frac(hybridOptions.x * 0.25) >= 0.375; }
bool ScreenGiOn() { return hybridOptions.x >= 3.5; }
// GI: last frame's view-projection (reprojection), x = history valid, y = screen-space trace, z = previous
// colour valid; GI history / input (t42), the filtered result the camera pass reads (t43), half resolution,
// rgb = irradiance / pi, a = view depth; last frame's lit HDR colour (t44, TAA output) for screen-space hits.
cbuffer HybridFrame : register(b4)
{
    row_major float4x4 hybridPreviousViewProjection;
    float4 giOptions;
};
#ifdef E999_D3D11
Texture2D<float4> giInput : register(t15); // D3D11: t36..t67 hold the decal maps
Texture2D<float4> giFiltered : register(t16);
Texture2D<float4> giPreviousColor : register(t17);
#else
Texture2D<float4> giInput : register(t42);
Texture2D<float4> giFiltered : register(t43);
Texture2D<float4> giPreviousColor : register(t44);
#endif
// The filtered GI at a full-resolution pixel: bilinear over the four nearest half-resolution texels, weighted by view depth
// so silhouettes do not take light from the surface behind them.
float3 HybridGiAt(float4 svPosition)
{
    uint width, height;
    giFiltered.GetDimensions(width, height);
    const float2 c = svPosition.xy * 0.5 - 0.75;
    const int2 base = int2(floor(c));
    const float2 f = c - base;
    float3 sum = 0;
    float weightSum = 0;
    [unroll] for (int y = 0; y < 2; ++y)
    [unroll] for (int x = 0; x < 2; ++x)
    {
        const float4 s = giFiltered.Load(int3(clamp(base + int2(x, y), int2(0, 0), int2(width, height) - 1), 0));
        const float bilinear = (x ? f.x : 1 - f.x) * (y ? f.y : 1 - f.y);
        const float weight = bilinear * (exp(-abs(s.a - svPosition.w) / (0.03 * svPosition.w + 0.01)) + 1e-4);
        sum += s.rgb * weight;
        weightSum += weight;
    }
    return sum / max(weightSum, 1e-8);
}
#ifdef E999_D3D11
TextureCubeArray<float4> probeGrid : register(t68);
#else
TextureCubeArray<float4> probeGrid : register(t45);
#endif
// Reflection probe grid: the eight nodes around the surface (trilinear), each weighted towards the side the normal faces
// (a node behind a wall or under the floor sees another room), sampled along the reflected ray at the roughness mip.
// Returns the coverage 0..1 (nodes not captured yet, and positions past the outer nodes, fade to the caller's sky /
// baked reflection).
float ProbeGridRadiance(float3 position, float3 normal, float3 direction, float roughness, out float3 radiance)
{
    radiance = 0;
    if (probeGridOrigin.w <= 0) return 0;
    const int3 dims = int3(5, 3, 5);
    const float3 g = (position - probeGridOrigin.xyz) / probeGridSpacing.xyz;
    const float3 outside = max(-g, g - float3(dims - 1));
    const float fade = saturate(1 - max(outside.x, max(outside.y, outside.z)) * 2); // half a cell past the outer nodes
    if (fade <= 0) return 0;
    const float3 c = clamp(g, 0, float3(dims - 1));
    const int3 i0 = min(int3(floor(c)), dims - 2);
    const float3 f = c - float3(i0);
    float weights[8];
    uint slots[8];
    float weightSum = 0, cover = 0;
    [unroll] for (uint corner = 0; corner < 8; ++corner)
    {
        const int3 o = int3(corner & 1, (corner >> 1) & 1, corner >> 2);
        const float3 t = lerp(1 - f, f, float3(o));
        const float trilinear = t.x * t.y * t.z;
        const int3 local = i0 + o;
        const int3 wrapped = ((probeGridBase.xyz + local) % dims + dims) % dims;
        const uint slot = uint(wrapped.x + dims.x * (wrapped.y + dims.y * wrapped.z));
        const uint bits = slot < 32 ? probeGridMask.x : slot < 64 ? probeGridMask.y : probeGridMask.z;
        const bool captured = ((bits >> (slot & 31)) & 1) != 0;
        const float3 toProbe = (float3(local) - g) * probeGridSpacing.xyz;
        const float distance = length(toProbe);
        const float side = distance > 1e-3 ? saturate(dot(toProbe / distance, normal)) + 0.02 : 1;
        weights[corner] = captured ? trilinear * side : 0;
        slots[corner] = slot;
        weightSum += weights[corner];
        cover += captured ? trilinear : 0;
    }
    if (weightSum <= 0) return 0;
    // Corners below 8% of the weight are left out, fading to zero there so nothing pops: most pixels sample 2..4 probes.
    float3 sum = 0;
    float kept = 0;
    [unroll] for (uint k = 0; k < 8; ++k)
    {
        const float weight = saturate(weights[k] / weightSum - 0.08);
        [branch] if (weight > 0)
        {
            sum += probeGrid.SampleLevel(environmentSampler, float4(direction, slots[k]), roughness * probeGridSpacing.w).rgb * weight;
            kept += weight;
        }
    }
    radiance = sum / max(kept, 1e-6);
    return saturate(cover) * fade;
}
#ifdef E999_HYBRID
// Hybrid tier (V4): the DXIL build of these shaders (E999_HYBRID, SM 6.5) traces inline rays against the scene's
// acceleration structure (t40). Rays skip non-opaque instances (alpha-tested and glass materials): those casters stay
// in the shadow maps, which then hold nothing else, and a shadow is the product of both. Shadow rays use instance
// mask 2 (casts shadows); AO and reflection rays mask 1 (visible).
RaytracingAccelerationStructure hybridScene : register(t40);
float HybridHit(float3 origin, float3 direction, float distance, uint mask, bool anyHit)
{
    RayQuery<RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    RayDesc ray; ray.Origin = origin; ray.Direction = direction; ray.TMin = 0; ray.TMax = distance;
    query.TraceRayInline(hybridScene, anyHit ? RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH : RAY_FLAG_NONE, mask, ray);
    query.Proceed();
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? query.CommittedRayT() : -1;
}
// Ray origin pushed off the surface: raster LODs and interpolated normals sit up to ~1 px of world size away from the
// full-detail triangles the rays see.
float3 HybridOrigin(float3 position, float3 normal, float3 eye)
{
    return position + normal * (0.01 + 0.0015 * length(position - eye));
}
// Hit materials (t41, by InstanceID = scene object index) and the meshes' bind-pose vertices (MeshVertex, 96 bytes:
// position 0, normal 28, uv 40) and indices, for shading reflection hits the camera does not see.
struct HybridObject { float4 color; float4 emissiveRoughness; float2 uvScale; uint mesh; uint flags; float4 options; };
StructuredBuffer<HybridObject> hybridObjects : register(t41);
ByteAddressBuffer hybridVertices[] : register(t0, space3);
Buffer<uint> hybridIndices[] : register(t0, space4);
struct HybridSurface { float3 position; float3 normal; float3 albedo; float3 emission; float roughness; float metallic; };
// The closest opaque hit with its material; false on a miss. Skinned and cloth hits use their rest-pose normals.
bool HybridTraceSurface(float3 origin, float3 direction, float distance, uint mask, out float t, out HybridSurface s)
{
    s = (HybridSurface)0; t = -1;
    RayQuery<RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    RayDesc ray; ray.Origin = origin; ray.Direction = direction; ray.TMin = 0; ray.TMax = distance;
    query.TraceRayInline(hybridScene, RAY_FLAG_NONE, mask, ray);
    query.Proceed();
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return false;
    t = query.CommittedRayT();
    const uint id = query.CommittedInstanceID();
    const HybridObject o = hybridObjects[id];
    s.position = origin + direction * t;
    s.normal = -direction;
    float2 uv = 0;
    [branch] if ((o.flags & 4u) != 0)
    {
        const uint mesh = o.mesh, primitive = query.CommittedPrimitiveIndex();
        const uint i0 = hybridIndices[NonUniformResourceIndex(mesh)][primitive * 3], i1 = hybridIndices[NonUniformResourceIndex(mesh)][primitive * 3 + 1],
            i2 = hybridIndices[NonUniformResourceIndex(mesh)][primitive * 3 + 2];
        const float2 b = query.CommittedTriangleBarycentrics();
        const float3 w = float3(1 - b.x - b.y, b.x, b.y);
        const ByteAddressBuffer vertices = hybridVertices[NonUniformResourceIndex(mesh)];
        const float3 n = asfloat(vertices.Load3(i0 * 96 + 28)) * w.x + asfloat(vertices.Load3(i1 * 96 + 28)) * w.y + asfloat(vertices.Load3(i2 * 96 + 28)) * w.z;
        uv = asfloat(vertices.Load2(i0 * 96 + 40)) * w.x + asfloat(vertices.Load2(i1 * 96 + 40)) * w.y + asfloat(vertices.Load2(i2 * 96 + 40)) * w.z;
        const float3 p0 = asfloat(vertices.Load3(i0 * 96)), p1 = asfloat(vertices.Load3(i1 * 96)), p2 = asfloat(vertices.Load3(i2 * 96));
        const float3x3 toObject = (float3x3)query.CommittedWorldToObject3x4();
        float3 geometric = mul(cross(p1 - p0, p2 - p0), toObject);
        geometric = dot(geometric, geometric) > 1e-20 ? normalize(geometric) : -direction;
        if (dot(geometric, direction) > 0) geometric = -geometric;
        const float3 shading = mul(n, toObject);
        s.normal = dot(shading, shading) > 1e-12 ? normalize(shading) : geometric;
        if (dot(s.normal, geometric) < 0) s.normal = -s.normal;
    }
    // Texture detail falls off with distance (no ray cones): mip ~ log2 of the hit distance.
    const float lod = clamp(log2(max(t, 0.5)) + 1, 0, 12);
    s.albedo = o.color.rgb;
    [branch] if ((o.flags & 1u) != 0) s.albedo *= materialMaps[NonUniformResourceIndex(id * 12)].SampleLevel(albedoSampler, uv * o.uvScale, lod).rgb;
    s.emission = max(o.emissiveRoughness.rgb, 0);
    [branch] if ((o.flags & 4096u) != 0) s.emission *= materialMaps[NonUniformResourceIndex(id * 12 + 4)].SampleLevel(albedoSampler, uv * o.uvScale, lod).rgb;
    s.roughness = o.emissiveRoughness.w;
    s.metallic = o.options.x;
    return true;
}
// A direction inside a cone of half angle radius around axis (uniform over the disc, xi in 0..1).
float3 HybridCone(float3 axis, float radius, float2 xi)
{
    const float3 t = normalize(cross(axis, abs(axis.y) < 0.99 ? float3(0, 1, 0) : float3(1, 0, 0))), b = cross(axis, t);
    const float r = radius * sqrt(xi.x), a = 6.2831853 * xi.y;
    return normalize(axis + (t * cos(a) + b * sin(a)) * r);
}
#endif
// Non-negative L1 reconstruction (Geomerics): the linear a + b.n rings below zero where normal maps
// turn away from a strong directional term (black speckles on ceilings and walls); this matches it for
// weak gradients and stays positive for strong ones.
float BakedChannel(float4 sh, float3 normal)
{
    const float l0 = max(sh.x, 0), length1 = length(sh.yzw) * 0.5;
    if (l0 <= 1e-8 || length1 <= 1e-8 * l0) return l0;
    const float ratio = min(length1 / l0, 0.999), q = 0.5 * (1 + dot(sh.yzw * (0.5 / length1), normal)), p = 1 + 2 * ratio, a = (1 - ratio) / (1 + ratio);
    return l0 * (a + (1 - a) * (p + 1) * pow(saturate(q), p));
}
// Baked irradiance / pi from the probe grid (false when no bake is loaded).
bool BakedIrradiance(float3 position, float3 normal, out float3 irradiance)
{
    irradiance = 0;
    if (bakedMaximum.w < 0.5) return false;
    // Probe centres are inset half a cell from the scene bounds, so walls and floors lie just outside the
    // centre box. Positions outside the grid use the outermost probes: falling back to the unoccluded
    // environment there lit whole halls with the open sky when a bake did not cover the scene (2026-12-05);
    // the grid spans every mesh of the scene it was baked from, so nothing visible is meant to be outside.
    float3 cells = max(bakedCells.xyz, 1);
    const float3 extent = max(bakedMaximum.xyz - bakedMinimum.xyz, 1e-4);
    float3 p = (position - bakedMinimum.xyz) / extent * max(cells - 1, 1e-4);
    p = clamp(p, 0, cells - 1);
    // Eight probes, trilinear weights faded by which side of the surface they lie on: a probe behind a wall,
    // under a floor or above a ceiling sees another room or the open sky, and plain trilinear filtering
    // leaked that light through (washed-out interiors on large levels with coarse probe grids).
    const int3 last = int3(cells) - 1;
    const int3 base = clamp(int3(floor(p)), 0, max(last - 1, 0));
    const float3 f = saturate(p - float3(base));
    const float3 spacing = extent / max(cells - 1, 1);
    float4 red = 0, green = 0, blue = 0;
    float total = 0;
    [unroll] for (uint i = 0; i < 8; ++i)
    {
        const int3 offset = int3(i & 1, (i >> 1) & 1, i >> 2);
        const int3 cell = min(base + offset, last);
        const float3 t = lerp(1 - f, f, float3(offset));
        const float3 toProbe = (float3(cell) - p) * spacing;
        const float distance = length(toProbe);
        const float side = distance > 1e-3 ? max(dot(toProbe / distance, normal), 0) + 0.02 : 1;
        const float w = t.x * t.y * t.z * side;
        red += bakedRed.Load(int4(cell, 0)) * w;
        green += bakedGreen.Load(int4(cell, 0)) * w;
        blue += bakedBlue.Load(int4(cell, 0)) * w;
        total += w;
    }
    const float scale = 1 / max(total, 1e-6);
    irradiance = float3(BakedChannel(red * scale, normal), BakedChannel(green * scale, normal), BakedChannel(blue * scale, normal));
    return true;
}

float SampleLocalShadow(LocalLight light, float3 position, float3 normal, bool volume, bool softShadow)
{
    if (light.outerType.w < 0.5) return 1;
    uint face = 0;
    if (light.outerType.w > 1)
    {
        float3 delta = position - light.positionRange.xyz;
        float3 a = abs(delta);
        if (a.x >= a.y && a.x >= a.z) face = delta.x >= 0 ? 0 : 1;
        else if (a.y >= a.z) face = delta.y >= 0 ? 2 : 3;
        else face = delta.z >= 0 ? 4 : 5;
    }
    uint slice = (uint)light.outerType.z + face;
    float4 projected = mul(float4(position + normal * 0.0025, 1), localShadowMatrices[slice]);
    if (projected.w <= 0) return 1;
    float3 ndc = projected.xyz / projected.w;
    float2 uv = ndc.xy * float2(0.5,-0.5) + 0.5;
    if (ndc.z <= 0 || ndc.z >= 1 || any(uv < 0) || any(uv > 1)) return 1;
    if (volume) return localShadowMap.SampleCmpLevelZero(shadowSampler,float3(uv,slice),ndc.z);
    uint width, height, layers;
    localShadowMap.GetDimensions(width, height, layers);
    // Small finite emitter approximation. Keep point-light face seams on the
    // fixed filter; spotlights can search blockers within one projection.
    float filterRadius = 1;
    if (softShadow && aoKernelOptions.y >= 32 && light.outerType.y > 0.5 && light.outerType.w < 1.5)
    {
        float nearPlane = min(0.05, light.positionRange.w * 0.01);
        float farPlane = light.positionRange.w;
        float receiverDistance = nearPlane*farPlane / max(farPlane-ndc.z*(farPlane-nearPlane),0.00001);
        float tanHalfAngle = sqrt(max(1-light.outerType.x*light.outerType.x,0.00001)) / max(light.outerType.x,0.01);
        float emitterUv = 0.08 / (2*tanHalfAngle);
        float searchRadius = clamp(emitterUv*(receiverDistance-nearPlane)/max(receiverDistance*nearPlane,0.00001),2.0/width,12.0/width);
        float blockerSum = 0, blockerCount = 0;
        [unroll] for (int by=-1; by<=1; ++by)
        [unroll] for (int bx=-1; bx<=1; ++bx)
        {
            float2 q = clamp(uv+float2(bx,by)*searchRadius,0.5/float2(width,height),1-0.5/float2(width,height));
            float depth = localShadowMap.Load(int4(int2(q*float2(width,height)),slice,0));
            if (depth < ndc.z-0.00005)
            {
                blockerSum += nearPlane*farPlane / max(farPlane-depth*(farPlane-nearPlane),0.00001);
                blockerCount += 1;
            }
        }
        if (blockerCount > 0)
        {
            float blockerDistance = blockerSum/blockerCount;
            float penumbraUv = emitterUv*(receiverDistance-blockerDistance)/max(blockerDistance*receiverDistance,0.00001);
            filterRadius = clamp(penumbraUv*width*0.5,1,4);
        }
    }
    float visibility = 0;
    [unroll]
    for (int y = -2; y <= 2; ++y)
    {
        [unroll]
        for (int x = -2; x <= 2; ++x)
        {
            float2 sampleUv = clamp(uv + float2(x,y) * filterRadius / float2(width,height),
                0.5 / float2(width,height), 1 - 0.5 / float2(width,height));
            float weight = (3-abs(x))*(3-abs(y));
            visibility += weight*localShadowMap.SampleCmpLevelZero(shadowSampler, float3(sampleUv,slice), ndc.z - 0.00005);
        }
    }
    return visibility / 81;
}

float LocalShadowVisibility(LocalLight light, float3 position, float3 normal, bool softShadow)
{
    float visibility = SampleLocalShadow(light,position,normal,false,softShadow);
#ifdef E999_HYBRID
    // Ray to a point on the light's 8 cm emitter (the same radius as the shading's highlight broadening).
    [branch] if (HybridShadowsOn() && light.outerType.w >= 0.5 && visibility > 0)
    {
        const float3 seed = position * 61.7;
        const float2 xi = float2(frac(sin(dot(seed, float3(12.9898, 78.233, 37.719)) + hybridOptions.w * 0.618) * 43758.5453),
            frac(sin(dot(seed, float3(39.346, 11.135, 83.155)) + hybridOptions.w * 0.382) * 24634.6345));
        const float3 origin = HybridOrigin(position, normal, cameraPosition.xyz);
        const float3 toLight = light.positionRange.xyz - origin;
        const float distance = length(toLight);
        const float3 direction = HybridCone(toLight / max(distance, 1e-4), 0.08 / max(distance, 0.08), xi);
        if (HybridHit(origin, direction, max(distance - 0.1, 0), 2, true) >= 0) visibility = 0;
    }
#endif
    return visibility;
}

float3 EvaluateDirect(float3 color, float roughness, float metallic, float3 n, float3 v, float3 l, float dielectric)
{
    float3 halfVector = v + l;
    float3 h = halfVector * rsqrt(max(dot(halfVector, halfVector), 0.00000001));
    float ndl = saturate(dot(n,l)), ndv = saturate(dot(n,v));
    float ndh = saturate(dot(n,h)), vdh = saturate(dot(v,h));
    float alpha2 = roughness * roughness * roughness * roughness;
    float denominator = ndh * ndh * (alpha2 - 1) + 1;
    float distribution = alpha2 / max(3.14159265 * denominator * denominator, 0.00000001);
    float visibility = 0.5 / max(ndl * sqrt(ndv*ndv*(1-alpha2)+alpha2)
        + ndv * sqrt(ndl*ndl*(1-alpha2)+alpha2), 0.00001);
    float3 f0 = lerp(dielectric.xxx, color, metallic);
    float3 fresnel = f0 + (1-f0) * pow(1-vdh,5);
    return ((1-fresnel)*(1-metallic)*color/3.14159265 + distribution*visibility*fresnel)*ndl;
}

// Layer lobes of generic materials (glTF clear coat / sheen / anisotropy), set per pixel by ShadeSurface.
static float gCoat=0,gCoatAlpha=.002,gSheenAlpha=.09,gAniso=0;static float3 gSheen=0,gAnisoT=float3(1,0,0),gAnisoB=float3(0,0,1),gCoatN=0; // gCoatN: clear coat normal map (0 = the shading normal)
// Anisotropic GGX base (KHR_materials_anisotropy: alpha along the direction = mix(alpha, 1, strength^2), across = alpha), a Charlie sheen with the
// Neubelt visibility (the base loses a little energy under it) and a clear coat (IOR 1.5, Kelemen visibility) on top.
float3 EvaluateLayered(float3 color,float roughness,float metallic,float3 n,float3 v,float3 l,float dielectric)
{
 float3 h=normalize(v+l);float ndl=saturate(dot(n,l)),ndv=max(dot(n,v),1e-4),ndh=saturate(dot(n,h)),vdh=saturate(dot(v,h));float3 base;
 [branch]if(gAniso>0){const float alpha=roughness*roughness,at=max(lerp(alpha,1,gAniso*gAniso),.002),ab=max(alpha,.002);const float toh=dot(gAnisoT,h),boh=dot(gAnisoB,h),d=toh*toh/(at*at)+boh*boh/(ab*ab)+ndh*ndh;
  const float D=1/(3.14159265*at*ab*d*d),vis=.5/max(ndl*length(float3(at*dot(gAnisoT,v),ab*dot(gAnisoB,v),ndv))+ndv*length(float3(at*dot(gAnisoT,l),ab*dot(gAnisoB,l),ndl)),1e-5);
  const float3 f0=lerp(dielectric.xxx,color,metallic),F=f0+(1-f0)*pow(1-vdh,5);base=((1-F)*(1-metallic)*color/3.14159265+D*vis*F)*ndl;}
 else base=EvaluateDirect(color,roughness,metallic,n,v,l,dielectric);
 [branch]if(any(gSheen>0)){const float r=gSheenAlpha,sinH=sqrt(saturate(1-ndh*ndh)),D=(2+1/r)*pow(max(sinH,1e-4),1/r)/(2*3.14159265),vis=1/max(4*(ndl+ndv-ndl*ndv),1e-4);base=base*(1-max(gSheen.r,max(gSheen.g,gSheen.b))*.15)+gSheen*D*vis*ndl;}
 [branch]if(gCoat>0){const float3 cn=any(gCoatN!=0)?gCoatN:n;const float cdl=saturate(dot(cn,l)),cdh=saturate(dot(cn,h));const float a2=gCoatAlpha*gCoatAlpha,d=cdh*cdh*(a2-1)+1,D=a2/(3.14159265*d*d),vis=.25/max(vdh*vdh,1e-4),Fc=(.04+.96*pow(1-vdh,5))*gCoat;base=base*(1-Fc)+D*vis*Fc*cdl;}
 return base;
}
float3 EvaluateCharacter(float3 color,float roughness,float metallic,float3 n,float3 v,float3 l,float dielectric,uint kind,float scatter)
{
 // Toon (kind 4, anime): a two-tone ramp whose edge softness is scatter (the feather); no physically based lobe.
 if(kind==4){float ramp=scatter<0?1:smoothstep(-scatter,scatter,dot(n,l));float3 h=normalize(l+v);float edge=.992-.06*roughness;float spec=smoothstep(edge-.004,edge+.004,dot(n,h))*(1-roughness)*.8;return (color/3.14159265+spec)*ramp;} // toon: cel ramp + hard highlight on glossy parts // scatter < 0: toon face, always on the lit side
 if(kind==0)return EvaluateLayered(color,roughness,metallic,n,v,l,dielectric);
 float3 lighting=EvaluateDirect(color,roughness,metallic,n,v,l,dielectric);
 if(kind==1){float3 broad=EvaluateDirect(color,max(roughness,.5),0,n,v,l,dielectric);lighting=lerp(lighting,broad,.35);float ndl=dot(n,l);float wrapped=saturate((ndl+.3)/1.3)/1.3;lighting+=color*float3(1,.45,.3)*scatter*max(0,wrapped-saturate(ndl))/3.14159265;}
 return lighting;
}

// Toon face (characterPadding[2] = head centre + half width, [3] forward, [4] up): the lit part of the face follows the
// sun around the head like a face shadow map: lit from the front = all lit, from the side = that half, from behind = none.
float ToonFaceLight(float3 position,float3 l,float2 uv)
{
 if(characterPadding[2].w<=0) return 1;
 float3 forward=characterPadding[3].xyz,up=characterPadding[4].xyz,right=normalize(cross(up,forward));
 float3 flat=l-up*dot(l,up);float len=length(flat);if(len<1e-4) return 1;flat/=len;
 float facing=dot(flat,forward),side=dot(flat,right);
 // Hand-painted face shadow map (characterPadding[0].z = 2, height slot): each texel holds how far round the light may go
 // (0 = lit only from the front, 1 = lit even from behind). Light from the other side reads the map mirrored.
 if(characterPadding[0].z>1.5){const float threshold=heightTexture.Sample(albedoSampler,side>0?float2(1-uv.x,uv.y):uv).r,angle=acos(clamp(facing,-1,1))/3.14159265;return smoothstep(angle-.015,angle+.015,threshold);}
 float across=dot(position-characterPadding[2].xyz,right)/characterPadding[2].w*(side>=0?1:-1);
 return smoothstep(-facing-.12,-facing+.12,across);
}
// Toon hair angel ring: a sharp band where the strand-shifted half vector grazes the strands.
float3 ToonAngelRing(float3 color,float3 strand,float3 n,float3 v,float3 l)
{
 float3 t=normalize(strand+n*.25),h=normalize(l+v);float th=dot(t,h);float band=smoothstep(.93,.97,sqrt(saturate(1-th*th)));
 return band*lerp(color,1,.65)*.35*saturate(dot(n,l)*4);
}
// Procedural micro normal (characterPadding[5]: x kind 1 weave / 2 pores, y repeats per UV unit, z strength): a height
// pattern bump-mapped with screen derivatives (surface gradient), faded out where it would alias.
float DetailHash(float2 p){return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453);}
float DetailHeight(float2 uv,uint kind)
{
 if(kind==1){float2 cell=floor(uv);float over=fmod(abs(cell.x+cell.y),2)<1?1:0;float warp=sqrt(abs(sin(3.14159265*uv.y))),weft=sqrt(abs(sin(3.14159265*uv.x)));return lerp(weft*.6,warp,over)*(.75+.25*sin(3.14159265*(over>.5?uv.x:uv.y)));}
 float2 cell=floor(uv),f=frac(uv);float nearest=1;[unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x){float2 o=float2(x,y);float2 c=o+float2(DetailHash(cell+o),DetailHash(cell+o+17.3))*.8+.1;nearest=min(nearest,length(f-c));}
 return -smoothstep(.32,0,nearest);
}
float3 DetailNormal(float3 n,float3 position,float2 uv,float4 detail)
{
 float2 p=uv*detail.y;float fade=saturate(1.5-max(length(ddx(p)),length(ddy(p)))*2);if(fade<=0)return n;
 float h=DetailHeight(p,(uint)detail.x)*detail.z*.0006*fade;
 float3 dpdx=ddx(position),dpdy=ddy(position);float dhdx=ddx(h),dhdy=ddy(h);float3 r1=cross(dpdy,n),r2=cross(n,dpdx);float det=dot(dpdx,r1);
 if(abs(det)<1e-12)return n;float3 gradient=(det<0?-1:1)*(dhdx*r1+dhdy*r2);return normalize(abs(det)*n-gradient);
}
float3 StoreHDR(float3 color)
{
    return clamp(color, 0, 65504);
}

struct SkyInput
{
    float4 position : SV_POSITION;
    float2 ndc : TEXCOORD0;
};

SkyInput SkyVS(uint id : SV_VertexID)
{
    float2 uv = float2((id << 1) & 2, id & 2);
    SkyInput output;
    output.ndc = uv * float2(2, -2) + float2(-1, 1);
    output.position = float4(output.ndc, 1, 1);
    return output;
}

// Rain cover: 1 open to the sky, 0 under a roof (2x2 taps of the top-down depth map, 0.36 m bias). Outside the map: open.
float RasterRainOpen(float3 p)
{
    const float4 r = mul(float4(p, 1), rainMatrix);
    const float2 uv = r.xy * float2(.5, -.5) + .5;
    if (any(uv <= 0) || any(uv >= 1) || weatherFall.w < .5) return 1;
    uint width, height, slices; shadowMap.GetDimensions(width, height, slices);
    const int2 texel = int2(uv * float2(width, height));
    float open = 0;
    [unroll] for (int y = 0; y < 2; ++y) [unroll] for (int x = 0; x < 2; ++x)
        open += r.z <= shadowMap.Load(int4(clamp(texel + int2(x, y), 0, int2(width, height) - 1), 4, 0)) + .0012 ? .25 : 0;
    return open;
}
#define WEATHER_COVERED(p) (RasterRainOpen(p) < .5)
// Copy of Shaders/common/Weather.hlsli (this file is compiled alone at run time): keep the two in step.
float WeatherHash(float2 p){p=frac(p*float2(443.897,441.423));p+=dot(p,p.yx+19.19);return frac((p.x+p.y)*p.x);}
float WeatherNoise(float2 p){const float2 i=floor(p);float2 f=frac(p);f=f*f*(3-2*f);
    return lerp(lerp(WeatherHash(i),WeatherHash(i+float2(1,0)),f.x),lerp(WeatherHash(i+float2(0,1)),WeatherHash(i+float2(1,1)),f.x),f.y);}
// Rain ripples on standing water: rings from random drops in small cells, as an xz slope.
float2 RainRipples(float2 p,float time,float rain){
    float2 slope=0;
    [loop]for(int layer=0;layer<2;++layer){
        const float2 q=p*(layer?4.1:2.7)+layer*17.3,cell=floor(q),f=frac(q);
        [loop]for(int k=0;k<9;++k){const int x=k%3-1,y=k/3-1;
            const float2 c=cell+float2(x,y);const float h=WeatherHash(c),cycle=time*(.9+.5*h)+h,t=frac(cycle);
            if(WeatherHash(c+floor(cycle)*1.37)>rain)continue; // this cell has a drop in this cycle
            const float2 d=f-(float2(x,y)+float2(WeatherHash(c+3.1),WeatherHash(c+7.7))*.8+.1);const float r=length(d),ring=r-t*.5;
            const float w=exp(-ring*ring*700)*(1-t)*(1-t);slope+=(r>1e-4?d/r:0)*sin(ring*70)*w;}}
    return slope*.35;
}
// ---- Surface effects (Engine/world/SurfaceEffects.h). Each renderer's constants declare: waterOptions (height, 1 = visible
// water, effects clock s, waves 0..2), waterArea (x0 z0 x1 z1), waterRipples[16] (x, z, start s, strength), stainOptions
// (count, effects clock s), stains[64] (xyz, radius m), stainColors[64] (rgb, time made s).
// Water waves (detail kind 3 on the water surface): directional swells plus fine noise, as a height in metres over xz.
float WaterHeight(float2 p,float time){
    float h=sin(dot(p,float2(.62,.78))*1.1+time*1.3)*.5+sin(dot(p,float2(-.83,.55))*1.7+time*1.7)*.3
           +sin(dot(p,float2(.2,-.98))*2.9+time*2.4)*.16+sin(dot(p,float2(-.4,-.92))*4.3+time*3.1)*.09;
    return h+(WeatherNoise(p*3.1+time*.7)-.5)*.14+(WeatherNoise(p*7.9-time*1.3)-.5)*.06;
}
// Rings from bodies crossing the surface: 1.3 m/s, 0.3 m wavelength, gone after ~4 s. Returns an xz slope.
float2 WaterRipples(float2 p,float time){
    float2 slope=0;
    [loop]for(int i=0;i<16;++i){const float4 r=waterRipples[i];const float age=time-r.z;if(age<0||age>4)continue;
        const float2 d=p-r.xy;const float distance=length(d),front=age*1.3,ring=distance-front;if(abs(ring)>1.2)continue;
        const float w=exp(-ring*ring*3)*(1-age/4)*r.w/(1+distance);slope+=(distance>1e-4?d/distance:0)*cos(ring*21)*w*.6;}
    return slope;
}
// Normal of the water surface at world xz; strength 0..1 (waves / 2); footprint = metres per pixel (fades fine detail).
float3 WaterNormal(float2 p,float strength,float footprint){
    const float time=waterOptions.z,e=.05;const float h=WaterHeight(p,time);
    float2 slope=float2(WaterHeight(p+float2(e,0),time)-h,WaterHeight(p+float2(0,e),time)-h)/e*(.16*strength)*saturate(1.4-footprint*2);
    slope+=WaterRipples(p,time);
    [branch]if(weatherFall.x>0)slope+=RainRipples(p,weatherOptions.w,weatherFall.x)*.7;
    return normalize(float3(-slope.x,1,-slope.y));
}
// Shore: surfaces under the water and a ragged band just above it are wet (inside the water area).
float WaterWetness(float3 p){
    if(waterOptions.y<.5||p.x<waterArea.x||p.x>waterArea.z||p.z<waterArea.y||p.z>waterArea.w)return 0;
    const float above=p.y-waterOptions.x;return above<=0?1:saturate(1-above/(.12+.25*WeatherNoise(p.xz*2.3+p.y)));
}
// Stains: irregular edge and a few satellite drops; wet and glossy at first, dark and matte after about a minute.
void SurfaceStains(float3 p,inout float3 color,inout float roughness,inout float metallic){
    const uint count=min(uint(stainOptions.x),64u);
    [loop]for(uint i=0;i<count;++i){const float4 s=stains[i];const float3 d=p-s.xyz;const float distance=length(d);if(distance>s.w*1.6)continue;
        const float2 q=float2(p.x+p.y*.7,p.z-p.y*.5);const float ragged=WeatherNoise(q*(4/max(s.w,.02))+i*7.3);
        float cover=smoothstep(s.w*(.9+.25*ragged),s.w*(.7+.25*ragged),distance);
        cover=max(cover,step(.8,WeatherNoise(q*(19/max(s.w,.02))+i*3.1))*smoothstep(s.w*1.6,s.w*1.1,distance));
        if(cover<=0)continue;const float4 c=stainColors[i];const float dry=smoothstep(20,90,stainOptions.y-c.w);
        const float3 stain=lerp(c.rgb*.55,c.rgb*float3(.32,.22,.2),dry);
        color=lerp(color,stain,cover*.92);roughness=lerp(roughness,lerp(.07,.55,dry),cover);metallic*=1-cover;}
}
// weather: x wetness 0..1, y snow cover 0..1, z rain (ripples) 0..1, w time (s). up: geometric normal facing the viewer.
// exposure: 1 open to the sky, 0 under a roof (rain occlusion map / RT up ray).
void WeatherSurface(float3 p,float3 up,float exposure,float4 weather,float puddleAmount,inout float3 color,inout float roughness,inout float metallic,inout float3 n){
    const float facingUp=saturate(up.y);
    const float snowNoise=WeatherNoise(p.xz*1.7)*.3+WeatherNoise(p.xz*7.3)*.15;
    const float snow=saturate(weather.y*exposure*smoothstep(.35,.75,facingUp+snowNoise-.2)*1.35);
    const float wet=saturate(max(weather.x*exposure*lerp(.55,1,facingUp),WaterWetness(p)))*(1-snow),porous=1-metallic;
    // Wet: porous materials darken (water fills the pores), every surface gets a thin glossy film.
    color*=lerp(1,.55,wet*porous);roughness=lerp(roughness,min(roughness,.14),wet);
    // Puddles: low spots of flat ground (noise), deeper with more water; a mirror with rain ripples.
    const float level=WeatherNoise(p.xz*.21)*.7+WeatherNoise(p.xz*.93)*.3;
    const float puddle=smoothstep(.62-.25*puddleAmount,.7-.25*puddleAmount,level)*smoothstep(.93,.985,facingUp)*saturate(weather.x*1.5-.35)*exposure*(1-snow)*step(.001,puddleAmount);
    color*=lerp(1,.5,puddle*porous);roughness=lerp(roughness,.02,puddle);metallic*=1-puddle;
    n=normalize(lerp(n,up,puddle));
    [branch]if(weather.z>0&&wet>0){const float2 s=RainRipples(p.xz,weather.w,weather.z)*lerp(.25*facingUp,1,puddle)*wet;n=normalize(n-float3(s.x,0,s.y));}
    // Snow: settles on faces turned up, thins out at its slope limit.
    color=lerp(color,float3(.86,.88,.92),snow);roughness=lerp(roughness,.72,snow);metallic*=1-snow;n=normalize(lerp(n,up,snow*.7));
}
// ---- Storm lightning. weatherLightning: x bolt azimuth (rad), y seed, z bolt brightness 0..1, w sky flash 0..1.
// skyLight: the weather streak light (follows the sky), so a flash stays visible by day and blinds at night.
// Flash: the clouds light up, brightest toward the strike. Used for lighting (sky misses) and seen through thinner cloud.
float3 LightningFlash(float3 d,float3 skyLight){
    const float4 l=weatherLightning;if(l.w<=0)return 0;
    const float2 h=d.xz/max(length(d.xz),1e-4),b=float2(cos(l.x),sin(l.x));const float toward=pow(saturate(dot(h,b)*.5+.5),4);
    return float3(.72,.78,1)*l.w*saturate(d.y*1.5+.35)*(.25+1.6*toward)*(dot(skyLight,1.0/3)*1.5+.4);
}
// Jagged value noise: straight segments between random points (lightning kinks instead of smooth waves).
float LightningNoise(float x,float seed){const float i=floor(x);return lerp(WeatherHash(float2(i,seed)),WeatherHash(float2(i+1,seed)),frac(x))-.5;}
// Sideways offset (rad) of a channel at height s (0 ground .. 1 cloud base).
float LightningPath(float s,float seed){float offset=0,amplitude=.07,frequency=5;
    [unroll]for(int o=0;o<5;++o){offset+=LightningNoise(s*frequency,seed+o*13.1)*amplitude;amplitude*=.5;frequency*=2.1;}return offset;}
// The bolt seen in direction d: a bright jagged core from the cloud base to the horizon with a glow and one fork.
// pixelAngle: radians per pixel (keeps the core at least ~1 pixel wide).
float3 LightningBolt(float3 d,float pixelAngle,float3 skyLight){
    const float4 l=weatherLightning;if(l.z<=0||d.y<-.01)return 0;
    const float elevation=asin(saturate(d.y)),top=.3+.15*WeatherHash(float2(l.y,3.7));if(elevation>top)return 0;
    const float s=elevation/top,around=atan2(d.z,d.x),squeeze=cos(elevation);
    float da=around-l.x-LightningPath(s,l.y);da-=6.2831853*round(da/6.2831853);da=abs(da)*squeeze;
    // fork: leaves the main channel at height f and drifts sideways on the way down
    const float f=.35+.35*WeatherHash(float2(l.y,9.1)),side=WeatherHash(float2(l.y,5.3))<.5?-1:1;float fork=1e3;
    if(s<f){float dfork=around-l.x-LightningPath(f,l.y)-side*(f-s)*.25-LightningPath(s,l.y+41)*.6;dfork-=6.2831853*round(dfork/6.2831853);fork=abs(dfork)*squeeze;}
    const float width=max(.0007,pixelAngle*.75),thin=.0007/width;
    const float core=saturate(1-da/width)*thin+saturate(1-fork/width)*thin*.45*saturate((f-s)*6);
    const float glow=exp(-da/.012)*.25+exp(-fork/.01)*.08;
    return float3(.82,.86,1)*l.z*(core*40+glow*6)*(dot(skyLight,1.0/3)*2+1)*saturate(s*12+.2);
}// Falling precipitation along one view ray. fall: x rain 0..1, y snow 0..1, z time (s). sceneDistance: distance along
// the ray to the first surface. pixelAngle: radians per pixel. Returns premultiplied colour (rgb) and coverage (a).
float4 Precipitation(float3 eye,float3 dir,float sceneDistance,float3 fall,float3 light,float pixelAngle){
    float4 result=0;const float horizontal=length(dir.xz);if(horizontal<1e-3||(fall.x<=0&&fall.y<=0))return 0;
    const float angle=atan2(dir.z,dir.x);
    [loop]for(int i=0;i<6;++i){
        const float radius=1.2*pow(1.85,float(i)),t=radius/horizontal;if(t>sceneDistance)break;
        const float height=eye.y+dir.y*t,around=angle*radius,fade=saturate(1-float(i)/6.5);float4 layer=0;
        if(WEATHER_COVERED(eye+dir*t))continue;
        [branch]if(fall.x>0){ // rain: thin bright streaks, 9 m/s, slanted by the wind
            const float v=height+fall.z*9+i*13.7,u=around+v*.12;const float2 cell=float2(.09,1.4),c=floor(float2(u,v)/cell),f=frac(float2(u,v)/cell);
            const float h=WeatherHash(c+i*7.1);
            if(h<fall.x*lerp(.25,.6,saturate(i/2.0))){const float drop=max(.0016,pixelAngle*t*.7),width=drop/cell.x,x=abs(f.x-(.2+.6*WeatherHash(c+3.3)));
                const float g=f.y-.7*WeatherHash(c+5.9),along=smoothstep(0,.03,g)*smoothstep(.26,.08,g); // a ~.3 m blurred drop
                const float a=saturate(1-x/width)*along*.2*fade*(.0016/drop);
                layer=float4(light*a,a);}}
        [branch]if(fall.y>0){ // snow: soft flakes, 1.2 m/s, drifting sideways
            const float v=height+fall.z*1.2+i*5.3;const float2 cell=float2(.32,.32),c=floor(float2(around,v)/cell);
            const float h=WeatherHash(c+i*3.7);
            if(h<fall.y*.6){const float2 centre=(c+.5+float2(.35*sin(fall.z*(.7+h)+h*40),0))*cell;const float size=max(.006,pixelAngle*t*1.2);
                const float d=length(float2(around,v)-centre)/size,a=saturate(1-d*d)*.8*fade*min(1,.006/size*2);
                layer=float4(light*a,a)*(1-layer.a)+layer;}}
        result+=layer*(1-result.a);
        if(result.a>.98)break;
    }
    return result;
}

// Copy of Shaders/common/NightStars.hlsli (this file is compiled alone at run time): keep the two in step.
uint NightStarHash(int3 c){uint h=uint(c.x)*73856093u^uint(c.y)*19349663u^uint(c.z)*83492791u;h^=h>>13;h*=0x5bd1e995u;h^=h>>15;return h;}
float NightStarUnit(uint h){return float(h&0xffffffu)/16777215.0;}
// d: unit view direction. strength: night x graphics.stars (0 = none). pixelAngle: radians per pixel.
float3 NightStars(float3 d,float starAngle,float strength,float pixelAngle){
    if(strength<=0||d.y<-.02)return 0;
    const float c=cos(starAngle),s=sin(starAngle);const float3 r=float3(d.x*c-d.z*s,d.y,d.x*s+d.z*c);
    const float K=200;const int3 cell=int3(floor(r*K));const uint h=NightStarHash(cell);
    if(NightStarUnit(h)<=.992)return 0;
    const float3 offset=float3(NightStarUnit(h*747796405u),NightStarUnit(h*2891336453u),NightStarUnit(h*1181783497u))*.5+.25;
    const float3 star=normalize((float3(cell)+offset)/K);
    const float radius=clamp(pixelAngle*1.25,2e-5,.25/K),distance=length(cross(r,star));
    float k=saturate(1-distance/radius);k*=k;if(k<=0)return 0;
    // Few bright stars, many faint ones; blue-white to orange by a second hash.
    const float bright=pow(NightStarUnit(h*2654435761u),9)*9+.3,tint=NightStarUnit(h*40503u);
    const float3 color=float3(.8+.35*tint,.95,1.2-.4*tint);
    const float horizon=saturate((d.y+.02)/.12);
    return color*(bright*k*strength*horizon);
}

// Falling rain / snow (premultiplied; blend ONE, INV_SRC_ALPHA) behind the scene depth.
float4 PrecipitationPS(SkyInput input) : SV_TARGET
{
    const int2 pixel = int2(input.position.xy);
    uint width, height; sceneDepth.GetDimensions(width, height);
    const float depth = sceneDepth.Load(int3(pixel, 0));
    const float2 ndc = (float2(pixel) + .5) / float2(width, height) * float2(2, -2) + float2(-1, 1);
    const float4 farPoint = mul(float4(ndc, 1, 1), inverseViewProjection), surface = mul(float4(ndc, depth, 1), inverseViewProjection);
    const float3 direction = normalize(farPoint.xyz / farPoint.w - skyCameraPosition.xyz);
    const float distance = depth >= 1 ? 1e6 : length(surface.xyz / surface.w - skyCameraPosition.xyz);
    const float4 next = mul(float4(ndc + float2(0, 2.0 / height), 1, 1), inverseViewProjection);
    const float angle = acos(saturate(dot(direction, normalize(next.xyz / next.w - skyCameraPosition.xyz))));
    const float4 fall = Precipitation(skyCameraPosition.xyz, direction, distance, float3(weatherFall.xy, weatherOptions.w), weatherLight.rgb, angle);
    return float4(StoreHDR(fall.rgb), fall.a);
}
float4 SkyPS(SkyInput input) : SV_TARGET
{
    float4 position = mul(float4(input.ndc, 1, 1), inverseViewProjection);
    float3 direction = normalize(position.xyz / position.w - skyCameraPosition.xyz);
    float3 sky = environmentMap.SampleLevel(environmentSampler, direction, 0).rgb;
    // skyCameraPosition.w >= 2 carries the night stars: 2 + round(strength x 1000) + star angle / 2 pi (D3D12Pipeline::SetNightSky).
    [branch] if (skyCameraPosition.w >= 2)
    {
        const float packed = skyCameraPosition.w - 2, strength = floor(packed) / 1000, angle = frac(packed) * 6.2831853;
        const float pixelAngle = max(length(ddx(direction)), length(ddy(direction)));
        sky += NightStars(direction, angle, strength, pixelAngle);
    }
    [branch] if (weatherLightning.w > 0) sky += LightningFlash(direction, weatherLight.rgb) + LightningBolt(direction, max(length(ddx(direction)), length(ddy(direction))), weatherLight.rgb);
    return float4(StoreHDR(sky), 1);
}

// Dynamic reflection filtering reads a completed six-face capture, never the
// currently published cubemap. Each output mip approximates a GGX lobe.
float4 ProbeFilterPS(SkyInput input) : SV_TARGET
{
    float4 p=mul(float4(input.ndc,1,1),inverseViewProjection);
    float3 n=normalize(p.xyz/p.w);
    float3 up=abs(n.y)<.99?float3(0,1,0):float3(1,0,0);
    float3 tangent=normalize(cross(up,n)),bitangent=cross(n,tangent);
    float roughness=skyCameraPosition.w;
    float a=roughness*roughness;
    float3 sum=0; float total=0;
    [unroll] for(uint sample=0;sample<32;++sample)
    {
        float2 xi=float2((sample+.5)/32,reversebits(sample)*2.3283064365386963e-10);
        float phi=xi.x*6.28318531;
        float cosTheta=sqrt((1-xi.y)/(1+(a*a-1)*xi.y));
        float sinTheta=sqrt(saturate(1-cosTheta*cosTheta));
        float3 h=tangent*(cos(phi)*sinTheta)+bitangent*(sin(phi)*sinTheta)+n*cosTheta;
        float3 l=reflect(-n,h);
        float weight=saturate(dot(n,l));
        sum+=environmentMap.SampleLevel(environmentSampler,l,0).rgb*weight; total+=weight;
    }
    return float4(StoreHDR(sum/max(total,.00001)),1);
}

struct VertexInput
{
    float3 position : POSITION;
    float4 color : COLOR;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    uint4 joints : BLENDINDICES;float4 weights : BLENDWEIGHT;
    float4 tangent : TANGENT; // C-10 UV tangent, w = 0 when the mesh has none
    float3 morphPosition[12] : MORPHPOS;
    float3 morphNormal[12] : MORPHNORMAL;
    // Cloth (P5, characterPadding[0].x = 1): simulated part-space vertex; other draws bind their own vertices here.
    uint4 cloth : CLOTH; // xyz position bits, w octahedral normal 16:16 (previous positions: morphPosition[0] on cloth draws)
};

struct PixelInput
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
    float3 normal : NORMAL;
    float4 shadowPosition : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float3 worldPosition : TEXCOORD2;
    float4 previousPosition : TEXCOORD3;
    float4 currentPosition : TEXCOORD4;
    float4 tangent : TEXCOORD5; // world-space vertex tangent; w = 1 valid, 0 = use derivatives
};

float2 LeafBend(float height, float time)
{
    float h = max(height + 0.5,0);
    float phase = time * 1.7 + wind.w + h * 0.8;
    float wave = sin(phase) + 0.25 * sin(time * 4.3 + wind.w * 1.9);
    return wind.z * float2(h*h*wave, 2*h*wave + h*h*0.8*cos(phase));
}

float3 WindPosition(float3 position, float time)
{
    float bend = LeafBend(position.y,time).x;
    return position + float3(0.35*bend,0,bend);
}

PixelInput VSMain(VertexInput input)
{
    PixelInput output;
    float3 position = WindPosition(input.position,wind.x);
    float3 previous = WindPosition(input.position,wind.y);
    float3 normal = input.normal;
    [branch]if(dot(input.weights,float4(1,1,1,1))>0){[unroll]for(uint m=0;m<12;++m){float weight=morphWeights[m/4][m%4];position+=input.morphPosition[m]*weight;previous+=input.morphPosition[m]*previousMorphWeights[m/4][m%4];normal+=input.morphNormal[m]*weight;}}

    normal.y -= LeafBend(input.position.y,wind.x).y * (0.35*normal.x + normal.z);
    const bool cloth = characterPadding[0].x > 0;
    [branch] if(cloth){position=asfloat(input.cloth.xyz);previous=input.morphPosition[0]; /* cloth draws bind last step's positions in the morph slot */float2 o=float2(input.cloth.w&65535u,input.cloth.w>>16)/65535.0*2-1;float3 n=float3(o,1-abs(o.x)-abs(o.y));if(n.z<0)n.xy=(1-abs(n.yx))*(n.xy>=0?1:-1);normal=normalize(n);}
    else if(dot(input.weights,float4(1,1,1,1))>0){float3 skinned=0,old=0,n=0;[unroll]for(uint i=0;i<4;++i){if(input.weights[i]<=0)continue;skinned+=mul(float4(position,1),bones[input.joints[i]]).xyz*input.weights[i];old+=mul(float4(previous,1),previousBones[input.joints[i]]).xyz*input.weights[i];n+=mul(float4(normal,0),boneNormals[input.joints[i]]).xyz*input.weights[i];}position=skinned;previous=old;normal=dot(n,n)>1e-10?n*rsqrt(dot(n,n)):input.normal;}
    output.position = mul(float4(position,1), worldViewProjection);
    output.currentPosition = output.position;
    output.previousPosition = mul(float4(previous,1), previousWorldViewProjection);
    output.color = baseColor;
    output.uv = input.uv * textureSettings.xy;
    output.worldPosition = mul(float4(position,1),world).xyz;
    output.normal = mul(float4(normal,0),normalTransform).xyz;
    output.shadowPosition = mul(float4(position,1),worldLightViewProjection);
    // Skinned / morphed / wind-bent vertices move without their tangent: derivative frame there.
    const bool deformed = dot(input.weights,float4(1,1,1,1)) > 0 || wind.z > 0 || cloth;
    output.tangent = float4(mul(float4(input.tangent.xyz,0),world).xyz, deformed ? 0 : abs(input.tangent.w));
    return output;
}

// Textured projected decals (editor decal nodes, C-7): same data and blend as the RT renderer.
// rows map world to the unit decal box, the box projects along local -Y and fades towards its faces;
// local X / Z are U / V. Map slots: 2i albedo, 2i+1 normal, ~0 = none.
struct TexturedDecal { float4 rows[3]; float4 color, material; uint4 textures; float4 axisU, axisV; };
cbuffer TexturedDecals : register(b3)
{
    float4 texturedDecalCount;
    TexturedDecal texturedDecals[64];
};
// Fixed registers chosen by a switch (no dynamic resource indexing: GPU-based validation of an indexed
// array made every PSO far slower). Decals 0..15 can carry maps (2i albedo, 2i+1 normal).
#ifdef E999_D3D11
// D3D11: the decal map table moves to t36..t67.
Texture2D decalMap0 : register(t36);
Texture2D decalMap1 : register(t37);
Texture2D decalMap2 : register(t38);
Texture2D decalMap3 : register(t39);
Texture2D decalMap4 : register(t40);
Texture2D decalMap5 : register(t41);
Texture2D decalMap6 : register(t42);
Texture2D decalMap7 : register(t43);
Texture2D decalMap8 : register(t44);
Texture2D decalMap9 : register(t45);
Texture2D decalMap10 : register(t46);
Texture2D decalMap11 : register(t47);
Texture2D decalMap12 : register(t48);
Texture2D decalMap13 : register(t49);
Texture2D decalMap14 : register(t50);
Texture2D decalMap15 : register(t51);
Texture2D decalMap16 : register(t52);
Texture2D decalMap17 : register(t53);
Texture2D decalMap18 : register(t54);
Texture2D decalMap19 : register(t55);
Texture2D decalMap20 : register(t56);
Texture2D decalMap21 : register(t57);
Texture2D decalMap22 : register(t58);
Texture2D decalMap23 : register(t59);
Texture2D decalMap24 : register(t60);
Texture2D decalMap25 : register(t61);
Texture2D decalMap26 : register(t62);
Texture2D decalMap27 : register(t63);
Texture2D decalMap28 : register(t64);
Texture2D decalMap29 : register(t65);
Texture2D decalMap30 : register(t66);
Texture2D decalMap31 : register(t67);
#else
Texture2D decalMap0 : register(t0, space1);
Texture2D decalMap1 : register(t1, space1);
Texture2D decalMap2 : register(t2, space1);
Texture2D decalMap3 : register(t3, space1);
Texture2D decalMap4 : register(t4, space1);
Texture2D decalMap5 : register(t5, space1);
Texture2D decalMap6 : register(t6, space1);
Texture2D decalMap7 : register(t7, space1);
Texture2D decalMap8 : register(t8, space1);
Texture2D decalMap9 : register(t9, space1);
Texture2D decalMap10 : register(t10, space1);
Texture2D decalMap11 : register(t11, space1);
Texture2D decalMap12 : register(t12, space1);
Texture2D decalMap13 : register(t13, space1);
Texture2D decalMap14 : register(t14, space1);
Texture2D decalMap15 : register(t15, space1);
Texture2D decalMap16 : register(t16, space1);
Texture2D decalMap17 : register(t17, space1);
Texture2D decalMap18 : register(t18, space1);
Texture2D decalMap19 : register(t19, space1);
Texture2D decalMap20 : register(t20, space1);
Texture2D decalMap21 : register(t21, space1);
Texture2D decalMap22 : register(t22, space1);
Texture2D decalMap23 : register(t23, space1);
Texture2D decalMap24 : register(t24, space1);
Texture2D decalMap25 : register(t25, space1);
Texture2D decalMap26 : register(t26, space1);
Texture2D decalMap27 : register(t27, space1);
Texture2D decalMap28 : register(t28, space1);
Texture2D decalMap29 : register(t29, space1);
Texture2D decalMap30 : register(t30, space1);
Texture2D decalMap31 : register(t31, space1);
#endif
float4 SampleDecalMap(uint slot, float2 uv, float2 dx, float2 dy)
{
    [branch] switch (slot)
    {
    case 0: return decalMap0.SampleGrad(albedoSampler, uv, dx, dy);
    case 1: return decalMap1.SampleGrad(albedoSampler, uv, dx, dy);
    case 2: return decalMap2.SampleGrad(albedoSampler, uv, dx, dy);
    case 3: return decalMap3.SampleGrad(albedoSampler, uv, dx, dy);
    case 4: return decalMap4.SampleGrad(albedoSampler, uv, dx, dy);
    case 5: return decalMap5.SampleGrad(albedoSampler, uv, dx, dy);
    case 6: return decalMap6.SampleGrad(albedoSampler, uv, dx, dy);
    case 7: return decalMap7.SampleGrad(albedoSampler, uv, dx, dy);
    case 8: return decalMap8.SampleGrad(albedoSampler, uv, dx, dy);
    case 9: return decalMap9.SampleGrad(albedoSampler, uv, dx, dy);
    case 10: return decalMap10.SampleGrad(albedoSampler, uv, dx, dy);
    case 11: return decalMap11.SampleGrad(albedoSampler, uv, dx, dy);
    case 12: return decalMap12.SampleGrad(albedoSampler, uv, dx, dy);
    case 13: return decalMap13.SampleGrad(albedoSampler, uv, dx, dy);
    case 14: return decalMap14.SampleGrad(albedoSampler, uv, dx, dy);
    case 15: return decalMap15.SampleGrad(albedoSampler, uv, dx, dy);
    case 16: return decalMap16.SampleGrad(albedoSampler, uv, dx, dy);
    case 17: return decalMap17.SampleGrad(albedoSampler, uv, dx, dy);
    case 18: return decalMap18.SampleGrad(albedoSampler, uv, dx, dy);
    case 19: return decalMap19.SampleGrad(albedoSampler, uv, dx, dy);
    case 20: return decalMap20.SampleGrad(albedoSampler, uv, dx, dy);
    case 21: return decalMap21.SampleGrad(albedoSampler, uv, dx, dy);
    case 22: return decalMap22.SampleGrad(albedoSampler, uv, dx, dy);
    case 23: return decalMap23.SampleGrad(albedoSampler, uv, dx, dy);
    case 24: return decalMap24.SampleGrad(albedoSampler, uv, dx, dy);
    case 25: return decalMap25.SampleGrad(albedoSampler, uv, dx, dy);
    case 26: return decalMap26.SampleGrad(albedoSampler, uv, dx, dy);
    case 27: return decalMap27.SampleGrad(albedoSampler, uv, dx, dy);
    case 28: return decalMap28.SampleGrad(albedoSampler, uv, dx, dy);
    case 29: return decalMap29.SampleGrad(albedoSampler, uv, dx, dy);
    case 30: return decalMap30.SampleGrad(albedoSampler, uv, dx, dy);
    case 31: return decalMap31.SampleGrad(albedoSampler, uv, dx, dy);
    }
    return 1;
}
void ApplyTexturedDecals(float3 p, float3 geometricNormal, inout float3 color, inout float roughness, inout float metallic, inout float3 n)
{
    const uint count = (uint)texturedDecalCount.x;
    const float3 dpdx = ddx(p), dpdy = ddy(p);
    [loop] for (uint i = 0; i < count; ++i)
    {
        const TexturedDecal d = texturedDecals[i];
        const float3 local = float3(dot(d.rows[0], float4(p, 1)), dot(d.rows[1], float4(p, 1)), dot(d.rows[2], float4(p, 1)));
        if (any(abs(local) > .5)) continue;
        const float3 up = normalize(cross(d.axisV.xyz, d.axisU.xyz));
        const float facing = saturate(dot(geometricNormal, up) * 4);
        const float2 uv = float2(local.x + .5, .5 - local.z);
        const float2 uvDx = float2(dot(d.rows[0].xyz, dpdx), -dot(d.rows[2].xyz, dpdx)), uvDy = float2(dot(d.rows[0].xyz, dpdy), -dot(d.rows[2].xyz, dpdy));
        float4 albedo = d.color;
        [branch] if (d.textures.x != 0xffffffffu) albedo *= SampleDecalMap(d.textures.x, uv, uvDx, uvDy);
        const float a = saturate(albedo.a * facing * saturate((.5 - abs(local.y)) / d.material.w));
        if (a <= 0) continue;
        color = lerp(color, albedo.rgb, a);
        roughness = lerp(roughness, max(d.material.x, .045), a);
        metallic = lerp(metallic, d.material.y, a);
        [branch] if (d.textures.y != 0xffffffffu)
        {
            float3 m = SampleDecalMap(d.textures.y, uv, uvDx, uvDy).xyz * 2 - 1;
            m.xy *= d.material.z;
            const float3 t = normalize(d.axisU.xyz - n * dot(d.axisU.xyz, n)), b = cross(n, t);
            n = normalize(lerp(n, normalize(t * m.x - b * m.y + n * m.z), a));
        }
    }
}

// Shadow depth: position (wind, morphs, skinning as VSMain) and the alpha-mask inputs only.
struct ShadowInput
{
    float4 position : SV_POSITION;
    float alpha : COLOR;
    float2 uv : TEXCOORD1;
};
ShadowInput ShadowVS(VertexInput input)
{
    ShadowInput output;
    float3 position = WindPosition(input.position,wind.x);
    [branch] if (characterPadding[0].x > 0) position = asfloat(input.cloth.xyz);
    else if (dot(input.weights,float4(1,1,1,1))>0)
    {
        [unroll] for (uint m=0;m<12;++m) position+=input.morphPosition[m]*morphWeights[m/4][m%4];
        float3 skinned=0;
        [unroll] for (uint i=0;i<4;++i) { if (input.weights[i]<=0) continue; skinned+=mul(float4(position,1),bones[input.joints[i]]).xyz*input.weights[i]; }
        position=skinned;
    }
    output.position = mul(float4(position,1), worldViewProjection);
    output.alpha = baseColor.a;
    output.uv = input.uv * textureSettings.xy;
    return output;
}
// Alpha-masked casters only; opaque casters use a depth-only pipeline without a pixel shader.
void ShadowMaskPS(ShadowInput input)
{
    float alpha = input.alpha;
    if (((uint)textureSettings.z & 1u) != 0) alpha *= albedoTexture.Sample(albedoSampler, input.uv).a;
    clip(alpha - materialSettings.w);
}

// Percentage-closer soft shadows: a blocker search finds the mean caster depth, the sun disc's angle turns the
// caster-receiver distance into a penumbra width, and that width sets the filter radius (sharp at contact, soft far
// from the caster). Taps are a Vogel disc turned per pixel and frame (noise); TAA averages them.
float CascadeVisibility(float3 position, uint cascade, float noise)
{
    float4 shadowPosition = mul(float4(position,1), cascadeMatrices[cascade]);
    const float3 projected = shadowPosition.xyz / shadowPosition.w;
    const float2 uv = projected.xy * float2(0.5f, -0.5f) + 0.5f;
    if (projected.z <= 0 || projected.z >= 1 || any(uv < 0) || any(uv > 1))
        return 1;
    uint width, height;
    uint layers;
    shadowMap.GetDimensions(width, height, layers);
    const float2 texel = 1.0f / float2(width, height);
    const float4x4 m = cascadeMatrices[cascade];
    const float texelsPerMetre = length(float3(m[0][0], m[1][0], m[2][0])) * 0.5 * width;
    const float metresPerDepth = 1 / max(length(float3(m[0][2], m[1][2], m[2][2])), 1e-8);
    const float receiver = projected.z - 0.00004f;
    // Sun disc 0.53 degrees, widened 2x like the hybrid ray cone so the softening reads at a distance.
    const float spread = 0.0185;
    const float angle = noise * 6.2831853;
    const float2 turn = float2(cos(angle), sin(angle));
    const float searchTexels = clamp(6 * spread * texelsPerMetre, 1.5, 10); // casters up to ~6 m above the receiver
    float blockerDepth = 0, blockers = 0;
    [unroll] for (int i = 0; i < 12; ++i)
    {
        const float r = sqrt((i + 0.5) / 12), a = i * 2.39996323;
        const float2 o = float2(cos(a) * turn.x - sin(a) * turn.y, sin(a) * turn.x + cos(a) * turn.y) * r * searchTexels;
        const int2 t = clamp(int2((uv + o * texel) * float2(width, height)), int2(0, 0), int2(width, height) - 1);
        const float d = shadowMap.Load(int4(t, cascade, 0));
        if (d < receiver) { blockerDepth += d; blockers += 1; }
    }
    [branch] if (blockers <= 0) return 1;
    const float distance = (receiver - blockerDepth / blockers) * metresPerDepth;
    const float radius = clamp(distance * spread * 0.5 * texelsPerMetre, 1.25, 14);
    float visibility = 0;
    [unroll] for (int j = 0; j < 16; ++j)
    {
        const float r = sqrt((j + 0.5) / 16), a = j * 2.39996323 + 1.3;
        const float2 o = float2(cos(a) * turn.x - sin(a) * turn.y, sin(a) * turn.x + cos(a) * turn.y) * r * radius;
        visibility += shadowMap.SampleCmpLevelZero(shadowSampler, float3(uv + o * texel, cascade), receiver);
    }
    return visibility / 16;
}

uint CascadeIndex(float depth)
{
    return min((uint)(depth > cascadeSplits.x) + (uint)(depth > cascadeSplits.y) + (uint)(depth > cascadeSplits.z), 3u);
}

float ShadowVisibility(float3 position)
{
    const float4 clip = mul(float4(position,1),sceneViewProjection);
    float depth = clip.w;
    if (depth >= cascadeSplits.w) return 1;
    uint cascade = CascadeIndex(depth);
    float start = cascade == 0 ? 0.1 : cascadeSplits[cascade-1];
    float blend = smoothstep(lerp(start,cascadeSplits[cascade],0.85),cascadeSplits[cascade],depth);
    uint screenWidth, screenHeight;
    sceneDepth.GetDimensions(screenWidth, screenHeight);
    const float noise = HybridNoise((clip.xy / max(clip.w, 1e-4) * float2(0.5, -0.5) + 0.5) * float2(screenWidth, screenHeight), 3.7);
    float current = CascadeVisibility(position,cascade,noise);
    if (blend <= 0) return current;
    float next = cascade == 3 ? 1 : CascadeVisibility(position,min(cascade+1,3u),noise);
    return lerp(current,next,blend);
}

// Sun visibility of a shaded pixel: the cascades, times one ray toward the sun disc in the hybrid tier.
float SunShadow(float3 position, PixelInput input)
{
    float visibility = ShadowVisibility(position);
#ifdef E999_HYBRID
    [branch] if (HybridShadowsOn() && visibility > 0)
    {
        const float2 xi = float2(HybridNoise(input.position.xy, 0), HybridNoise(input.position.xy, 7.3));
        // 0.53 degree sun disc, widened 2x so contact hardening reads at a distance (TAA averages the jitter).
        const float3 direction = HybridCone(sunLight.xyz, 0.0093, xi);
        const float3 normal = normalize(input.normal);
        if (HybridHit(HybridOrigin(position, dot(normal, sunLight.xyz) < 0 ? -normal : normal, cameraPosition.xyz), direction, 10000, 2, true) >= 0)
            visibility = 0;
    }
#endif
    return visibility;
}

// Unit tangent / bitangent around n from the UVs (vertex tangent when present), like SurfaceNormal.
bool TangentFrame(PixelInput input,float3 n,out float3 t,out float3 b)
{
 t=float3(1,0,0);b=float3(0,0,1);const float3 dpdx=ddx(input.worldPosition),dpdy=ddy(input.worldPosition);const float2 duvdx=ddx(input.uv),duvdy=ddy(input.uv);const float det=duvdx.x*duvdy.y-duvdx.y*duvdy.x;if(abs(det)<1e-8)return false;
 float3 tangent=(dpdx*duvdy.y-dpdy*duvdx.y)/det;const float3 bitangent=(dpdy*duvdx.x-dpdx*duvdy.x)/det;if(input.tangent.w>.5&&dot(input.tangent.xyz,input.tangent.xyz)>1e-12)tangent=input.tangent.xyz;
 tangent-=n*dot(n,tangent);if(dot(tangent,tangent)<1e-8)return false;t=normalize(tangent);b=normalize(cross(n,t))*(dot(cross(n,t),bitangent)<0?-1:1);return true;
}
float3 SurfaceNormal(PixelInput input, uint flags)
{
    float3 n = normalize(input.normal);
    if ((flags & 2u) == 0 || materialSettings.z <= 0) return n;
    float3 dpdx = ddx(input.worldPosition);
    float3 dpdy = ddy(input.worldPosition);
    float2 duvdx = ddx(input.uv);
    float2 duvdy = ddy(input.uv);
    float determinant = duvdx.x * duvdy.y - duvdx.y * duvdy.x;
    if (abs(determinant) < 0.00000001f) return n;
    float3 tangent = (dpdx * duvdy.y - dpdy * duvdx.y) / determinant;
    float3 bitangent = (dpdy * duvdx.x - dpdx * duvdy.x) / determinant;
    // MikkTSpace / glTF vertex tangent when present; the bitangent sign still follows the UVs.
    if (input.tangent.w > .5 && dot(input.tangent.xyz, input.tangent.xyz) > 1e-12) tangent = input.tangent.xyz;
    tangent -= n * dot(n, tangent);
    if (dot(tangent, tangent) < 0.00000001f) return n;
    tangent = normalize(tangent);
    bitangent = normalize(cross(n, tangent)) * (dot(cross(n, tangent), bitangent) < 0 ? -1 : 1);
    float3 mapped = normalTexture.Sample(albedoSampler, input.uv).xyz * 2 - 1;
    mapped.xy *= materialSettings.z;
    float3 result = tangent * mapped.x + bitangent * mapped.y + n * mapped.z;
    return dot(result, result) > 0.00000001f ? normalize(result) : n;
}

// Parallax occlusion mapping: marches the view ray down through the height field in the
// surface's UV frame (8..32 layers, more at grazing angles), then interpolates between the
// last two layers. Depth and silhouettes are unchanged; only the shading UV moves.
float2 ParallaxUv(PixelInput input)
{
    float3 n = normalize(input.normal);
    float3 dpdx = ddx(input.worldPosition), dpdy = ddy(input.worldPosition);
    float2 duvdx = ddx(input.uv), duvdy = ddy(input.uv);
    float determinant = duvdx.x * duvdy.y - duvdx.y * duvdy.x;
    if (abs(determinant) < 1e-12f) return input.uv;
    float3 t = (dpdx * duvdy.y - dpdy * duvdx.y) / determinant, b = (dpdy * duvdx.x - dpdx * duvdy.x) / determinant;
    t -= n * dot(n, t); b -= n * dot(n, b);
    if (dot(t, t) < 1e-12f || dot(b, b) < 1e-12f) return input.uv;
    t = normalize(t); b = normalize(b);
    float3 v = normalize(cameraPosition.xyz - input.worldPosition);
    float vn = dot(v, n);
    if (vn <= 0) return input.uv;
    uint layers = (uint)lerp(32.0, 8.0, vn);
    float layer = 1.0 / layers;
    float2 delta = float2(dot(v, t), dot(v, b)) / max(vn, .2) * mapSettings.y * layer;
    float2 uv = input.uv;
    float depth = 0, surface = 1 - heightTexture.SampleGrad(albedoSampler, uv, duvdx, duvdy).r;
    if (surface <= 0) return uv;
    float previous = 0;
    [loop] for (uint i = 0; i < layers && depth < surface; ++i)
    {
        previous = surface - depth;
        uv -= delta; depth += layer;
        surface = 1 - heightTexture.SampleGrad(albedoSampler, uv, duvdx, duvdy).r;
    }
    // previous > 0: above the height field one layer back; after <= 0: below it now.
    float after = surface - depth;
    return uv + delta * saturate(after / min(after - previous, -1e-6f));
}

void ShadowPS(PixelInput input)
{
    uint flags = (uint)textureSettings.z;
    if ((flags & 16u) != 0)
    {
        float alpha = input.color.a;
        if ((flags & 1u) != 0) alpha *= albedoTexture.Sample(albedoSampler, input.uv).a;
        clip(alpha - materialSettings.w);
    }
}

float2 EncodeGeometryNormal(float3 n)
{
    n/=abs(n.x)+abs(n.y)+abs(n.z);
    return n.z>=0 ? n.xy : (1-abs(n.yx))*float2(n.x>=0 ? 1 : -1,n.y>=0 ? 1 : -1);
}
float3 DecodeGeometryNormal(float2 p)
{
    float3 n=float3(p,1-abs(p.x)-abs(p.y));
    float t=saturate(-n.z);
    n.xy+=float2(n.x>=0 ? -t : t,n.y>=0 ? -t : t);
    return normalize(n);
}
// Prepass geometry (R32G32_UINT, 8 bytes): x = view depth (float, top 24 bits) | object id bits 8..15,
// y = octahedral normal (12 + 12 bits) | object id bits 0..7. Object ids wrap to 1..65535 (0 = nothing drawn).
uint GeometryObjectId(float id)
{
    return id>0.5 ? (uint(id+0.5)-1)%65535u+1u : 0u;
}
uint2 PackGeometry(float3 n, float viewDepth, float id)
{
    const uint2 q=uint2(round(saturate(EncodeGeometryNormal(n)*0.5+0.5)*4095));
    const uint object=GeometryObjectId(id);
    return uint2((asuint(max(viewDepth,0))&0xFFFFFF00u)|(object>>8),(q.x<<20)|(q.y<<8)|(object&255u));
}
// The unpacked record: (octahedral normal, view depth, object id).
float4 LoadGeometry(int3 pixel)
{
    const uint2 g=aoGeometry.Load(pixel);
    return float4(float2(g.y>>20,(g.y>>8)&4095u)/4095*2-1,asfloat(g.x&0xFFFFFF00u),float(((g.x&255u)<<8)|(g.y&255u)));
}

float ComputeAmbientVisibility(float3 position, float3 n)
{
    uint width, height;
    sceneDepth.GetDimensions(width, height);
    float3 axis = abs(n.y) < 0.95 ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 tangent = normalize(cross(axis, n));
    float3 bitangent = cross(n, tangent);
    float blocked = 0;
    const float radius = 0.45;
    const uint sampleCount = (uint)aoKernelOptions.y;
    [loop]
    for (uint i = 0; i < sampleCount; ++i)
    {
        float4 kernel = aoKernel[i*(64/sampleCount)];
        [branch] if (aoKernelOptions.x < 0.5)
        {
            uint index=i*(64/sampleCount);
            float fraction = (index + 0.5) / 64.0;
            float angle = index * 2.39996323;
            float z = 0.15 + 0.85 * frac((index + 0.5) * 0.754877666);
            float r = sqrt(1 - z * z);
            kernel = float4(cos(angle)*r, sin(angle)*r, z, 0.15+0.85*sqrt(fraction));
        }
        float3 direction = tangent * kernel.x + bitangent * kernel.y + n * kernel.z;
        float3 samplePosition = position + n * 0.025 + direction * radius * kernel.w;
        float4 projected = mul(float4(samplePosition, 1), frameViewProjection);
        if (projected.w <= 0) continue;
        float3 ndc = projected.xyz / projected.w;
        float2 uv = ndc.xy * float2(0.5, -0.5) + 0.5;
        if (any(uv <= 0) || any(uv >= 1) || ndc.z <= 0 || ndc.z >= 1) continue;
        int2 pixel = min(int2(uv * float2(width, height)), int2(width - 1, height - 1));
        float depth = sceneDepth.Load(int3(pixel, 0));
        if (depth >= 1) continue;
        float2 sampleNdc = (float2(pixel) + 0.5) / float2(width, height) * float2(2, -2) + float2(-1, 1);
        float4 reconstructed = mul(float4(sampleNdc, depth, 1), inverseViewProjection);
        float3 delta = reconstructed.xyz / reconstructed.w - position;
        float distanceToSurface = length(delta);
        float hemisphere = smoothstep(0.025, 0.08, dot(delta, n));
        float3 sampleRay = normalize(samplePosition - skyCameraPosition.xyz);
        float separation = dot(samplePosition - reconstructed.xyz / reconstructed.w, sampleRay);
        float occlusion = smoothstep(0.01, 0.08, separation);
        blocked += occlusion * hemisphere * (1 - smoothstep(radius * 0.35, radius, distanceToSurface));
    }
    return saturate(1 - blocked / sampleCount * 1.5);
}

float GtaoVisibility(float3 p, float3 normal, int2 pixel, uint2 size, float depth)
{
    float3 view = normalize(skyCameraPosition.xyz-p);
    uint slices=aoKernelOptions.y>=32 ? 4 : 2;
    uint steps=aoKernelOptions.y>=64 ? 8 : 4;
    float visibility=0;
    // 1.5 m: the old 0.65 m only darkened creases; under machines, between pillars and along wall feet the
    // scene stayed flat (AO debug mean 0.94 on Zero Day, 2026-12-05).
    const float radius=1.5;
    float2 centerNdc=(float2(pixel)+.5)/float2(size)*float2(2,-2)+float2(-1,1);
    [loop] for (uint slice=0;slice<slices;++slice)
    {
        float2 screenDirection=aoKernel[slice].xy;
        float4 q=mul(float4(centerNdc+screenDirection/float2(size)*float2(2,-2),depth,1),inverseViewProjection);
        float3 direction=normalize(q.xyz/q.w-p);
        float3 axis=normalize(cross(direction,view));
        float3 tangent=normalize(cross(view,axis));
        float3 projectedNormal=normal-axis*dot(normal,axis);
        float normalLength=length(projectedNormal);
        float normalSin=dot(projectedNormal,tangent);
        float normalCos=dot(projectedNormal,view);
        float2 low=float2(-normalSin,normalSin)/max(normalLength,0.00001);
        float2 horizon=low;
        float4 offsetClip=mul(float4(p+tangent*radius,1),frameViewProjection);
        float2 offsetNdc=offsetClip.xy/max(offsetClip.w,.001)-centerNdc;
        float radiusPixels=clamp(length(offsetNdc*float2(size)*.5),2,160);
        [loop] for (uint step=0;step<steps;++step)
        {
            float fraction=(step+aoKernel[slice].z)/steps;
            float2 offset=screenDirection*max(1.0,radiusPixels*fraction*fraction);
            [unroll] for (uint side=0;side<2;++side)
            {
                int2 samplePixel=int2(round(float2(pixel)+offset*(side==0?1:-1)));
                if (any(samplePixel<0) || any(samplePixel>=int2(size))) continue;
                float sampleDepth=sceneDepth.Load(int3(samplePixel,0));
                if (sampleDepth>=1) continue;
                float2 ndc=(float2(samplePixel)+.5)/float2(size)*float2(2,-2)+float2(-1,1);
                float4 reconstructed=mul(float4(ndc,sampleDepth,1),inverseViewProjection);
                float3 delta=reconstructed.xyz/reconstructed.w-p;
                float distance=length(delta);
                float falloff=1-smoothstep(radius*.25,radius,distance);
                float cosine=dot(delta,view)/max(distance,.0001);
                // Fade distant horizons toward the unoccluded hemisphere.
                if(side==0) horizon.x=max(horizon.x,lerp(low.x,cosine,falloff));
                else horizon.y=max(horizon.y,lerp(low.y,cosine,falloff));
            }
        }
        [branch] if(normalCos>=0)
        {
            float2 c=clamp(horizon,-1,1);
            float h0=-acos(c.y), h1=acos(c.x);
            float2 s=sqrt(max(1-c*c,0));
            float sumCos2=2*dot(c,c)-2;
            float sumSin2=2*(c.x*s.x-c.y*s.y);
            visibility+=(2*normalCos+2*(h0+h1)*normalSin-sumCos2*normalCos-sumSin2*normalSin)*.25;
        }
        else
        {
            float normalAngle=atan2(normalSin,normalCos);
            float h0=normalAngle+clamp(-acos(clamp(horizon.y,-1,1))-normalAngle,-1.57079633,1.57079633);
            float h1=normalAngle+clamp(acos(clamp(horizon.x,-1,1))-normalAngle,-1.57079633,1.57079633);
            float integral=(2*cos(normalAngle)+2*(h0+h1)*sin(normalAngle)-cos(2*h0-normalAngle)-cos(2*h1-normalAngle))*.25;
            visibility+=normalLength*integral;
        }
    }
    // Slightly deeper contact (x^1.5): GTAO's cosine-weighted visibility alone reads faint next to RT's occlusion.
    return pow(saturate(visibility/slices),1.5);
}

float SsaoPS(SkyInput input) : SV_TARGET
{
    uint fullWidth,fullHeight;
    sceneDepth.GetDimensions(fullWidth,fullHeight);
    int2 pixel = min(int2(input.position.xy)*2+1,int2(fullWidth,fullHeight)-1);
    float4 geometry = LoadGeometry(int3(pixel,0));
    if (geometry.w <= 0) return 1;
    uint width, height;
    sceneDepth.GetDimensions(width,height);
    float2 ndc = (float2(pixel)+0.5)/float2(width,height)*float2(2,-2)+float2(-1,1);
    float4 position = mul(float4(ndc,sceneDepth.Load(int3(pixel,0)),1),inverseViewProjection);
    float3 p=position.xyz/position.w,n=DecodeGeometryNormal(geometry.xy);
#ifdef E999_HYBRID
    // Ray traced AO: four cosine-weighted rays of hybridOptions.y metres; a hit at distance t occludes by 1 - t / radius,
    // deepened like GTAO (x^1.5) so the hybrid tier keeps the raster look.
    [branch] if (hybridOptions.y > 0)
    {
        if (dot(n, skyCameraPosition.xyz - p) < 0) n = -n;
        const float3 origin = HybridOrigin(p, n, skyCameraPosition.xyz);
        const float3 t = normalize(cross(n, abs(n.y) < 0.99 ? float3(0, 1, 0) : float3(1, 0, 0))), b = cross(n, t);
        float occlusion = 0;
        [unroll] for (uint i = 0; i < 4; ++i)
        {
            const float u = frac(HybridNoise(float2(pixel), 3.1 * i) + i * 0.25), v = frac(HybridNoise(float2(pixel).yx, 5.7 + 1.3 * i) + i * 0.618);
            const float r = sqrt(u), a = 6.2831853 * v;
            const float3 direction = normalize(t * (r * cos(a)) + b * (r * sin(a)) + n * sqrt(max(1 - u, 0)));
            const float hit = HybridHit(origin, direction, hybridOptions.y, 1, false);
            if (hit >= 0) occlusion += 1 - hit / hybridOptions.y;
        }
        return pow(saturate(1 - occlusion * 0.25), 1.5);
    }
#endif
    if (aoKernelOptions.w>.5) return GtaoVisibility(p,n,pixel,uint2(width,height),sceneDepth.Load(int3(pixel,0)));
    return ComputeAmbientVisibility(p,n);
}

float SsaoBlurPS(SkyInput input) : SV_TARGET
{
    int2 pixel = int2(input.position.xy);
    uint fullWidth,fullHeight;
    aoGeometry.GetDimensions(fullWidth,fullHeight);
    int2 fullLimit=int2(fullWidth,fullHeight)-1;
    float4 center = LoadGeometry(int3(min(pixel*2+1,fullLimit),0));
    if (center.w <= 0) return 1;
    uint width,height;
    aoRaw.GetDimensions(width,height);
    float sum = 0, weightSum = 0;
    [unroll] for (int y=-2;y<=2;++y)
    [unroll] for (int x=-2;x<=2;++x)
    {
        if (aoKernelOptions.y <= 16 && (abs(x)>1 || abs(y)>1)) continue;
        int2 q = clamp(pixel+int2(x,y),int2(0,0),int2(width-1,height-1));
        float4 neighbor = LoadGeometry(int3(min(q*2+1,fullLimit),0));
        float normalWeight=saturate(dot(DecodeGeometryNormal(center.xy),DecodeGeometryNormal(neighbor.xy)));
        normalWeight*=normalWeight;
        normalWeight*=normalWeight;
        normalWeight*=normalWeight;
        normalWeight*=normalWeight;
        float weight = exp(-0.5*(x*x+y*y)) * exp(-abs(neighbor.z-center.z)/0.05)
            * normalWeight * (neighbor.w > 0 ? 1 : 0);
        sum += aoRaw.Load(int3(q,0))*weight;
        weightSum += weight;
    }
    return sum/max(weightSum,0.00001);
}

float4 SsaoDebugPS(SkyInput input) : SV_TARGET
{
    float value = aoFiltered.Load(int3(int2(input.position.xy)/2,0));
    return float4(value,value,value,1);
}

float AmbientVisibility(PixelInput input, float3 n)
{
    if (textureSettings.w < 0.5) return 1;
    uint width,height,fullWidth,fullHeight;
    aoFiltered.GetDimensions(width,height);
    aoGeometry.GetDimensions(fullWidth,fullHeight);
    float2 p=(input.position.xy-1.5)*0.5;
    int2 base=int2(floor(p)); float2 blend=frac(p);
    float sum=0,weightSum=0;
    [unroll] for (int y=0;y<2;++y)
    [unroll] for (int x=0;x<2;++x)
    {
        int2 q=clamp(base+int2(x,y),int2(0,0),int2(width,height)-1);
        float4 geometry=LoadGeometry(int3(min(q*2+1,int2(fullWidth,fullHeight)-1),0));
        float agreement=abs(geometry.z-input.currentPosition.w)/max(0.025,input.currentPosition.w*0.01);
        float normalWeight=saturate(dot(DecodeGeometryNormal(geometry.xy),n));
        normalWeight*=normalWeight;
        normalWeight*=normalWeight;
        float weight=(x ? blend.x : 1-blend.x)*(y ? blend.y : 1-blend.y)
            * saturate(1-agreement) * normalWeight;
        sum+=aoFiltered.Load(int3(q,0))*weight; weightSum+=weight;
    }
    return weightSum>0.01 ? sum/weightSum : 1;
}

bool SsrDepth(float4 projected, out float2 uv, out float gap)
{
    uv = projected.xy / max(projected.w, 0.0001) * float2(0.5,-0.5) + 0.5;
    gap = 0;
    if (projected.w <= 0 || projected.z <= 0 || projected.z >= projected.w || any(uv <= 0) || any(uv >= 1)) return false;
    uint width, height;
    sceneDepth.GetDimensions(width,height);
    float2 samplePosition = uv * float2(width,height) - 0.5;
    int2 basePixel = int2(floor(samplePosition));
    float2 blend = frac(samplePosition);
    int2 limit=int2(width-1,height-1);
    float4 depths=float4(sceneDepth.Load(int3(clamp(basePixel,int2(0,0),limit),0)),
        sceneDepth.Load(int3(clamp(basePixel+int2(1,0),int2(0,0),limit),0)),
        sceneDepth.Load(int3(clamp(basePixel+int2(0,1),int2(0,0),limit),0)),
        sceneDepth.Load(int3(clamp(basePixel+int2(1,1),int2(0,0),limit),0)));
    float2 ndc = uv * float2(2,-2) + float2(-1,1);
    float nearestDepth = blend.y>=0.5 ? (blend.x>=0.5 ? depths.w : depths.z) : (blend.x>=0.5 ? depths.y : depths.x);
    if (nearestDepth >= 1) return false;
    float minDepth=min(min(depths.x,depths.y),min(depths.z,depths.w));
    float maxDepth=max(max(depths.x,depths.y),max(depths.z,depths.w));
    // Projecting an inverse-projected point back gives clip W = 1 / world W.
    // Only the inverse matrix's W column is needed for linear depth.
    float baseW=ndc.x*inverseViewProjection[0][3]+ndc.y*inverseViewProjection[1][3]+inverseViewProjection[3][3];
    float depthW=inverseViewProjection[2][3];
    float nearZ=rcp(baseW+minDepth*depthW);
    float farZ=rcp(baseW+maxDepth*depthW);
    bool continuous=maxDepth<1 && abs(farZ-nearZ)<max(0.05,nearZ*0.005);
    float depth=continuous ? lerp(lerp(depths.x,depths.y,blend.x),lerp(depths.z,depths.w,blend.x),blend.y) : nearestDepth;
    gap = projected.w - rcp(baseW+depth*depthW);
    return true;
}

float3 ReflectionSurfacePosition(int2 pixel, uint2 size)
{
    pixel = clamp(pixel,int2(0,0),int2(size)-1);
    float depth = sceneDepth.Load(int3(pixel,0));
    float2 ndc = (float2(pixel)+0.5)/float2(size)*float2(2,-2)+float2(-1,1);
    float4 position = mul(float4(ndc,depth,1),inverseViewProjection);
    return position.xyz/position.w;
}

// Full-screen pass (SsrComposePS): frame constants only (b1 camera, b2 frameViewProjection), never the per-object b0.
// selfObject: the surface's object id (0 = no self-hit test).
// Colour of a reflection hit at hitUv (distance along the ray), blurred by roughness and validated against the depth
// buffer; confidence is the caller's weight. Shared by the screen march and the hybrid RT trace.
float4 ReflectionGather(float3 position, float3 normal, float3 ray, float roughness, float2 hitUv, float high, float selfObject, float confidence)
{
    uint width,height;
    sceneColor.GetDimensions(width,height);
    int2 hitPixel = min(int2(hitUv*float2(width,height)),int2(width-1,height-1));
    float4 hitGeometry=LoadGeometry(int3(hitPixel,0));
    float hitObject=hitGeometry.w;
    if (selfObject>0 && abs(hitObject-selfObject)<0.5) return 0;
    float3 surface = ReflectionSurfacePosition(hitPixel,uint2(width,height));
    confidence *= smoothstep(0.02,0.08,dot(surface-position,normal));
    // Use the rasterized surface normal instead of differencing
    // depth across silhouettes and reconstructing four positions.
    float3 hitNormal = DecodeGeometryNormal(hitGeometry.xy);
    // skyCameraPosition (b1): b0 is undefined in the full-screen pass after ExecuteIndirect.
    if (dot(hitNormal,skyCameraPosition.xyz-surface)<0) hitNormal=-hitNormal;
    confidence *= smoothstep(0.05,0.3,-dot(hitNormal,ray));
    float hitViewDepth=hitGeometry.z;
    float projectionScale=length(float3(frameViewProjection[0][0],frameViewProjection[1][0],frameViewProjection[2][0]));
    float radius=clamp(roughness*roughness*high*projectionScale*width*0.5/max(hitViewDepth,0.1),0.75,32);
    const float2 offsets[9]={float2(0,0),float2(1,0),float2(-1,0),float2(0,1),float2(0,-1),
        float2(0.707,0.707),float2(-0.707,0.707),float2(0.707,-0.707),float2(-0.707,-0.707)};
    float3 color=0;
    float acceptedWeight=0;
    [unroll] for(int tap=0;tap<9;++tap)
    {
        float2 sampleUv=hitUv+offsets[tap]*radius/float2(width,height);
        int2 pixel=clamp(int2(sampleUv*float2(width,height)),int2(0,0),int2(width-1,height-1));
        float3 tapPosition=ReflectionSurfacePosition(pixel,uint2(width,height));
        float weight=(tap==0 ? 2.0 : 1.0)*(1-smoothstep(0.03,0.15,abs(dot(tapPosition-surface,hitNormal))));
        weight*=all(sampleUv>0) && all(sampleUv<1) ? 1 : 0;
        // A moving/jittered ray should not jump between nearest texels.
        color+=sceneColor.SampleLevel(environmentSampler,saturate(sampleUv),0).rgb*weight;
        acceptedWeight+=weight;
    }
    color/=max(acceptedWeight,0.00001);
    confidence*=smoothstep(0.3,0.95,acceptedWeight/10);
    float centerZ=hitGeometry.z;
    float depthStability=1;
    [unroll] for(int axis=0;axis<2;++axis)
    {
        int2 offset=axis==0 ? int2(1,0) : int2(0,1);
        int2 a=clamp(hitPixel+offset,int2(0,0),int2(width-1,height-1));
        int2 b=clamp(hitPixel-offset,int2(0,0),int2(width-1,height-1));
        float za=LoadGeometry(int3(a,0)).z;
        float zb=LoadGeometry(int3(b,0)).z;
        float discontinuity=max(abs(za-centerZ),abs(zb-centerZ));
        depthStability*=1-smoothstep(0.03,0.15,discontinuity);
    }
    confidence *= depthStability;
    return float4(color,confidence);
}
float4 ScreenReflection(float3 position, float3 normal, float3 ray, float roughness, float surfaceFacing, float selfObject)
{
    float forwardConfidence = smoothstep(0.0, 0.2, dot(ray, normalize(position - skyCameraPosition.xyz)));
    // This facing range is rejected by the final SSR blend as well.
    // Reject before marching instead of doing a full search for zero weight.
    if (roughness >= 0.65 || forwardConfidence <= 0 || surfaceFacing<=0.02) return 0;
    float3 start = position + normal * 0.035;
    float4 projectedStart=mul(float4(start,1),frameViewProjection);
    float4 projectedRay=mul(float4(ray,0),frameViewProjection);
    float previousDistance = 0.08;
    float2 previousUv;
    float previousGap;
    bool previousValid = SsrDepth(projectedStart + projectedRay * previousDistance, previousUv, previousGap);
    float distance = previousDistance;
    [loop]
    for (int step = 0; step < (int)aoKernelOptions.z; ++step)
    {
        distance += aoKernelOptions.z < 72 ? 0.08+distance*0.06 : 0.06+distance*0.045;
        float2 uv;
        float gap;
        bool valid = SsrDepth(projectedStart + projectedRay * distance, uv, gap);
        if (any(uv <= 0) || any(uv >= 1)) break;
        float previousRayDepth = projectedStart.w+projectedRay.w*previousDistance;
        float rayDepth = projectedStart.w+projectedRay.w*distance;
        float surfaceJump = abs((rayDepth-gap)-(previousRayDepth-previousGap));
        bool continuousSurface = surfaceJump < 0.04 + abs(rayDepth-previousRayDepth)*2;
        if (valid && previousValid && continuousSurface && previousGap < 0 && gap >= 0)
        {
            float low = previousDistance, high = distance;
            [unroll]
            for (int refine = 0; refine < 5; ++refine)
            {
                float middle = (low + high) * 0.5;
                float2 refineUv; float refineGap;
                bool refineValid = SsrDepth(projectedStart + projectedRay * middle, refineUv, refineGap);
                if (refineValid && refineGap >= 0) high = middle;
                else low = middle;
            }
            float2 hitUv; float hitGap;
            if (SsrDepth(projectedStart + projectedRay * high, hitUv, hitGap) && hitGap >= 0 && hitGap < 0.15 && high > 0.15)
            {
                float edge = min(min(hitUv.x,hitUv.y),min(1-hitUv.x,1-hitUv.y));
                float confidence = forwardConfidence * smoothstep(0,0.15,edge) * (1-smoothstep(0.02,0.15,hitGap)) * (1-smoothstep(0.35,0.65,roughness))
                    * (1-smoothstep(8,16,high));
                return ReflectionGather(position,normal,ray,roughness,hitUv,high,selfObject,confidence);
            }
        }
        previousDistance = distance; previousGap = gap; previousValid = valid;
    }
    return 0;
}

float3 ThinTransmission(float3 albedo, float metallic, float3 normal, float3 viewDirection, float3 lightDirection)
{
    float backLighting = saturate(dot(-normal,lightDirection));
    float forwardScattering = 0.5 + 0.5 * pow(saturate(dot(-lightDirection,viewDirection)),4);
    return albedo * subsurface.rgb * subsurface.a * (1-metallic) * backLighting * forwardScattering / 3.14159265;
}

float3 HairHighlight(float3 albedo,float roughness,float3 strand,float3 n,float3 v,float3 l,float strength)
{
 float3 halfVector=v+l;float3 h=halfVector*rsqrt(max(dot(halfVector,halfVector),1e-8));float exponent=clamp(2/max(roughness*roughness,.01),8,160);
 float3 t1=normalize(strand+n*.15),t2=normalize(strand-n*.2);
 float primary=pow(saturate(1-dot(t1,h)*dot(t1,h)),exponent)*sqrt(exponent/(2*3.14159265));
 float secondary=pow(saturate(1-dot(t2,h)*dot(t2,h)),exponent*.4)*sqrt(exponent*.4/(2*3.14159265));
 // Shifted reflection and tinted internal scattering, filtered by pixel roughness.
 float rim=saturate(dot(-n,l));float forward=pow(saturate(dot(-l,v)),5);
 float3 transmission=sqrt(saturate(albedo))*(.025*rim+.035*rim*forward);
 return strength*((primary*.025+secondary*.04*sqrt(saturate(albedo)))*saturate(dot(n,l))+transmission);
}

// Screen-space reflection inputs written by the opaque pass (SV_Target1..3) for the full-screen SsrComposePS, which
// replaced a second draw of every opaque object (2026-12-08: that pass was ~half of Zero Day's raster GPU time).
// a: shading normal (octahedral xy), roughness as the reflection pass saw it, 1 when the self-hit test applies.
// weight: what one unit of reflected radiance adds here, (f0 * brdf.x + brdf.y) * ambient visibility; 0 = no SSR.
// base: the environment reflection the opaque pass used, which a screen hit replaces.
struct ReflectionInputs { float4 a; float3 weight, base; };
// projectedDecals: compile-time switch (literal at every call) so the decal loop exists only in the
// *Decals entry points, which the renderer builds the first time a scene has projected decals.
float4 ShadeSurface(PixelInput input, bool frontFace, bool fastPass, out ReflectionInputs reflection, bool projectedDecals = false)
{
    reflection.a = float4(0, 0, 1, 0); reflection.weight = 0; reflection.base = 0;
    // LESS_EQUAL reuses prepass depth; the prepass owner preserves strict
    // first-surface behavior for exactly coplanar overlapping objects.
    [branch] if (((uint)textureSettings.z & 512u)!=0)
    {
        if(abs(LoadGeometry(int3(int2(input.position.xy),0)).w-float(GeometryObjectId(abs(emissive.w))))>0.5) discard;
    }
    uint flags = (uint)textureSettings.z;
    [branch] if ((flags & 16384u) != 0) input.uv = ParallaxUv(input);
    float4 color = input.color;
    if ((flags & 1u) != 0) color *= albedoTexture.Sample(albedoSampler, input.uv);
    if ((flags & 16u) != 0) clip(color.a - materialSettings.w);
    float roughness = materialSettings.x;
    float metallic = materialSettings.y;
    if ((flags & 4u) != 0) roughness *= roughnessTexture.Sample(albedoSampler, input.uv).r;
    if ((flags & 8u) != 0) metallic *= metallicTexture.Sample(albedoSampler, input.uv).r;
    if ((flags & 128u)!=0)
    {
        float3 positionDx=ddx(input.worldPosition),positionDy=ddy(input.worldPosition);
        [loop] for(uint decal=0;decal<(uint)decalCount.x;++decal)
        {
            ProjectedDecal d=decals[decal];
            float3 p=mul(float4(input.worldPosition,1),d.worldToDecal).xyz;
            if (any(abs(p)>.5)) continue;
            float2 uv=p.xz;
            float2 uvDx=mul(float4(positionDx,0),d.worldToDecal).xz;
            float2 uvDy=mul(float4(positionDy,0),d.worldToDecal).xz;
            float edge=max(dot(abs(uvDx)+abs(uvDy),float2(1,1)),.002);
            float coverage=1;
            if (d.settings.z<.5) coverage=1-smoothstep(.42-edge,.42+edge,length(uv));
            else if (d.settings.z<1.5) coverage=1-smoothstep(.07-edge,.07+edge,abs(uv.x));
            else coverage=1-smoothstep(.012-edge,.012+edge,abs(uv.x-.08*sin(uv.y*29)-.025*sin(uv.y*71)));
            coverage*=saturate(dot(normalize(input.normal),normalize(d.worldToDecal._12_22_32)))*d.color.a;
            color.rgb=lerp(color.rgb,d.color.rgb,saturate(coverage));
            roughness=lerp(roughness,d.settings.x,saturate(coverage));
            metallic=lerp(metallic,d.settings.y,saturate(coverage));
        }
    }
    roughness = clamp(roughness, 0.045f, 1);
    metallic = saturate(metallic);
    // Surfaces that never take screen reflections (rough, or reflecting their own local probe).
    const bool screenReflective = roughness < 0.65 && (flags & 64u) == 0;
    float3 n = SurfaceNormal(input, flags);
    // Faces whose authored normals point away from the side being seen (a one-sided ceiling with normals towards the
    // roof) are shaded from the visible side, as RT does (PureRt flips n against the ray): otherwise the ceiling was
    // lit by the sun and the sky above it. The winding flip covers double-sided faces; this covers wrong normals.
    const float3 toEye = normalize(cameraPosition.xyz - input.worldPosition);
    // -0.2 keeps smooth silhouettes (interpolated normals slightly past 90 degrees) unflipped.
    const float facing = (frontFace ? 1 : -1) * (dot(normalize(input.normal) * (frontFace ? 1 : -1), toEye) < -0.2 ? -1 : 1);
    n *= facing;
    [branch] if (characterPadding[5].x > .5) n = DetailNormal(n, input.worldPosition, input.uv, characterPadding[5]);
    // Authored detail map (tiled characterPadding[7].z times, strength .w) and wrinkle map (base UVs, weight characterPadding[5].w).
    const uint layerMaps=(uint)characterPadding[1].w;
    [branch] if ((layerMaps & 24u) != 0)
    {
        float3 t, b;
        if (TangentFrame(input, n, t, b))
        {
            if ((layerMaps & 8u) != 0) { float3 m = detailTexture.Sample(albedoSampler, input.uv * characterPadding[7].z).xyz * 2 - 1; m.xy *= characterPadding[7].w; n = normalize(t * m.x + b * m.y + n * max(m.z, .05)); }
            if ((layerMaps & 16u) != 0 && characterPadding[5].w > 0) { float3 m = wrinkleTexture.Sample(albedoSampler, input.uv).xyz * 2 - 1; m.xy *= characterPadding[5].w; n = normalize(t * m.x + b * m.y + n * max(m.z, .05)); }
        }
    }
    [branch] if (projectedDecals && texturedDecalCount.x > 0)
        ApplyTexturedDecals(input.worldPosition, normalize(input.normal) * (frontFace ? 1 : -1), color.rgb, roughness, metallic, n);
    [branch] if (weatherOptions.x > 0 || weatherOptions.y > 0 || waterOptions.y > 0)
    {
        const float3 up = normalize(input.normal) * (frontFace ? 1 : -1);
        WeatherSurface(input.worldPosition, up, weatherOptions.x > 0 || weatherOptions.y > 0 ? RasterRainOpen(input.worldPosition + up * .02) : 0, weatherOptions, weatherFall.z, color.rgb, roughness, metallic, n);
    }
    [branch] if (stainOptions.x > 0) SurfaceStains(input.worldPosition, color.rgb, roughness, metallic);
    float3 normalDx = ddx(n), normalDy = ddy(n);
    // Filter the GGX slope variance (alpha squared = roughness to the fourth).
    // Filtering perceptual roughness squared underestimates narrow highlights.
    float normalVariance = 0.5 * (dot(normalDx,normalDx) + dot(normalDy,normalDy));
    float filteredAlpha2 = min(2.0 * normalVariance, 0.04);
    roughness = pow(saturate(pow(roughness,4) + filteredAlpha2),0.25);
    float3 toCamera = cameraPosition.xyz - input.worldPosition;
    float3 v = toCamera * rsqrt(max(dot(toCamera, toCamera), 0.00000001f));
    reflection.a = float4(EncodeGeometryNormal(n), roughness, emissive.w > 0 ? 1 : 0);
    uint characterType=(flags&1024u)!=0?(uint)characterSettings.x:0;
    float3 strand=0;[branch]if(characterType==3||(characterType==4&&characterPadding[0].w>0)){float3 dpdx=ddx(input.worldPosition),dpdy=ddy(input.worldPosition);float2 duvdx=ddx(input.uv),duvdy=ddy(input.uv);strand=dpdy*duvdx.x-dpdx*duvdy.x;strand-=n*dot(strand,n);if(dot(strand,strand)<1e-8)strand=cross(n,abs(n.y)<.95?float3(0,1,0):float3(1,0,0));strand=normalize(strand);}
    if(characterType==2){roughness=pow(saturate(lerp(pow(roughness,4),pow(.06,4),characterSettings.z)+filteredAlpha2),.25);metallic=0;}
    if(characterType==1)metallic=0;
    // Layer lobes for generic materials: clear coat, sheen and anisotropy factors x their maps (E999 v9).
    [branch] if (characterType == 0 && (characterPadding[6].x > 0 || characterPadding[6].w != 0 || characterPadding[7].x > 0))
    {
        float coatRoughness = characterPadding[6].y, sheenRoughness = characterPadding[6].z;gCoat = characterPadding[6].x;
        if ((layerMaps & 1u) != 0) { const float4 c = coatTexture.Sample(albedoSampler, input.uv); gCoat *= c.r; coatRoughness *= c.g;
            float3 ct, cb; if ((layerMaps & 32u) != 0 && gCoat > 0 && TangentFrame(input, n, ct, cb)) { const float2 m = c.ba * 2 - 1; gCoatN = normalize(ct * m.x + cb * m.y + n * sqrt(saturate(1 - dot(m, m)))); } }
        gCoatAlpha = max(coatRoughness * coatRoughness, .002);
        const uint sheenBits = asuint(characterPadding[6].w); gSheen = float3(sheenBits & 255u, (sheenBits >> 8) & 255u, (sheenBits >> 16) & 255u) / 255;
        if ((layerMaps & 2u) != 0) { const float4 s = sheenTexture.Sample(albedoSampler, input.uv); gSheen *= s.rgb; sheenRoughness *= s.a; }
        gSheenAlpha = max(sheenRoughness * sheenRoughness, .005);
        gAniso = characterPadding[7].x; float2 direction = float2(1, 0);
        if ((layerMaps & 4u) != 0) { const float3 a = anisotropyTexture.Sample(albedoSampler, input.uv).rgb; direction = a.rg * 2 - 1; gAniso *= a.b; }
        float3 t, b;
        if (gAniso > 0 && TangentFrame(input, n, t, b))
        {
            const float c = cos(characterPadding[7].y), s = sin(characterPadding[7].y); direction = float2(c * direction.x - s * direction.y, s * direction.x + c * direction.y);
            gAnisoT = t * direction.x + b * direction.y; gAnisoT = dot(gAnisoT, gAnisoT) > 1e-8 ? normalize(gAnisoT) : t; gAnisoB = cross(n, gAnisoT);
        }
        else gAniso = 0;
    }
    float3 l = sunLight.xyz;
    float ndv = saturate(dot(n, v));
    // Sheer fabric (kind 5, stockings): the skin underneath (characterPadding[1].rgb) shows through where the fabric faces
    // the eye; at grazing angles the yarn overlaps and the fabric colour takes over (opacity at facing = characterSettings.y).
    float3 sheerFabric=color.rgb;if(characterType==5){float opacity=lerp(characterSettings.y,1,pow(1-ndv,2.5));color.rgb=lerp(characterPadding[1].rgb*(1-.5*opacity),color.rgb,opacity);} // the skin is seen through, darkened by the fibres
    float dielectric=characterType==2?.025:characterType==1?.028:.04;float3 f0 = lerp(float3(dielectric,dielectric,dielectric), color.rgb, metallic);
    float3 geometricNormal = normalize(input.normal) * facing;
    float3 direct = 0;
    {
    [branch] if (!fastPass && cascadeOptions.z > 0)
    {
    const float sunVisibility = SunShadow(input.worldPosition, input);
    direct = EvaluateCharacter(color.rgb, roughness, metallic, n, v, l,dielectric,characterType,characterType==1?characterSettings.y:characterType==4?(characterPadding[0].z>0?-1:max(characterSettings.z,.001)):0)
        * 3.0 * cascadeOptions.z * sunTint.rgb * (characterType==4&&characterPadding[0].z>0 ? ToonFaceLight(input.worldPosition,l,input.uv) : characterType==4 ? smoothstep(.35,.65,sunVisibility) : sunVisibility); // toon: cel shadow edge
    if(characterType==4&&characterPadding[0].w>0)direct+=ToonAngelRing(color.rgb,strand,n,v,l)*3.0*cascadeOptions.z*sunTint.rgb*sunVisibility;
    if(characterType==3)direct+=HairHighlight(color.rgb,roughness,strand,n,v,l,characterSettings.w)*3.0*cascadeOptions.z*sunTint.rgb*sunVisibility;
    if (subsurface.a > 0)
        direct += ThinTransmission(color.rgb, metallic, geometricNormal, v, l) * 3.0 * cascadeOptions.z * sunTint.rgb
            * SunShadow(input.worldPosition + l * 0.015, input);
    }
    [loop]
    for (uint i = 0; i < (uint)lightCount.x; ++i)
    {
        LocalLight light = localLights[i];
        float3 delta = light.positionRange.xyz - input.worldPosition;
        float distanceSquared = dot(delta, delta);
        if (light.colorIntensity.w <= 0 || distanceSquared >= light.positionRange.w*light.positionRange.w) continue;
        float distanceToLight = sqrt(distanceSquared);
        float3 direction = delta / max(distanceToLight, 0.0001);
        float rangeFade = saturate(1 - pow(distanceToLight / light.positionRange.w, 4));
        float attenuation = rangeFade * rangeFade / max(distanceSquared, 0.04);
        if (light.outerType.y > 0.5)
        {
            float angle = dot(-direction, light.directionInner.xyz);
            attenuation *= smoothstep(light.outerType.x, light.directionInner.w, angle);
        }
        [branch] if (attenuation <= 0) continue;
        // Broaden local highlights by an 8 cm emitter radius. The normalized
        // GGX distribution retains its energy as the highlight grows.
        float angularRadius = 0.08 / max(distanceToLight,0.08);
        float lightRoughness = pow(saturate(pow(roughness,4)+angularRadius*angularRadius),0.25);
        direct += EvaluateCharacter(color.rgb, lightRoughness, metallic, n, v, direction,dielectric,characterType,characterType==1?characterSettings.y:characterType==4?(characterPadding[0].z>0?-1:max(characterSettings.z,.001)):0)
            * light.colorIntensity.rgb * light.colorIntensity.w * attenuation
            * (characterType==4&&characterPadding[0].z>0 ? 1 : LocalShadowVisibility(light, input.worldPosition, n, !fastPass));
        if(characterType==3)direct+=HairHighlight(color.rgb,lightRoughness,strand,n,v,direction,characterSettings.w)*light.colorIntensity.rgb*light.colorIntensity.w*attenuation*LocalShadowVisibility(light,input.worldPosition,n,!fastPass);
        if (subsurface.a > 0)
            direct += ThinTransmission(color.rgb, metallic, geometricNormal, v, direction)
                * light.colorIntensity.rgb * light.colorIntensity.w * attenuation
                * LocalShadowVisibility(light, input.worldPosition, direction, !fastPass);
    }
    }
    // Anisotropy: reflections along the bent normal (stretched highlight of the environment).
    float3 reflected = reflect(-v, n);
    [branch] if (gAniso > 0) { const float3 across = cross(gAnisoB, v), bent = normalize(lerp(n, cross(across, gAnisoB), gAniso * saturate(roughness * 4))); reflected = reflect(-v, bent); }
    uint cubeWidth, cubeHeight, mipCount;
    environmentMap.GetDimensions(0, cubeWidth, cubeHeight, mipCount);
    float3 environmentDirection = reflected;
    if (cascadeOptions.w > 0.5 && (flags & 64u) == 0 && all(input.worldPosition >= probeMinimum.xyz) && all(input.worldPosition <= probeMaximum.xyz))
    {
        float3 safeDirection = float3(abs(reflected.x)<0.00001 ? 0.00001 : reflected.x,
            abs(reflected.y)<0.00001 ? 0.00001 : reflected.y,abs(reflected.z)<0.00001 ? 0.00001 : reflected.z);
        float3 distances = max((probeMinimum.xyz-input.worldPosition)/safeDirection,
            (probeMaximum.xyz-input.worldPosition)/safeDirection);
        float distance = min(distances.x,min(distances.y,distances.z));
        environmentDirection = input.worldPosition+reflected*distance-probePosition.xyz;
    }
    float3 radiance = environmentMap.SampleLevel(environmentSampler, environmentDirection, roughness * (mipCount - 1)).rgb
        * (cascadeOptions.w > 0.5 ? 1 : cascadeOptions.y);
    float3 irradiance = irradianceMap.SampleLevel(environmentSampler, n, 0).rgb, bakedLight;
    float diffuseScale = cascadeOptions.y;
    const bool baked = BakedIrradiance(input.worldPosition, n, bakedLight);
    // Baked light also occludes the environment reflection: scale it by baked / environment irradiance
    // (indoors the sky panorama is mostly hidden; outdoors the ratio stays near 1). The SSR pass must
    // replace this occluded reflection, not the full panorama, or misses turn black.
    // The panorama is relit per colour channel by baked / panorama light seen along the reflected ray (not the normal):
    // a glossy floor reflects the ceiling, so its off-screen SSR misses take the colour and level of the lit room above
    // it instead of a blue sky (outdoors the ratio is ~1 and the panorama stays as it is). The ratio is capped at 16 so a
    // dark panorama direction cannot blow up.
    if (baked) { float3 bakedReflection; BakedIrradiance(input.worldPosition, reflected, bakedReflection);
        const float3 panorama = irradianceMap.SampleLevel(environmentSampler, reflected, 0).rgb * cascadeOptions.y;
        radiance *= min(bakedReflection / max(panorama, 1e-4), 16); irradiance = bakedLight; diffuseScale = 1; }
    // GI (opaque camera pass; ray traced in the hybrid tier, screen-space otherwise): the filtered one-bounce irradiance replaces the sky / baked light;
    // reflections are dimmed by GI against the sky light along the normal (rooms the panorama does not see into).
    [branch] if (HybridGiOn() && !fastPass && glassSettings.w != 1)
    {
        float3 gi = HybridGiAt(input.position);
        const float3 sky = baked ? irradiance : irradiance * cascadeOptions.y;
        // Screen-space hits are last frame's colour toward the camera, glossy reflections included: over baked light
        // (which already holds the bounces) they only darken and tint; over sky light they may brighten up to 4x.
        [branch] if (ScreenGiOn())
        {
            const float giLuminance = dot(gi, float3(0.2126, 0.7152, 0.0722)), skyLuminance = dot(sky, float3(0.2126, 0.7152, 0.0722));
            gi *= min(1, (baked ? 1 : 4) * skyLuminance / max(giLuminance, 1e-5));
        }
        if (!baked) radiance *= min(dot(gi, float3(0.2126, 0.7152, 0.0722)) / max(dot(sky, float3(0.2126, 0.7152, 0.0722)), 1e-4), 1);
        irradiance = gi; diffuseScale = 1;
    }
    // Reflection probe grid: where its nodes are captured, the local reflection replaces the sky / baked one (objects with
    // their own probe keep it).
    [branch] if (probeGridOrigin.w > 0 && (flags & 64u) == 0)
    {
        float3 local;
        const float cover = ProbeGridRadiance(input.worldPosition, n, reflected, roughness, local);
        radiance = lerp(radiance, local, cover);
    }
    // Toon: flat sky light (mostly from above, so shadowed sides stay one shade) scaled by the shade setting.
    if(characterType==4){if(!baked)irradiance=lerp(irradiance,irradianceMap.SampleLevel(environmentSampler,float3(0,1,0),0).rgb,.7);irradiance*=(.4+1.2*characterSettings.y)*lerp(1,saturate(color.rgb*1.3+.15),.5);radiance*=.3;} // saturated anime shadow colour
    reflection.base = radiance;
    float2 integratedBrdf = brdfLut.SampleLevel(environmentSampler, float2(ndv, roughness), 0).rg;
    float3 indirectSpecular = radiance * (f0 * integratedBrdf.x + integratedBrdf.y);    float3 environmentFresnel = f0 + (max(float3(1-roughness, 1-roughness, 1-roughness), f0) - f0) * pow(1-ndv, 5);
    float3 indirectDiffuse = irradiance
        * color.rgb * (1 - metallic) * (1 - environmentFresnel);
    // Clear coat reflects the environment at its own roughness and dims what lies under it; sheen adds a soft fabric glow.
    [branch] if (gCoat > 0) { const float3 cn = any(gCoatN != 0) ? gCoatN : n; const float Fc = (.04 + .96 * pow(1 - saturate(dot(cn, v)), 5)) * gCoat; const float3 coatRadiance = environmentMap.SampleLevel(environmentSampler, reflect(-v, cn), sqrt(gCoatAlpha) * (mipCount - 1)).rgb * (cascadeOptions.w > 0.5 ? 1 : cascadeOptions.y); indirectSpecular = indirectSpecular * (1 - Fc) + coatRadiance * Fc; indirectDiffuse *= 1 - Fc; }
    [branch] if (any(gSheen > 0)) indirectDiffuse = indirectDiffuse * (1 - max(gSheen.r, max(gSheen.g, gSheen.b)) * .15) + irradiance * gSheen * lerp(.35, .15, sqrt(gSheenAlpha));
    if (subsurface.a > 0)
        indirectDiffuse += irradianceMap.SampleLevel(environmentSampler,-geometricNormal,0).rgb
            * color.rgb * subsurface.rgb * subsurface.a * (1-metallic) * 0.25;
    float ao = fastPass ? 1 : AmbientVisibility(input, geometricNormal);
    // Before the occlusion map, as the old reflection pass weighted it.
    reflection.weight = screenReflective ? (f0 * integratedBrdf.x + integratedBrdf.y) * ao : 0;
    if ((flags & 8192u) != 0) ao *= lerp(1, occlusionTexture.Sample(albedoSampler, input.uv).r, mapSettings.x);
    float3 emission = max(emissive.rgb, 0);
    if ((flags & 4096u) != 0) emission *= emissiveTexture.Sample(albedoSampler, input.uv).rgb;
    float3 ambient = (indirectDiffuse * diffuseScale + indirectSpecular) * ao;
    // Storm lightning: the flashing sky lights surfaces open to it (rain cover map), mostly from above.
    [branch] if (weatherLightning.w > 0) direct += color.rgb * (1 - metallic) * LightningFlash(n, weatherLight.rgb) * .5 * (weatherFall.w > .5 ? RasterRainOpen(input.worldPosition + geometricNormal * .02) : 1);
    float3 result = ambient + direct + emission;
    // Toon rim light: a bright fresnel edge (strength characterSettings.w) tinted by the surface.
    // Sheer fabric: fibres catch light at grazing angles (a soft sheen along the silhouette of the leg).
    if(characterType==5)result+=pow(saturate(1-ndv),3)*.1*(sunTint.rgb*cascadeOptions.z*saturate(dot(n,l)*.5+.5)+irradiance)*lerp(sheerFabric,1,.6)*ao;
    if(characterType==4)result+=characterSettings.w*pow(saturate(1-ndv),4)*saturate(dot(n,l)*.6+.4)*(sunTint.rgb*cascadeOptions.z+irradiance)*lerp(color.rgb,1,.5)*ao; // rim mostly on the lit side
    if (cascadeOptions.x > 0)
    {
        float depth = mul(float4(input.worldPosition,1),sceneViewProjection).w;
        const float3 colors[4] = {float3(1,0.15,0.15),float3(0.15,1,0.15),float3(0.15,0.35,1),float3(1,0.8,0.15)};
        result = depth < cascadeSplits.w ? lerp(result,colors[CascadeIndex(depth)],0.7) : float3(0.3,0.3,0.3);
    }
    return float4(StoreHDR(result), color.a);
}



// Opaque pass: HDR colour plus the SSR inputs (the renderer binds null targets 1..3 while SSR is off).
struct OpaqueOutput
{
    float4 color : SV_Target0;
    float4 reflection : SV_Target1;
    float4 weight : SV_Target2;
    float4 base : SV_Target3;
};
OpaqueOutput Opaque(float4 color, ReflectionInputs reflection)
{
    OpaqueOutput output;
    output.color = color;
    output.reflection = reflection.a;
    output.weight = float4(reflection.weight, 0);
    output.base = float4(reflection.base, 0);
    return output;
}
OpaqueOutput PSMain(PixelInput input, bool frontFace : SV_IsFrontFace)
{
    ReflectionInputs reflection;
    const float4 color = ShadeSurface(input,frontFace,false,reflection);
    return Opaque(color, reflection);
}
OpaqueOutput FastPS(PixelInput input, bool frontFace : SV_IsFrontFace)
{
    ReflectionInputs reflection;
    const float4 color = ShadeSurface(input,frontFace,true,reflection);
    return Opaque(color, reflection);
}
OpaqueOutput PSMainDecals(PixelInput input, bool frontFace : SV_IsFrontFace)
{
    ReflectionInputs reflection;
    const float4 color = ShadeSurface(input,frontFace,false,reflection,true);
    return Opaque(color, reflection);
}
OpaqueOutput FastDecalsPS(PixelInput input, bool frontFace : SV_IsFrontFace)
{
    ReflectionInputs reflection;
    const float4 color = ShadeSurface(input,frontFace,true,reflection,true);
    return Opaque(color, reflection);
}
#ifdef E999_HYBRID
// Hybrid reflection: one ray finds the exact hit (also behind other surfaces and toward the camera, where the screen
// march guesses or fails); a hit the camera sees takes its lit colour from the scene, any other hit or a miss keeps the
// probe / sky reflection already in the image.
// Light at a reflection hit the camera does not see: emission, sky or baked light, the sun with a ray traced shadow and a
// rough environment reflection for metals. No local lights, fog or second bounce.
float3 HybridHitLight(HybridSurface s, float3 direction)
{
    const float3 n = s.normal, v = -direction;
    float3 irradiance;
    if (!BakedIrradiance(s.position, n, irradiance)) irradiance = irradianceMap.SampleLevel(environmentSampler, n, 0).rgb * cascadeOptions.y;
    float3 result = s.emission + irradiance * s.albedo * (1 - s.metallic);
    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), s.albedo, s.metallic);
    result += environmentMap.SampleLevel(environmentSampler, reflect(direction, n), s.roughness * 6).rgb * (cascadeOptions.w > 0.5 ? 1 : cascadeOptions.y) * f0;
    [branch] if (cascadeOptions.z > 0 && dot(n, sunLight.xyz) > 0)
    {
        const float3 origin = s.position + n * (0.02 + 0.0015 * length(s.position - skyCameraPosition.xyz));
        if (HybridHit(origin, sunLight.xyz, 5000, 2, true) < 0)
            result += EvaluateCharacter(s.albedo, s.roughness, s.metallic, n, v, sunLight.xyz, 0.04, 0, 0) * 3.0 * cascadeOptions.z * sunTint.rgb;
    }
    // Local lights with a ray traced shadow (unshadowed bounce light would leak through walls into the GI).
    [loop] for (uint i = 0; i < (uint)lightCount.x; ++i)
    {
        const LocalLight light = localLights[i];
        const float3 delta = light.positionRange.xyz - s.position;
        const float distanceSquared = dot(delta, delta);
        if (light.colorIntensity.w <= 0 || distanceSquared >= light.positionRange.w * light.positionRange.w) continue;
        const float distanceToLight = sqrt(distanceSquared);
        const float3 direction = delta / max(distanceToLight, 0.0001);
        if (dot(n, direction) <= 0) continue;
        const float rangeFade = saturate(1 - pow(distanceToLight / light.positionRange.w, 4));
        float attenuation = rangeFade * rangeFade / max(distanceSquared, 0.04);
        if (light.outerType.y > 0.5) attenuation *= smoothstep(light.outerType.x, light.directionInner.w, dot(-direction, light.directionInner.xyz));
        [branch] if (attenuation <= 0) continue;
        const float3 origin = s.position + n * (0.02 + 0.0015 * length(s.position - skyCameraPosition.xyz));
        if (HybridHit(origin, direction, max(distanceToLight - 0.1, 0.01), 2, true) >= 0) continue;
        result += EvaluateCharacter(s.albedo, max(s.roughness, 0.3), s.metallic, n, v, direction, 0.04, 0, 0) * light.colorIntensity.rgb * light.colorIntensity.w * attenuation;
    }
    return result;
}
float4 HybridReflection(float3 position, float3 normal, float3 ray, float roughness, float facing)
{
    if (roughness >= 0.65 || facing <= 0.02) return 0;
    const float3 origin = HybridOrigin(position, normal, skyCameraPosition.xyz);
    float hit; HybridSurface surfaceHit;
    if (!HybridTraceSurface(origin, ray, 500, 1, hit, surfaceHit)) return 0;
    const float fade = 1 - smoothstep(0.35, 0.65, roughness);
    const float3 surface = surfaceHit.position;
    const float4 projected = mul(float4(surface, 1), frameViewProjection);
    if (projected.w > 0)
    {
        const float2 uv = projected.xy / projected.w * float2(0.5, -0.5) + 0.5;
        if (all(uv > 0) && all(uv < 1))
        {
            uint width, height;
            sceneColor.GetDimensions(width, height);
            // The camera sees this hit (its view depth matches the depth buffer there): take the lit colour from the image.
            const float seen = LoadGeometry(int3(min(int2(uv * float2(width, height)), int2(width - 1, height - 1)), 0)).z;
            const float edge = min(min(uv.x, uv.y), min(1 - uv.x, 1 - uv.y));
            if (abs(seen - projected.w) <= max(0.05, projected.w * 0.02) && edge > 0.05)
            {
                const float4 gathered = ReflectionGather(position, normal, ray, roughness, uv, hit, 0, fade);
                if (gathered.a > 0.5 * fade) return gathered;
            }
        }
    }
    // Off screen or hidden: shade the hit itself.
    return float4(HybridHitLight(surfaceHit, ray), fade);
}
#endif
// Ray traced diffuse GI (hybrid tier), half resolution: one cosine-weighted ray per pixel, the hit lit by HybridHitLight
// (its sky or baked light stands in for further bounces), sky irradiance on a miss; blended 1:9 with last frame's
// reprojected result where the view depth agrees. HybridGiBlurPS then filters it by depth and normal.
// Screen-space GI ray (raster tier without rays): march the depth buffer along the ray; a hit takes last frame's lit
// colour at the reprojected hit point (the TAA output, so light keeps bouncing frame after frame), a miss the light the
// raster tier already uses (baked irradiance at the pixel, or the sky along the ray), so a view with nothing to hit looks
// as before.
float3 ScreenGiRadiance(float3 p, float3 n, float3 direction, float2 halfPixel, float3 missRadiance)
{
    uint width, height;
    sceneDepth.GetDimensions(width, height);
    const float viewDepth = mul(float4(p, 1), frameViewProjection).w;
    const float reach = clamp(viewDepth * 0.25, 1.5, 6);
    const float jitter = HybridNoise(halfPixel, 31.7);
    const float3 origin = p + n * (0.02 + 0.002 * viewDepth);
    [loop] for (int i = 0; i < 14; ++i)
    {
        const float s = (i + jitter) / 14;
        const float3 q = origin + direction * (reach * s * s + 0.03);
        float2 uv; float gap;
        if (!SsrDepth(mul(float4(q, 1), frameViewProjection), uv, gap)) break;
        const float4 clip = mul(float4(q, 1), frameViewProjection);
        if (gap > 0 && gap < 0.15 + 0.03 * clip.w)
        {
            const int2 hitPixel = min(int2(uv * float2(width, height)), int2(width, height) - 1);
            const float4 hitGeometry = LoadGeometry(int3(hitPixel, 0));
            const float3 surface = ReflectionSurfacePosition(hitPixel, uint2(width, height));
            float3 hitNormal = DecodeGeometryNormal(hitGeometry.xy);
            if (dot(hitNormal, skyCameraPosition.xyz - surface) < 0) hitNormal = -hitNormal;
            const float facing = smoothstep(0.0, 0.25, -dot(hitNormal, direction));
            float3 hitRadiance = 0;
            [branch] if (giOptions.z > 0.5)
            {
                const float4 previous = mul(float4(surface, 1), hybridPreviousViewProjection);
                const float2 previousUv = previous.xy / max(previous.w, 1e-4) * float2(0.5, -0.5) + 0.5;
                if (previous.w <= 0 || any(previousUv <= 0) || any(previousUv >= 1)) return missRadiance;
                hitRadiance = giPreviousColor.SampleLevel(environmentSampler, previousUv, 0).rgb;
            }
            else return missRadiance;
            // A back face blocks the light without lending its colour.
            return hitRadiance * facing;
        }
    }
    return missRadiance;
}

float4 HybridGiPS(SkyInput input) : SV_TARGET
{
    uint width, height;
    sceneDepth.GetDimensions(width, height);
    const int2 halfPixel = int2(input.position.xy);
    const int2 pixel = min(halfPixel * 2 + 1, int2(width, height) - 1);
    const float4 geometry = LoadGeometry(int3(pixel, 0));
    if (geometry.w <= 0) return 0;
    const float2 ndc = (float2(pixel) + 0.5) / float2(width, height) * float2(2, -2) + float2(-1, 1);
    const float4 h = mul(float4(ndc, sceneDepth.Load(int3(pixel, 0)), 1), inverseViewProjection);
    const float3 p = h.xyz / h.w;
    float3 n = DecodeGeometryNormal(geometry.xy);
    if (dot(n, skyCameraPosition.xyz - p) < 0) n = -n;
    const float u = HybridNoise(float2(halfPixel), 11.3), v = HybridNoise(float2(halfPixel).yx, 23.9);
    const float3 t = normalize(cross(n, abs(n.y) < 0.99 ? float3(0, 1, 0) : float3(1, 0, 0))), b = cross(n, t);
    const float r = sqrt(u), a = 6.2831853 * v;
    const float3 direction = normalize(t * (r * cos(a)) + b * (r * sin(a)) + n * sqrt(max(1 - u, 0)));
    float3 radiance = irradianceMap.SampleLevel(environmentSampler, direction, 0).rgb * cascadeOptions.y;
    [branch] if (giOptions.y > 0.5)
    {
        float3 baked;
        if (BakedIrradiance(p, n, baked)) radiance = baked;
        radiance = ScreenGiRadiance(p, n, direction, float2(halfPixel), radiance);
    }
#ifdef E999_HYBRID
    else
    {
        float hit; HybridSurface s;
        if (HybridTraceSurface(HybridOrigin(p, n, skyCameraPosition.xyz), direction, 100, 1, hit, s)) radiance = HybridHitLight(s, direction);
    }
#endif
    // Fireflies (a sunlit hit seen through a small gap) would ring for many frames in the history.
    const float luminance = dot(radiance, float3(0.2126, 0.7152, 0.0722));
    radiance *= min(1, 8 / max(luminance, 1e-4));
    float3 history = radiance;
    float weight = 1;
    [branch] if (giOptions.x > 0.5)
    {
        const float4 previous = mul(float4(p, 1), hybridPreviousViewProjection);
        if (previous.w > 0)
        {
            const float2 uv = previous.xy / previous.w * float2(0.5, -0.5) + 0.5;
            if (all(uv > 0) && all(uv < 1))
            {
                const float4 last = giInput.SampleLevel(environmentSampler, uv, 0);
                if (abs(last.a - previous.w) < 0.05 * previous.w + 0.02) { history = last.rgb; weight = 0.1; }
            }
        }
    }
    return float4(lerp(history, radiance, weight), geometry.z);
}float4 HybridGiBlurPS(SkyInput input) : SV_TARGET
{
    const int2 pixel = int2(input.position.xy);
    uint fullWidth, fullHeight;
    aoGeometry.GetDimensions(fullWidth, fullHeight);
    const int2 fullLimit = int2(fullWidth, fullHeight) - 1;
    const float4 center = LoadGeometry(int3(min(pixel * 2 + 1, fullLimit), 0));
    if (center.w <= 0) return 0;
    uint width, height;
    giInput.GetDimensions(width, height);
    const float3 normal = DecodeGeometryNormal(center.xy);
    float3 sum = 0;
    float weightSum = 0;
    // 5 x 5 taps two texels apart (a 9 x 9 footprint), weighted by distance, view depth and normal.
    [unroll] for (int y = -2; y <= 2; ++y)
    [unroll] for (int x = -2; x <= 2; ++x)
    {
        const int2 q = clamp(pixel + int2(x, y) * 2, int2(0, 0), int2(width, height) - 1);
        const float4 neighbor = LoadGeometry(int3(min(q * 2 + 1, fullLimit), 0));
        float normalWeight = saturate(dot(normal, DecodeGeometryNormal(neighbor.xy)));
        normalWeight *= normalWeight; normalWeight *= normalWeight; normalWeight *= normalWeight;
        const float weight = exp(-0.25 * (x * x + y * y)) * exp(-abs(neighbor.z - center.z) / (0.02 * center.z + 0.02)) * normalWeight * (neighbor.w > 0 ? 1 : 0);
        sum += giInput.Load(int3(q, 0)).rgb * weight;
        weightSum += weight;
    }
    return float4(sum / max(weightSum, 1e-5), center.z);
}
// Screen-space reflections as one full-screen pass over the opaque pass's inputs (t21..t23) and the copied scene
// colour / depth: the same trace and blend the per-object reflection pass did, base + a * (hit - base reflection) * weight.
Texture2D<float4> reflectionInput : register(t21);
Texture2D<float4> reflectionWeight : register(t22);
Texture2D<float4> reflectionBase : register(t23);
float4 SsrComposePS(SkyInput input) : SV_TARGET
{
    const int2 pixel = int2(input.position.xy);
    const float3 base = sceneColor.Load(int3(pixel,0)).rgb;
    const float3 weight = reflectionWeight.Load(int3(pixel,0)).rgb;
    [branch] if (all(weight <= 0)) return float4(base, 1);
    const float4 a = reflectionInput.Load(int3(pixel,0));
    uint width, height;
    sceneDepth.GetDimensions(width, height);
    const float3 position = ReflectionSurfacePosition(pixel, uint2(width, height));
    const float3 n = DecodeGeometryNormal(a.xy);
    const float3 v = normalize(skyCameraPosition.xyz - position);
    const float facing = dot(n, v);
#ifdef E999_HYBRID
    float4 screen = hybridOptions.z > 0 ? HybridReflection(position, n, reflect(-v, n), a.z, facing)
        : ScreenReflection(position, n, reflect(-v, n), a.z, facing, a.w > .5 ? LoadGeometry(int3(pixel,0)).w : 0);
#else
    float4 screen = ScreenReflection(position, n, reflect(-v, n), a.z, facing, a.w > .5 ? LoadGeometry(int3(pixel,0)).w : 0);
#endif
    // Grazing angles carry the strongest (Fresnel) reflections: a floor seen from standing height is mostly
    // n.v 0.05..0.3, which the old 0.2..0.65 fade removed entirely (no floor reflections at all, 2026-12-05).
    screen.a *= smoothstep(0.02, 0.12, facing);
    [branch] if (screen.a <= 0) return float4(base, 1);
    return float4(StoreHDR(base + (screen.rgb - reflectionBase.Load(int3(pixel,0)).rgb) * screen.a * weight), 1);
}
float3 RefractedBackground(float2 uv,float2 size,float surfaceDepth,float3 fallback)
{
    float2 coordinate=uv*size-.5;
    int2 base=int2(floor(coordinate));
    float2 fraction=frac(coordinate);
    float3 result=0;
    float coverage=0;
    [unroll] for(int y=0;y<2;++y)
    [unroll] for(int x=0;x<2;++x)
    {
        int2 pixel=clamp(base+int2(x,y),int2(0,0),int2(size)-1);
        float weight=(x?fraction.x:1-fraction.x)*(y?fraction.y:1-fraction.y);
        // Validate the same texels being filtered. A nearest-depth binary UV
        // fallback jumps across the image when a silhouette crosses one texel.
        weight*=sceneDepth.Load(int3(pixel,0))>=surfaceDepth-.0001 ? 1 : 0;
        result+=sceneColor.Load(int3(pixel,0)).rgb*weight;
        coverage+=weight;
    }
    return result+fallback*(1-coverage);
}

float4 GlassPS(PixelInput input, bool frontFace : SV_IsFrontFace) : SV_TARGET
{
    uint flags = (uint)textureSettings.z;
    float3 n = SurfaceNormal(input, flags);
    // Water surface (detail kind 3): moving waves, rings and rain drops; UVs are world X / Z metres.
    [branch] if (characterPadding[5].x > 2.5) n = WaterNormal(input.worldPosition.xz, characterPadding[5].z, length(fwidth(input.worldPosition)));
    if (!frontFace) n=-n;
    float3 v = normalize(cameraPosition.xyz - input.worldPosition);
    float ior = glassSettings.x;
    float f0 = (ior - 1) / (ior + 1);
    f0 *= f0;
    float fresnel = f0 + (1 - f0) * pow(1 - saturate(dot(n, v)), 5);
    float3 ray = refract(-v, n, frontFace ? 1 / ior : ior);
    if (dot(ray,ray)<.00001) { fresnel=1; ray=-v; }
    float pathLength=min(glassSettings.z/max(abs(dot(ray,-n)),.2),glassSettings.z*5);
    float3 exitPosition = input.worldPosition + ray * pathLength;
    float4 projected = mul(float4(exitPosition, 1), sceneViewProjection);
    uint width, height;
    sceneColor.GetDimensions(width, height);
    float2 originalUv = input.position.xy / float2(width, height);
    float2 refractedUv = projected.xy / max(projected.w, 0.0001f) * float2(0.5f, -0.5f) + 0.5f;
    if (projected.w <= 0 || any(refractedUv < 0) || any(refractedUv > 1)) refractedUv = originalUv;
    float3 original=sceneColor.SampleLevel(environmentSampler,originalUv,0).rgb;
    // Integrate the refracted pixel footprint only where refraction minifies
    // the source. Ordinary glass interiors retain the original sharp sample.
    float2 dx=ddx(refractedUv),dy=ddy(refractedUv);
    float footprint=max(length(dx*float2(width,height)),length(dy*float2(width,height)));
    float3 background=RefractedBackground(refractedUv,float2(width,height),input.position.z,original);
    [branch] if(footprint>1.1)
    {
        dx*=.25; dy*=.25;
        float3 filtered=0;
        filtered+=RefractedBackground(saturate(refractedUv-dx-dy),float2(width,height),input.position.z,original);
        filtered+=RefractedBackground(saturate(refractedUv+dx-dy),float2(width,height),input.position.z,original);
        filtered+=RefractedBackground(saturate(refractedUv-dx+dy),float2(width,height),input.position.z,original);
        filtered+=RefractedBackground(saturate(refractedUv+dx+dy),float2(width,height),input.position.z,original);
        background=lerp(background,filtered*.25,saturate((footprint-1.1)*2));
    }

    float3 tint = input.color.rgb;
    if ((flags & 1u) != 0) tint *= albedoTexture.Sample(albedoSampler, input.uv).rgb;
    float3 absorption = exp(log(clamp(tint,0.001,1))*pathLength);
    float3 transmitted = background * absorption * glassSettings.y;
    uint cubeWidth, cubeHeight, mipCount;
    environmentMap.GetDimensions(0, cubeWidth, cubeHeight, mipCount);
    float3 reflected = environmentMap.SampleLevel(environmentSampler, reflect(-v, n),
        materialSettings.x * (mipCount - 1)).rgb;
    return float4(StoreHDR(transmitted * (1 - fresnel) + reflected * fresnel), 1);
}

struct OitOutput { float4 accumulation : SV_TARGET0; float4 revealage : SV_TARGET1; };
OitOutput GlassOitPS(PixelInput input, bool frontFace : SV_IsFrontFace)
{
    float3 n=SurfaceNormal(input,(uint)textureSettings.z)*(frontFace?1:-1);
    float3 v=normalize(cameraPosition.xyz-input.worldPosition);
    float f0=pow((glassSettings.x-1)/(glassSettings.x+1),2);
    float fresnel=f0+(1-f0)*pow(1-saturate(dot(n,v)),5);
    float alpha=clamp(1-glassSettings.y*(1-fresnel)*dot(clamp(input.color.rgb,0,1),float3(.2126,.7152,.0722)),.02,.98);
    alpha*=saturate(input.color.a);
    float weight=clamp(.03/(.001+pow(max(input.currentPosition.w,.1)*.1,4)),.001,1);
    float3 color=GlassPS(input,frontFace).rgb;
    OitOutput output;
    output.accumulation=float4(min(color,1024)*alpha,alpha)*weight;
    output.revealage=alpha.xxxx;
    return output;
}



float4 MotionPS(PixelInput input) : SV_TARGET
{
    ShadowPS(input);
    float2 currentUv = input.currentPosition.xy / max(input.currentPosition.w, 0.0001) * float2(0.5, -0.5) + 0.5;
    float2 previousUv = input.previousPosition.xy / max(input.previousPosition.w, 0.0001) * float2(0.5, -0.5) + 0.5;
    // -1 rejects a changed mesh; values below -2 mark valid transparent
    // history with its previous surface depth. Refraction needs accumulation
    // too, but uses a more responsive temporal weight than opaque surfaces.
    float previousDepth = glassSettings.w > 1.5 ? -1 :
        glassSettings.w > 0.5 ? -max(input.previousPosition.w,0)-2 : input.previousPosition.w;
    return float4(previousUv - currentUv, previousDepth, input.currentPosition.w);
}

// Depth prepass that also writes motion (TAA together with SSAO / SSR): one geometry pass instead of two.
struct PrepassOutput
{
    uint2 geometry : SV_TARGET0;
    float4 motion : SV_TARGET1;
};
// Depth / normal (+ motion) prepass with a slim vertex shader: the deformation of VSMain, but only the outputs the
// prepass reads (no world position, shadow position or tangent): the prepass is vertex bound on big scenes.
struct PrepassInput
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD1;
    float4 previousPosition : TEXCOORD3;
    float4 currentPosition : TEXCOORD4;
};
PrepassInput PrepassVS(VertexInput input)
{
    PrepassInput output;
    float3 position = WindPosition(input.position,wind.x);
    float3 previous = WindPosition(input.position,wind.y);
    float3 normal = input.normal;
    const bool deformed = dot(input.weights,float4(1,1,1,1))>0;
    [branch]if(deformed){[unroll]for(uint m=0;m<12;++m){float weight=morphWeights[m/4][m%4];position+=input.morphPosition[m]*weight;previous+=input.morphPosition[m]*previousMorphWeights[m/4][m%4];normal+=input.morphNormal[m]*weight;}}
    normal.y -= LeafBend(input.position.y,wind.x).y * (0.35*normal.x + normal.z);
    [branch] if(characterPadding[0].x > 0){position=asfloat(input.cloth.xyz);previous=input.morphPosition[0];float2 o=float2(input.cloth.w&65535u,input.cloth.w>>16)/65535.0*2-1;float3 n=float3(o,1-abs(o.x)-abs(o.y));if(n.z<0)n.xy=(1-abs(n.yx))*(n.xy>=0?1:-1);normal=normalize(n);}
    else if(deformed){float3 skinned=0,old=0,n=0;[unroll]for(uint i=0;i<4;++i){if(input.weights[i]<=0)continue;skinned+=mul(float4(position,1),bones[input.joints[i]]).xyz*input.weights[i];old+=mul(float4(previous,1),previousBones[input.joints[i]]).xyz*input.weights[i];n+=mul(float4(normal,0),boneNormals[input.joints[i]]).xyz*input.weights[i];}position=skinned;previous=old;normal=dot(n,n)>1e-10?n*rsqrt(dot(n,n)):input.normal;}
    output.position = mul(float4(position,1), worldViewProjection);
    output.currentPosition = output.position;
    output.previousPosition = mul(float4(previous,1), previousWorldViewProjection);
    output.color = baseColor;
    output.uv = input.uv * textureSettings.xy;
    output.normal = mul(float4(normal,0),normalTransform).xyz;
    return output;
}
uint2 PrepassGeometry(PrepassInput input, bool frontFace)
{
    return PackGeometry(normalize(input.normal)*(frontFace ? 1 : -1),input.currentPosition.w,abs(emissive.w));
}
float4 PrepassMotion(PrepassInput input)
{
    float2 currentUv = input.currentPosition.xy / max(input.currentPosition.w, 0.0001) * float2(0.5, -0.5) + 0.5;
    float2 previousUv = input.previousPosition.xy / max(input.previousPosition.w, 0.0001) * float2(0.5, -0.5) + 0.5;
    float previousDepth = glassSettings.w > 1.5 ? -1 :
        glassSettings.w > 0.5 ? -max(input.previousPosition.w,0)-2 : input.previousPosition.w;
    return float4(previousUv - currentUv, previousDepth, input.currentPosition.w);
}
void PrepassClip(PrepassInput input)
{
    uint flags = (uint)textureSettings.z;
    if ((flags & 16u) != 0)
    {
        float alpha = input.color.a;
        if ((flags & 1u) != 0) alpha *= albedoTexture.Sample(albedoSampler, input.uv).a;
        clip(alpha - materialSettings.w);
    }
}
uint2 PrepassMaskPS(PrepassInput input, bool frontFace : SV_IsFrontFace) : SV_TARGET
{
    PrepassClip(input);
    return PrepassGeometry(input, frontFace);
}
PrepassOutput PrepassMaskMotionPS(PrepassInput input, bool frontFace : SV_IsFrontFace)
{
    PrepassClip(input);
    PrepassOutput output;
    output.geometry = PrepassGeometry(input, frontFace);
    output.motion = PrepassMotion(input);
    return output;
}
// Materials without an alpha cut-out: no clip(), so depth is tested and written before the pixel shader.
[earlydepthstencil]
uint2 PrepassSolidPS(PrepassInput input, bool frontFace : SV_IsFrontFace) : SV_TARGET
{
    return PrepassGeometry(input, frontFace);
}
[earlydepthstencil]
PrepassOutput PrepassSolidMotionPS(PrepassInput input, bool frontFace : SV_IsFrontFace)
{
    PrepassOutput output;
    output.geometry = PrepassGeometry(input, frontFace);
    output.motion = PrepassMotion(input);
    return output;
}

float FogOpticalDepth(float3 origin, float3 direction, float distance)
{
    float a = exp(clamp(-fogHeight.y*(origin.y-fogHeight.x),-80,20));
    float b = exp(clamp(-fogHeight.y*(origin.y+direction.y*distance-fogHeight.x),-80,20));
    float slope = fogHeight.y*direction.y*distance;
    float average = abs(slope) < 0.001 ? (a+b)*0.5 : (a-b)/slope;
    return min(fogColorDensity.w*distance*max(average,0),80);
}

float CameraFogOpticalDepth(float3 origin, float3 direction, float distance)
{
    // Leave the foreground clear, then ramp the medium in rather than
    // applying a uniform veil to every surface. Light-to-sample attenuation
    // still uses the physical height medium without this camera fade.
    float start = fogDistance.x;
    if (distance <= start) return 0;
    float transition = max(fogDistance.y,0.0001);
    float rampEnd = min(distance,start+transition);
    float rampLength = rampEnd-start;
    float opticalDepth = 0;
    // Two-point Gauss-Legendre integrates the cubic density fade exactly for
    // constant height density and avoids repeated segment exponentials.
    [unroll] for (int i=0;i<2;++i)
    {
        float sampleDistance=start+rampLength*(i==0 ? 0.2113248654 : 0.7886751346);
        float density=exp(clamp(-fogHeight.y*(origin.y+direction.y*sampleDistance-fogHeight.x),-80,20));
        opticalDepth += fogColorDensity.w*density*rampLength*0.5
            * smoothstep(start,start+transition,sampleDistance);
    }
    if (distance > rampEnd)
        opticalDepth += FogOpticalDepth(origin+direction*rampEnd,direction,distance-rampEnd);
    return min(opticalDepth,80);
}

float VolumeCascadeVisibility(float3 position, uint cascade)
{
    float4 projected = mul(float4(position,1),cascadeMatrices[cascade]);
    float3 ndc = projected.xyz/projected.w;
    float2 uv = ndc.xy*float2(0.5,-0.5)+0.5;
    if (ndc.z <= 0 || ndc.z >= 1 || any(uv < 0) || any(uv > 1)) return 1;
    return shadowMap.SampleCmpLevelZero(shadowSampler,float3(uv,cascade),ndc.z);
}

float VolumeVisibility(float3 position, float viewDepth)
{
    if (viewDepth >= cascadeSplits.w) return 1;
    uint cascade = CascadeIndex(viewDepth);
    float start = cascade == 0 ? 0.1 : cascadeSplits[cascade-1];
    float blend = smoothstep(lerp(start,cascadeSplits[cascade],0.85),cascadeSplits[cascade],viewDepth);
    float current = VolumeCascadeVisibility(position,cascade);
    if (blend <= 0) return current;
    float next = cascade == 3 ? 1 : VolumeCascadeVisibility(position,min(cascade+1,3u));
    return lerp(current,next,blend);
}

float3 LocalVolumeLighting(float3 position, float3 viewRay)
{
    float3 result = 0;
    [loop]
    for (uint i = 0; i < (uint)lightCount.x; ++i)
    {
        LocalLight light = localLights[i];
        float3 delta = light.positionRange.xyz-position;
        float distanceSquared = dot(delta,delta);
        if (light.colorIntensity.w <= 0 || distanceSquared >= light.positionRange.w*light.positionRange.w) continue;
        float distance = sqrt(distanceSquared);
        float3 direction = delta/max(distance,0.0001);
        float cone = 1;
        if (light.outerType.y > 0.5)
            cone = smoothstep(light.outerType.x,light.directionInner.w,dot(-direction,light.directionInner.xyz));
        if (cone <= 0) continue;
        float rangeFade = saturate(1-pow(distance/light.positionRange.w,4));
        float attenuation = rangeFade*rangeFade/max(distanceSquared,0.04);
        float g = 0.2;
        float phase = (1-g*g)/(12.5663706*pow(max(1+g*g-2*g*dot(viewRay,direction),0.001),1.5));
        float visibility = SampleLocalShadow(light,position,float3(0,0,0),true,true);
        float mediumTransmission = exp(-FogOpticalDepth(position,direction,distance));
        result += light.colorIntensity.rgb*light.colorIntensity.w*attenuation*cone*phase*visibility*mediumTransmission;
    }
    return result;
}

float4 CalculateFog(int2 pixel, bool coefficients)
{
    uint width,height;
    sceneDepth.GetDimensions(width,height);
    float depth = sceneDepth.Load(int3(pixel,0));
    float2 ndc = (float2(pixel)+0.5)/float2(width,height)*float2(2,-2)+float2(-1,1);
    float4 worldPoint = mul(float4(ndc,depth,1),inverseViewProjection);
    float3 delta = worldPoint.xyz/worldPoint.w - skyCameraPosition.xyz;
    float rayLength = max(length(delta),0.0001);
    float distance = min(rayLength,fogHeight.z);
    float3 direction = delta/rayLength;
    float transmittance = exp(-CameraFogOpticalDepth(skyCameraPosition.xyz,direction,distance));
    if(distance<=fogDistance.x)
        return coefficients ? float4(0,0,0,rayLength) : float4(0,0,0,1);
    float3 result = fogColorDensity.rgb*(1-transmittance);
    if (fogHeight.w > 0.5)
    {
        float4 forwardPoint = mul(float4(0,0,1,1),inverseViewProjection);
        float3 forward = normalize(forwardPoint.xyz/forwardPoint.w-skyCameraPosition.xyz);
        float3 sunDirection = sunLight.xyz;
        float cosine = dot(direction,sunDirection);
        float g = 0.35;
        float phase = (1-g*g)/(12.5663706*pow(max(1+g*g-2*g*cosine,0.001),1.5));
        uint volumeFlags = (uint)fogHeight.w;
        float scattering = 0;
        float3 localScattering = 0;
        float previousDistance = min(distance,fogDistance.x);
        float previousTransmission = 1;
        [loop]
        for (uint step = 0; step < 24; ++step)
        {
            float fraction = (step+1)/24.0;
            float nextDistance = min(distance,fogDistance.x)+(distance-min(distance,fogDistance.x))*fraction*fraction;
            float midpoint = (previousDistance+nextDistance)*0.5;
            float3 samplePosition = skyCameraPosition.xyz+direction*midpoint;
            float nextTransmission = exp(-CameraFogOpticalDepth(skyCameraPosition.xyz,direction,nextDistance));
            float weight = max(previousTransmission-nextTransmission,0);
            if ((volumeFlags & 1u) != 0 && cascadeOptions.z > 0)
                scattering += weight*VolumeVisibility(samplePosition,midpoint*dot(direction,forward));
            if ((volumeFlags & 2u) != 0 && weight > 0)
                localScattering += weight*LocalVolumeLighting(samplePosition,direction);
            previousTransmission = nextTransmission;
            previousDistance = nextDistance;
            if (nextTransmission < 0.001) break;
        }
        result += float3(1,0.96,0.88)*sunTint.rgb*3.0*cascadeOptions.z*phase*scattering + localScattering;
    }
    // Full-resolution composition blends scattering + destination * T.
    // No scene-color copy or sampled read of the destination is necessary.
    return coefficients ? float4(StoreHDR(result),rayLength) : float4(StoreHDR(result),transmittance);
}

float4 FogPS(SkyInput input) : SV_TARGET
{
    return CalculateFog(int2(input.position.xy),false);
}

float4 FogHalfPS(SkyInput input) : SV_TARGET
{
    uint width,height;
    sceneDepth.GetDimensions(width,height);
    int scale=max(2,(int)fogDistance.z);
    return CalculateFog(min(int2(input.position.xy)*scale+scale/2,int2(width,height)-1),true);
}

float4 FogComposePS(SkyInput input) : SV_TARGET
{
    int2 pixel = int2(input.position.xy);
    uint width,height;
    sceneDepth.GetDimensions(width,height);
    float depth = sceneDepth.Load(int3(pixel,0));
    float2 ndc = (float2(pixel)+0.5)/float2(width,height)*float2(2,-2)+float2(-1,1);
    float4 worldPoint = mul(float4(ndc,depth,1),inverseViewProjection);
    float3 delta = worldPoint.xyz/worldPoint.w-skyCameraPosition.xyz;
    float distance = max(length(delta),0.0001);
    int scale=max(2,(int)fogDistance.z);
    float2 coordinate = (float2(pixel)-scale/2)/scale;
    int2 base = int2(floor(coordinate));
    float2 fraction = frac(coordinate);
    uint halfWidth,halfHeight;
    halfFog.GetDimensions(halfWidth,halfHeight);
    halfWidth=(width+scale-1)/scale;
    halfHeight=(height+scale-1)/scale;
    float3 scattering = 0;
    float weightSum = 0;
    [unroll]
    for (int y = 0; y < 2; ++y)
        [unroll]
        for (int x = 0; x < 2; ++x)
        {
            int2 samplePixel = clamp(base+int2(x,y),int2(0,0),int2(halfWidth,halfHeight)-1);
            float4 value = halfFog.Load(int3(samplePixel,0));
            float agreement = abs(value.a-distance)/max(0.05,distance*0.015);
            float weight = (x ? fraction.x : 1-fraction.x)*(y ? fraction.y : 1-fraction.y)
                * saturate(1-agreement);
            scattering += value.rgb*weight;
            weightSum += weight;
        }
    if (weightSum < 0.05) return CalculateFog(pixel,false);
    float transmission = exp(-CameraFogOpticalDepth(skyCameraPosition.xyz,delta/distance,min(distance,fogHeight.z)));
    return float4(StoreHDR(scattering/weightSum),transmission);
}

// Reference composition for GPU output comparisons with the original copy path.
float4 FogReferencePS(SkyInput input) : SV_TARGET
{
    float4 fog=CalculateFog(int2(input.position.xy),false);
    return float4(StoreHDR(fog.rgb+sceneColor.Load(int3(int2(input.position.xy),0)).rgb*fog.a),1);
}
float4 FogComposeReferencePS(SkyInput input) : SV_TARGET
{
    float4 fog=FogComposePS(input);
    return float4(StoreHDR(fog.rgb+sceneColor.Load(int3(int2(input.position.xy),0)).rgb*fog.a),1);
}

// Toon outline (characterType 4 with characterPadding[0].y = width in metres): the mesh's back faces pushed out along
// their normals (inverted hull) after the opaque pass, in a dark tint of the surface colour.
struct OutlineInput { float4 position : SV_POSITION; float2 uv : TEXCOORD1; };
OutlineInput OutlineVS(VertexInput input)
{
    OutlineInput output;
    float3 position = input.position, normal = input.normal;
    [branch] if (characterPadding[0].x > 0) { position = asfloat(input.cloth.xyz); float2 o=float2(input.cloth.w&65535u,input.cloth.w>>16)/65535.0*2-1; float3 c=float3(o,1-abs(o.x)-abs(o.y)); if(c.z<0)c.xy=(1-abs(c.yx))*(c.xy>=0?1:-1); normal=c; }
    else if (dot(input.weights,float4(1,1,1,1))>0)
    {
        [unroll] for (uint m=0;m<12;++m) { position+=input.morphPosition[m]*morphWeights[m/4][m%4]; normal+=input.morphNormal[m]*morphWeights[m/4][m%4]; }
        float3 skinned=0, n=0;
        [unroll] for (uint i=0;i<4;++i) { if (input.weights[i]<=0) continue; skinned+=mul(float4(position,1),bones[input.joints[i]]).xyz*input.weights[i]; n+=mul(float4(normal,0),boneNormals[input.joints[i]]).xyz*input.weights[i]; }
        position=skinned; normal=n;
    }
    float3 worldPosition = mul(float4(position,1),world).xyz;
    float3 worldNormal = mul(float4(normal,0),normalTransform).xyz;
    worldNormal *= rsqrt(max(dot(worldNormal,worldNormal),1e-12));
    // Keep the line a similar thickness on screen: thicker far away, thinner up close (0.5x..2x of the set width).
    float width = characterPadding[0].y * clamp(distance(cameraPosition.xyz,worldPosition)/2,.5,2);
    output.position = mul(float4(worldPosition+worldNormal*width,1),sceneViewProjection);
    output.uv = input.uv * textureSettings.xy;
    return output;
}
float4 OutlinePS(OutlineInput input) : SV_TARGET
{
    uint flags = (uint)textureSettings.z;
    float4 color = baseColor;
    if ((flags & 1u) != 0) color *= albedoTexture.Sample(albedoSampler, input.uv);
    if ((flags & 16u) != 0) clip(color.a - materialSettings.w);
    return float4(StoreHDR(color.rgb*(color.rgb*.07+.02)),1); // dark line tinted by the surface (warm on skin, grey on white)
}