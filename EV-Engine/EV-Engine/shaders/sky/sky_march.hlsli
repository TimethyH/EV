// SKY-3 + SKY-5: the march through the air, shared by the sky view LUT (sky_view.hlsl) and the aerial perspective
// volume (sky_aerial_perspective.hlsl). Moved here unchanged from sky_view.hlsl in SKY-5 (the developer's SKY-3 code),
// plus the two new inputs tMax + steps and the transmittance output that SKY-5 needs.
// Both shaders bind: t0 = SKY-1's transmittance LUT, t1 = SKY-2's multiple scattering LUT, s0 = linear clamp.
// Source: [H] IntegrateScatteredLuminance (RenderSkyRayMarching.hlsl in https://github.com/sebh/UnrealEngineSkyAtmosphere,
// commit 183ead5): its tMaxMax argument ends the ray early and it returns L + Transmittance, which is what SKY-5 adds.

#ifndef SKY_MARCH_HLSLI
#define SKY_MARCH_HLSLI

#include "sky_common.hlsli"

Texture2D<float4> TransmittanceLut : register(t0); // SKY-1
Texture2D<float4> MultiScatLut     : register(t1); // SKY-2
SamplerState      LinearClamp      : register(s0);

static const float PlanetRadiusOffset = 0.01; // km: never below 10 m, as SKY-2 ([H] PLANET_RADIUS_OFFSET)
static const float MiePhaseG = 0.8;           // the aerosols' forward peak: [H] Table 1, Earth (Mie phase g)

// SKY-1's LUT: T from a point viewHeight km from the planet's CENTRE, along a direction with this zenith cos, to the
// top of the atmosphere, per color. Filtered (linear clamp) between texels. The same helper as in SKY-2.
float3 SampleTransmittanceLut(float viewHeight, float viewZenithCos)
{
    const float2 uv = TransmittanceLutParamsToUv(viewHeight, viewZenithCos);
    return TransmittanceLut.SampleLevel(LinearClamp, uv, 0).rgb;
}

// SKY-2's LUT: Ψ_ms at a point viewHeight km from the planet's CENTRE, for a sun whose zenith cos AT THAT POINT is
// sunZenithCos, for a sun of illuminance 1 (1/sr). The inverse of sky_multiscattering.hlsl's main: x = cos · 0.5 + 0.5,
// y = height / 100 km, then onto the texel centres (texel 0's centre = 0, texel 31's = 1). [H] GetMultipleScattering
// (RenderSkyCommon.hlsl) uses fromUnitToSubUvs, a hair (≈ 0.03 texel) off this exact inverse.
float3 SampleMultiScatLut(float viewHeight, float sunZenithCos)
{
    const float2 unit = saturate(float2(sunZenithCos * 0.5 + 0.5, (viewHeight - BottomRadius) / (TopRadius - BottomRadius)));
    const float2 uv = (unit * (MultiScatLutSize - 1.0) + 0.5) / MultiScatLutSize;
    return MultiScatLut.SampleLevel(LinearClamp, uv, 0).rgb;
}

// Phase functions = how the scattered light spreads over directions, per steradian (1/sr; each integrates to 1 over
// the sphere). mu = the cos of the angle between the view direction and the direction TOWARDS the sun, so
// mu = 1 means looking straight at the sun. Rayleigh = the molecules; Mie = the aerosols, Cornette–Shanks with
// g = MiePhaseG (a strong forward peak). Source: [H] §4 + RenderSkyCommon.hlsl (RayleighPhase,
// CornetteShanksMiePhaseFunction).
float RayleighPhase(float mu)
{
    return 3.0 / (16.0 * SkyPi) * (1.0 + mu * mu);
}

float MiePhase(float mu)
{
    const float g = MiePhaseG;
    const float k = 3.0 / (8.0 * SkyPi) * (1.0 - g * g) / (2.0 + g * g);
    return k * (1.0 + mu * mu) / pow(1.0 + g * g - 2.0 * g * mu, 1.5);
}

// What one march hands back (SKY-5: the sky view only uses radiance).
struct SkyMarchResult
{
    float3 radiance;      // the light scattered towards the camera along the ray, for a sun of illuminance 1 (1/sr)
    float3 transmittance; // T from the camera to the END of the march, per color: how much of what lies behind survives
};

// The radiance that reaches the camera along one view ray, for a sun of illuminance 1 (1/sr). March from origin
// (the camera; planet centre at 0, km) along a unit direction until the ground or the top of the atmosphere, or
// (SKY-5) tMax km, whichever comes first, in `steps` equal segments; every segment adds the light scattered towards
// the camera there, dimmed on its way back. sunDirection = unit vector TOWARDS the sun. Source: [H]
// IntegrateScatteredLuminance (RenderSkyRayMarching.hlsl), which the sky view calls with ground = false: no ground
// bounce here. The sky view passes a huge tMax (no early end) and its 30 steps.
SkyMarchResult IntegrateSkyView(float3 origin, float3 direction, float3 sunDirection, float tMax, float steps)
{
    // μ (and so both phases) is the same along a straight ray: once, before the march.
    float mu = dot(direction, sunDirection);
    float miePhase = MiePhase(mu);
    float rayleighPhase = RayleighPhase(mu);

    float2 ground = RaySphereIntersect(origin, direction, float3(0, 0, 0), BottomRadius);
    float2 top = RaySphereIntersect(origin, direction, float3(0, 0, 0), TopRadius);
    float rayLength = ground.x > 0.0 ? ground.x : top.y; // the ground ends the ray
    rayLength = min(rayLength, tMax); // SKY-5: or at the froxel's distance
    float dt = rayLength / steps; // equal segments at their midpoint, as SKY-1b / 2b
    float3 L = 0.0;
    float3 throughput = 1.0;

    for (int i = 0; i < steps; i++)
    {
        float3 p = origin + direction * (dt * (i + 0.5));
        float r = length(p);
        float3 up = p / r;
        MediumSample medium = SampleMedium(r - BottomRadius);
        float sunCosHere = dot(sunDirection, up);
        // S = sunlight (planet shadow · T to the sun · each σs × its phase) + the glow Ψ_ms · σs (already per sr).
        float3 sunT = SampleTransmittanceLut(r, sunCosHere);
        float earthShadow = RaySphereIntersect(p, sunDirection, float3(0, 0, 0), BottomRadius).x >= 0.0 ? 0.0 : 1.0;
        float3 scattering = medium.scatteringRayleigh + medium.scatteringMie;
        float3 sunlight = earthShadow * sunT * (medium.scatteringRayleigh * rayleighPhase + medium.scatteringMie * miePhase);
        float3 S = sunlight + SampleMultiScatLut(r, sunCosHere) * scattering;

        // The exact segment integral: S · ∫₀^dt e^(−σt·s) ds, dimmed by the throughput back to the camera.
        float3 segmentT = exp(-medium.extinction * dt);
        L += throughput * (S - S * segmentT) / medium.extinction;
        throughput *= segmentT;
    }

    SkyMarchResult result;
    result.radiance = L;
    result.transmittance = throughput; // T from the camera to the end of the march
    return result;
}

#endif // SKY_MARCH_HLSLI
