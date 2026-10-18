// NVIDIA Flow smoke and fire in the path tracer (Docs/FlowD3D12.md). FluidSimulation resamples
// Flow's smoke/temperature into a dense volume over the smoke's bounding box every frame.
// fluidOptions: x enabled, y Flow cell size (m), z emission scale, w smoke scattering albedo.
#include "../../Engine/fluid/shaders/FluidFire.hlsli"
Texture3D<float2> fluidVolume : register(t0, space8);  // x smoke, y temperature
Texture2D<float4> fluidInfo : register(t1, space8);    // min+valid, max, fire centre+radius, fire intensity

bool FluidActive() { return fluidOptions.x > .5 && fluidInfo.Load(int3(0, 0, 0)).w > .5; }

// Ray segment [t0, t1] inside the volume bounds, clipped to [0, tMax].
bool FluidSegment(float3 origin, float3 direction, float tMax, out float t0, out float t1)
{
    const float3 lo = fluidInfo.Load(int3(0, 0, 0)).xyz, hi = fluidInfo.Load(int3(1, 0, 0)).xyz;
    const float3 inverse = 1 / select(abs(direction) > 1e-8, direction, select(direction >= 0, 1e-8.xxx, -1e-8.xxx));
    const float3 a = (lo - origin) * inverse, b = (hi - origin) * inverse;
    t0 = max(max(min(a.x, b.x), min(a.y, b.y)), max(min(a.z, b.z), 0));
    t1 = min(min(max(a.x, b.x), max(a.y, b.y)), min(max(a.z, b.z), tMax));
    return t1 > t0;
}

// Extinction (1/m) and emission density at a world position.
void FluidAt(float3 p, out float extinction, out float3 emission)
{
    const float3 lo = fluidInfo.Load(int3(0, 0, 0)).xyz, hi = fluidInfo.Load(int3(1, 0, 0)).xyz;
    const float edge = .5 / 128;
    const float3 uvw = clamp((p - lo) / max(hi - lo, 1e-5), edge, 1 - edge);
    const float2 value = fluidVolume.SampleLevel(wrapSampler, uvw, 0);
    FluidFireCoefficients(value.x, value.y, fluidOptions.y, extinction, emission);
}

// Transmittance of the smoke between two points (shadow rays). Fixed steps with a per-ray
// jitter from the endpoints, so no random state is needed.
float FluidShadow(float3 origin, float3 target)
{
    if (!FluidActive()) return 1;
    const float3 delta = target - origin;
    const float distance = length(delta);
    float t0, t1;
    if (distance <= 1e-5 || !FluidSegment(origin, delta / distance, distance, t0, t1)) return 1;
    const uint steps = 24;
    const float dt = (t1 - t0) / steps;
    const float jitter = frac(sin(dot(origin + target, float3(12.9898, 78.233, 37.719))) * 43758.5453);
    float opticalDepth = 0;
    [loop] for (uint i = 0; i < steps; ++i)
    {
        float extinction;
        float3 emission;
        FluidAt(origin + delta / distance * (t0 + (i + jitter) * dt), extinction, emission);
        opticalDepth += extinction * dt;
        if (opticalDepth > 12) return 0;
    }
    return exp(-opticalDepth);
}
