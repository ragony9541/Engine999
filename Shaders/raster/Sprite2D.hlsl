// 2D pipeline (V4): instanced sprite quads, one draw per run of sprites that share a texture, normal map and sampler.
// The same source builds for D3D12 (vs_5_1 / ps_5_1: root constants b0, root SRVs t0 / t4, table t1..t3, static samplers)
// and D3D11 (vs_5_0 / ps_5_0: constant buffer b0, structured buffers t0 / t4, textures t1..t3, samplers s0 / s1).
// Sprites draw in sorted order with premultiplied alpha blending into the scene target (sRGB view, or linear FP16 in
// HDR where outputScale lifts 1.0 to paper white).
// Lighting (2D scenes with lights): lit sprites take Ambient plus every light in range. A light reaches a pixel unless an
// occluder lies between them in the occlusion map (OccluderPS draws shadow casters into it first, R8, max blend): the
// march skips the occluder the pixel itself is in for Penetration world units, so the light-facing rim of a wall or the
// top of the ground is lit while their inside stays dark.

struct Sprite
{
    float2 position; // world position of the pivot
    float2 size;     // world width / height
    float2 pivot;    // 0..1 inside the quad (0.5 0.5 = centre)
    float2 rotation; // cos, sin of the Z rotation
    float4 uv;       // u0 v0 u1 v1 (image space, v down; u0 > u1 flips)
    float4 color;    // linear tint, alpha = opacity
};

struct Light
{
    float2 position;
    float range;
    float shadow;
    float3 color;    // linear, times intensity
    float spot;
    float2 direction;
    float cosInner;
    float cosOuter;
};

cbuffer Frame : register(b0)
{
    row_major float4x4 ViewProjection;
    uint BaseInstance;
    uint PointSampling;
    float OutputScale;
    uint LightCount;
    uint Lit;
    uint HasNormal;
    float LightHeight;  // world units above the sprite plane (normal maps)
    float Penetration;  // world units a lit pixel may sit inside its own occluder
    float4 Ambient;     // rgb linear
    float4 ShadowRect;  // world x0 y0 x1 y1 of the occlusion map (x0 == x1: no shadows)
};

StructuredBuffer<Sprite> Sprites : register(t0);
Texture2D<float4> Image : register(t1);
Texture2D<float4> NormalMap : register(t2);
Texture2D<float> Occlusion : register(t3);
StructuredBuffer<Light> Lights : register(t4);
SamplerState PointSampler : register(s0);
SamplerState LinearSampler : register(s1);

struct VertexOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float2 world : TEXCOORD1;
    float4 axes : TEXCOORD2; // world directions of image right (xy) and image up (zw), flips included
};

VertexOut SpriteVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    static const float2 corners[6] = {float2(0, 0), float2(1, 0), float2(0, 1), float2(1, 0), float2(1, 1), float2(0, 1)};
    const Sprite sprite = Sprites[BaseInstance + instance];
    const float2 corner = corners[vertex];
    const float2 local = (corner - sprite.pivot) * sprite.size;
    const float2 turned = float2(local.x * sprite.rotation.x - local.y * sprite.rotation.y, local.x * sprite.rotation.y + local.y * sprite.rotation.x);
    VertexOut output;
    output.world = sprite.position + turned;
    output.position = mul(float4(output.world, 0, 1), ViewProjection);
    output.uv = float2(lerp(sprite.uv.x, sprite.uv.z, corner.x), lerp(sprite.uv.w, sprite.uv.y, corner.y));
    output.color = sprite.color;
    const float2 right = float2(sprite.rotation.x, sprite.rotation.y), up = float2(-sprite.rotation.y, sprite.rotation.x);
    output.axes = float4(right * (sprite.uv.z >= sprite.uv.x ? 1 : -1), up * (sprite.uv.w >= sprite.uv.y ? 1 : -1));
    return output;
}

float4 SampleImage(Texture2D<float4> image, float2 uv, float2 dx, float2 dy)
{
    [branch] if (PointSampling != 0)
        return image.SampleLevel(PointSampler, uv, 0);
    return image.SampleGrad(LinearSampler, uv, dx, dy);
}

float2 OcclusionUv(float2 world)
{
    return float2((world.x - ShadowRect.x) / (ShadowRect.z - ShadowRect.x), (ShadowRect.w - world.y) / (ShadowRect.w - ShadowRect.y));
}

// 1 = the light reaches the pixel, 0 = blocked.
float Visibility(float2 world, float2 light)
{
    const float2 delta = light - world;
    const float distance = length(delta);
    uint width, height;
    Occlusion.GetDimensions(width, height);
    const float texelsPerUnit = width / max(ShadowRect.z - ShadowRect.x, 1e-4);
    const uint steps = clamp(uint(distance * texelsPerUnit * .5), 4u, 32u); // at most 32 taps per light (GTX 1060 budget)
    const float stepLength = distance / steps;
    float inside = 0, visible = 1;
    bool left = false;
    [loop] for (uint i = 0; i < steps; ++i)
    {
        const float2 at = world + delta * ((i + .5) / steps);
        const float occluded = Occlusion.SampleLevel(LinearSampler, OcclusionUv(at), 0);
        if (!left)
        {
            if (occluded < .5) { left = true; continue; }
            inside += stepLength;
            if (inside > Penetration) return 0;
            continue;
        }
        visible *= saturate(1 - occluded * 1.5);
        if (visible < .01) return 0;
    }
    return visible;
}

float3 Lighting(VertexOut input, float2 dx, float2 dy)
{
    float3 normal = float3(0, 0, 1);
    [branch] if (HasNormal != 0)
    {
        const float3 n = SampleImage(NormalMap, input.uv, dx, dy).xyz * 2 - 1;
        normal = normalize(float3(input.axes.xy * n.x + input.axes.zw * n.y, max(n.z, 0)));
    }
    const bool shadows = ShadowRect.z > ShadowRect.x;
    float3 light = Ambient.rgb;
    [loop] for (uint i = 0; i < LightCount; ++i)
    {
        const Light l = Lights[i];
        const float2 delta = l.position - input.world;
        const float distance = length(delta);
        if (distance >= l.range) continue;
        const float fade = 1 - (distance * distance) / (l.range * l.range);
        float strength = fade * fade;
        if (l.spot > 0)
            strength *= smoothstep(l.cosOuter, l.cosInner, dot(-delta / max(distance, 1e-4), l.direction));
        if (HasNormal != 0)
        {
            // Relative to a flat surface, so a flat normal map looks the same as none.
            const float3 toLight = normalize(float3(delta, LightHeight));
            strength *= min(saturate(dot(normal, toLight)) / max(toLight.z, .25), 2);
        }
        if (strength <= 0) continue;
        if (shadows && l.shadow > 0) strength *= Visibility(input.world, l.position);
        light += l.color * strength;
    }
    return light;
}

float4 SpritePS(VertexOut input) : SV_Target
{
    // Gradients outside the branch: pixel art samples the top mip with point filtering, other images use mips.
    const float2 dx = ddx(input.uv), dy = ddy(input.uv);
    float4 color = SampleImage(Image, input.uv, dx, dy) * input.color;
    [branch] if (Lit != 0) color.rgb *= Lighting(input, dx, dy);
    return float4(color.rgb * color.a * OutputScale, color.a);
}

// Shadow casters into the occlusion map: image alpha times opacity, max blended.
float OccluderPS(VertexOut input) : SV_Target
{
    const float2 dx = ddx(input.uv), dy = ddy(input.uv);
    return SampleImage(Image, input.uv, dx, dy).a * input.color.a;
}
