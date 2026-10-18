// Fire appearance shared by the fluid volume pass and the RT path tracer. It follows Flow's
// ray march with Flow's fire colormap (NvFlowRayMarchColormapParams_default_rgbaPoints_fire,
// colour scale 1): the colormap is indexed by temperature, its alpha times smoke is the opacity
// of one ray-march step (0.75 cells), and its colour above the dark smoke tone is emission.
#ifndef E999_FLUID_FIRE_HLSLI
#define E999_FLUID_FIRE_HLSLI

float4 FluidFireColormap(float temperature)
{
    const float x[6] = {0.f, .05f, .15f, .6f, .85f, 1.f};
    const float4 c[6] = {
        float4(.0154f, .0177f, .0154f, .004902f), float4(.03575f, .03575f, .03575f, .504902f), float4(.03575f, .03575f, .03575f, .504902f),
        float4(1.f, .1594125f, .0135315f, .8f), float4(13.534992f, 2.986956f, .125991f, .8f), float4(78.08f, 39.04f, 6.1f, .7f)};
    const float u = saturate(temperature);
    float4 result = c[5];
    [unroll] for (int i = 0; i < 5; ++i)
    {
        if (u >= x[i] && u <= x[i + 1]) { result = lerp(c[i], c[i + 1], (u - x[i]) / (x[i + 1] - x[i])); break; }
    }
    return result;
}

// Extinction (1/m) and emission density (radiance per metre) at a sample with the given
// smoke and temperature; cellMetres is Flow's cell size in engine metres.
void FluidFireCoefficients(float smoke, float temperature, float cellMetres, out float extinction, out float3 emission)
{
    const float4 colormap = FluidFireColormap(temperature);
    const float alpha = clamp(colormap.a * max(smoke, 0.f), 0.f, .999f);
    extinction = -log(1.f - alpha) / max(.75f * cellMetres, 1e-5f);
    emission = extinction * max(colormap.rgb - .0358f, 0.f);
}

#endif
