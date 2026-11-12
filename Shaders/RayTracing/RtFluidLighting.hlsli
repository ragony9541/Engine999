// Path-traced NVIDIA Flow fluid lighting (after RtVolume.hlsli): camera-ray integration and the
// fire as a light for surfaces. Shadows through smoke are in RtFluid.hlsli (FluidShadow), applied
// by every ShadowTransmittance call.

// Light reaching a smoke sample (isotropic phase): one local light, the sky/sun and the fire.
// Opaque visibility only (no glass walk) keeps this inlined code small.
float3 FluidInScatter(float3 position, inout uint seed)
{
    const float phase = 1 / 12.5663706;
    float3 radiance = 0;
    const uint lightCount = uint(counts.x + diOptions.w);
    if (lightCount > 0)
    {
        // Half the samples to analytic lights, half to emissive triangles (same split as PT NEE).
        const uint index = PtChooseLightAt(Random(seed), position);
        RAB_Surface volume = RAB_EmptySurface();
        volume.position = position;
        float2 lightUv;
        lightUv.x = Random(seed);
        lightUv.y = Random(seed);
        RAB_LightSample light = RAB_SamplePolymorphicLight(RAB_LoadLightInfo(index, false), volume, lightUv);
        ApplyEmissionMap(light, index, lightUv);
        const float3 delta = light.position - position;
        if (dot(delta, delta) > 1e-8)
            radiance += light.incident / PtLightSelectionPdfAt(index, position) * phase * (light.shadow ? OpaqueVisibility(position, light.position) : 1) * FluidShadow(position, light.position);
    }
    [loop] for (uint k = SkyLightFirst(); k < 2; ++k)
    {
        float3 skyDirection, skyRadiance;
        float skyPdf, skyDistance;
        SkyLightSample(k, seed, skyDirection, skyRadiance, skyPdf, skyDistance);
        radiance += skyRadiance * (phase / skyPdf) * OpaqueVisibility(position, position + skyDirection * skyDistance) * FluidShadow(position, position + skyDirection * min(skyDistance, 300));
    }
    const float4 fire = fluidInfo.Load(int3(2, 0, 0)), intensity = fluidInfo.Load(int3(3, 0, 0));
    const float3 toFire = fire.xyz - position;
    radiance += intensity.rgb * fluidOptions.z * phase / max(dot(toFire, toFire), fire.w * fire.w + .01);
    return radiance;
}

// Smoke and fire between the camera and the first surface (depth): emission, absorption and one
// light-sampled scattering event chosen in proportion to the scattering probability of each step.
float3 FluidCamera(float3 color, RayDesc ray, float depth, inout uint seed, out float transmittance)
{
    transmittance = 1;
    float t0, t1;
    if (!FluidActive() || !FluidSegment(ray.Origin, ray.Direction, min(depth, 300), t0, t1)) return color;
    const uint steps = 64;
    const float dt = (t1 - t0) / steps, jitter = Random(seed), albedo = fluidOptions.w;
    float3 emitted = 0, chosen = 0;
    float total = 0;
    [loop] for (uint i = 0; i < steps; ++i)
    {
        const float3 p = ray.Origin + ray.Direction * (t0 + (i + jitter) * dt);
        float extinction;
        float3 emission;
        FluidAt(p, extinction, emission);
        if (extinction <= 0) continue;
        const float opacity = 1 - exp(-extinction * dt);
        emitted += transmittance * opacity * emission / extinction * fluidOptions.z;
        const float weight = transmittance * opacity * albedo;
        total += weight;
        if (Random(seed) * total < weight) chosen = p;
        transmittance *= 1 - opacity;
        if (transmittance < 1e-3) { transmittance = 0; break; }
    }
    const float3 scattered = total > 0 ? total * FluidInScatter(chosen, seed) : 0;
    return color * transmittance + emitted + ClampExposed(scattered, 4);
}

// The fire as a spherical light for a surface point (GGX + Lambert as Direct()), shadowed by
// geometry only: its own smoke would hide the light source it is estimated from.
float3 FluidFireDirect(float3 p, float3 n, float3 v, float3 color, float roughness, float metallic, inout uint seed, out float3 diffuseLight)
{
    diffuseLight = 0;
    if (!FluidActive()) return 0;
    const float4 fire = fluidInfo.Load(int3(2, 0, 0)), power = fluidInfo.Load(int3(3, 0, 0));
    if (all(power.rgb <= 0)) return 0;
    const float u = Random(seed), w = Random(seed), r = fire.w * pow(Random(seed), .3333333);
    const float cosTheta = 1 - 2 * u, sinTheta = sqrt(max(0, 1 - cosTheta * cosTheta)), phi = 6.2831853 * w;
    const float3 emitter = fire.xyz + r * float3(sinTheta * cos(phi), cosTheta, sinTheta * sin(phi));
    const float3 delta = emitter - p;
    const float distance = length(delta);
    const float3 direction = delta / max(distance, 1e-4);
    const float ndl = saturate(dot(n, direction));
    if (ndl <= 0) return 0;
    const float visibility = OpaqueVisibility(OffsetRayOrigin(p, n), emitter);
    if (visibility <= 0) return 0;
    const float3 f0 = lerp(.04.xxx, color, metallic), h = normalize(direction + v);
    const float ndv = max(dot(n, v), .001), ndh = saturate(dot(n, h)), vdh = saturate(dot(v, h));
    const float a2 = pow(roughness, 4), denominator = ndh * ndh * (a2 - 1) + 1;
    const float distribution = a2 / (3.14159265 * denominator * denominator), geometry = SmithG1(ndl, a2) * SmithG1(ndv, a2);
    const float3 fresnel = f0 + (1 - f0) * pow(1 - vdh, 5);
    const float3 diffuse = (1 - fresnel) * (1 - metallic) * color / 3.14159265, specular = distribution * geometry * fresnel / max(4 * ndl * ndv, .001);
    const float3 lighting = power.rgb * fluidOptions.z * ndl * visibility / max(distance * distance, fire.w * fire.w + .01);
    diffuseLight = DiffuseBrdf(n, v, direction, color, metallic) * lighting;
    return ClampExposed((diffuse + specular) * lighting, 8);
}
