// 2D pipeline (V4): instanced sprite quads, one draw per run of sprites that share a texture and sampler.
// The same source builds for D3D12 (vs_5_1 / ps_5_1: root constants b0, root SRV t0, table t1, static samplers)
// and D3D11 (vs_5_0 / ps_5_0: constant buffer b0, structured buffer t0, texture t1, samplers s0 / s1).
// Sprites draw unlit in sorted order with premultiplied alpha blending into the scene target
// (sRGB view, or linear FP16 in HDR where outputScale lifts 1.0 to paper white).

struct Sprite
{
    float2 position; // world position of the pivot
    float2 size;     // world width / height
    float2 pivot;    // 0..1 inside the quad (0.5 0.5 = centre)
    float2 rotation; // cos, sin of the Z rotation
    float4 uv;       // u0 v0 u1 v1 (image space, v down; u0 > u1 flips)
    float4 color;    // linear tint, alpha = opacity
};

cbuffer Frame : register(b0)
{
    row_major float4x4 ViewProjection;
    uint BaseInstance;
    uint PointSampling;
    float OutputScale;
    float Padding;
};

StructuredBuffer<Sprite> Sprites : register(t0);
Texture2D<float4> Image : register(t1);
SamplerState PointSampler : register(s0);
SamplerState LinearSampler : register(s1);

struct VertexOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

VertexOut SpriteVS(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    static const float2 corners[6] = {float2(0, 0), float2(1, 0), float2(0, 1), float2(1, 0), float2(1, 1), float2(0, 1)};
    const Sprite sprite = Sprites[BaseInstance + instance];
    const float2 corner = corners[vertex];
    const float2 local = (corner - sprite.pivot) * sprite.size;
    const float2 turned = float2(local.x * sprite.rotation.x - local.y * sprite.rotation.y, local.x * sprite.rotation.y + local.y * sprite.rotation.x);
    VertexOut output;
    output.position = mul(float4(sprite.position + turned, 0, 1), ViewProjection);
    output.uv = float2(lerp(sprite.uv.x, sprite.uv.z, corner.x), lerp(sprite.uv.w, sprite.uv.y, corner.y));
    output.color = sprite.color;
    return output;
}

float4 SpritePS(VertexOut input) : SV_Target
{
    // Gradients outside the branch: pixel art samples the top mip with point filtering, other images use mips.
    const float2 dx = ddx(input.uv), dy = ddy(input.uv);
    float4 texel;
    [branch] if (PointSampling != 0)
        texel = Image.SampleLevel(PointSampler, input.uv, 0);
    else
        texel = Image.SampleGrad(LinearSampler, input.uv, dx, dy);
    float4 color = texel * input.color;
    return float4(color.rgb * color.a * OutputScale, color.a);
}
