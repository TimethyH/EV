// SKY-3: the sky view LUT. Each texel = one view direction seen from the camera; it stores the sky's radiance in that
// direction (single scattering + SKY-2's Ψ_ms), for the camera's height and the current sun.
// Rebuilt every frame by the "Sky View LUT" pass (192 × 108 texels: cheap).
// Source: [H] §5.3 (https://sebh.github.io/publications/egsr2020.pdf#page=4); UvToSkyViewLutParams (RenderSkyCommon.hlsl)
// and IntegrateScatteredLuminance (RenderSkyRayMarching.hlsl) in https://github.com/sebh/UnrealEngineSkyAtmosphere.

#include "sky_common.hlsli"

RWTexture2D<float4> SkyViewLut       : register(u0);
Texture2D<float4>   TransmittanceLut : register(t0); // SKY-1 (from 3b on)
Texture2D<float4>   MultiScatLut     : register(t1); // SKY-2 (from 3b on)
SamplerState        LinearClamp      : register(s0);

// Must match SkyViewConstants in ocean_scene.cpp (8 root constants).
struct SkyViewConstants
{
    float  cameraAltitude; // km above the ground
    float3 sunDirection;   // unit vector TOWARDS the sun, world space (+y up)
    float3 sunIlluminance; // the sun's irradiance facing it, per color
    float  padding;
};
ConstantBuffer<SkyViewConstants> Constants : register(b0);

static const float PlanetRadiusOffset = 0.01; // km: never below 10 m, as SKY-2 ([H] PLANET_RADIUS_OFFSET)
static const float SkyViewSteps = 30.0;       // segments per view ray: [H] SkyViewLutPS calls the march with 30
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

// The view direction texel uv stores, as seen from a camera viewHeight km from the planet's CENTRE.
// The LUT's own space: +y = up at the camera, the sun's azimuth = +x (the sun lies in the xy plane), so φ = 0 looks
// towards the sun and φ = π away from it. Only 0 ≤ φ ≤ π is stored (the sky is mirror-symmetric around the sun's plane).
// Returns a unit vector.
float3 SkyViewUvToDirection(float2 uv, float viewHeight)
{
    // β = the angle between straight down and the ray that just touches the ground (sin β = R / r, right angle at the
    // tangent point); the horizon's zenith angle is π − β.
    float beta = asin(BottomRadius / viewHeight);
    float zenith = SkyPi - beta;
    float a = 1.0;
    float aSq = 1.0;
    float angle = 0.0;
    // θ per row: a = 0 AT the horizon, squared, so the rows bunch up where the sky changes fastest ([H] §5.3).
    if(uv.y < 0.5)
    {
        a = 1.0 - uv.y * 2.0;
        aSq = a * a;
        angle = zenith * (1.0 - aSq);
    }
    else
    {
        a = uv.y * 2.0 - 1.0;
        aSq = a * a;
        angle = zenith + beta * aSq;
    }
    
    // φ per column: u² maps linearly onto cos φ, so the columns bunch towards the sun (the Mie halo); sin φ ≥ 0 keeps
    // z ≥ 0. Then the unit vector: height cos θ, floor shadow sin θ, split along +x (cos φ) and +z (sin φ).
    float wSq = uv.x * uv.x;
    float cosPhi = 1.0 - wSq * 2.0;
    float sinPhi = sqrt(max(0.0, 1.0 - cosPhi * cosPhi));
    float height = cos(angle);
    float floorShadow = sin(angle);
    
    return float3(floorShadow * cosPhi, height, floorShadow * sinPhi);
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

// The radiance that reaches the camera along one view ray, for a sun of illuminance 1 (1/sr). March from origin
// (the camera; planet centre at 0, km) along a unit direction until the ground or the top of the atmosphere; every
// segment adds the light scattered towards the camera there, dimmed on its way back. sunDirection = unit vector TOWARDS
// the sun. Source: [H] IntegrateScatteredLuminance (RenderSkyRayMarching.hlsl), which the sky view calls with
// ground = false: no ground bounce here.
float3 IntegrateSkyView(float3 origin, float3 direction, float3 sunDirection)
{
    // μ (and so both phases) is the same along a straight ray: once, before the march.
    float mu = dot(direction, sunDirection);
    float miePhase = MiePhase(mu);
    float rayleighPhase = RayleighPhase(mu);
    
    float2 ground = RaySphereIntersect(origin, direction, float3(0, 0, 0), BottomRadius);
    float2 top = RaySphereIntersect(origin, direction, float3(0, 0, 0), TopRadius);
    float rayLength = ground.x > 0.0 ? ground.x : top.y; // the ground ends the ray
    float dt = rayLength / SkyViewSteps; // equal segments at their midpoint, as SKY-1b / 2b

    float3 L = 0.0;
    float3 throughput = 1.0;
    for (int i = 0; i < SkyViewSteps; i++)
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
    
   
    
    return L;
}

[numthreads(8, 8, 1)]
void main(uint3 threadID : SV_DispatchThreadID)
{
    const uint2 texel = threadID.xy;
    if (any(texel >= SkyViewLutSize))
    {
        return; // 108 rows is not a multiple of 8: the last row of groups sticks out
    }

    // Texel 0 to 0 and the last texel to 1: the same as [H]'s fromSubUvsToUnit((texel + 0.5) / size), simplified.
    const float2 uv = float2(texel) / float2(SkyViewLutSize - 1);
    const float viewHeight = BottomRadius + max(Constants.cameraAltitude, PlanetRadiusOffset);
    const float3 direction = SkyViewUvToDirection(uv, viewHeight);

    // The sun: the cos of its zenith angle (world +y is the camera's up) and its illuminance.
    const float sunZenithCos = Constants.sunDirection.y;
    const float3 sunIlluminance = Constants.sunIlluminance;

    // The sun in the LUT's own space (+y = up at the camera, the sun's azimuth = +x); the march is for a sun of 1, and
    // light adds linearly, so the real sun only scales it.
    const float3 sunDirection = float3(sqrt(saturate(1.0 - sunZenithCos * sunZenithCos)), sunZenithCos, 0.0);
    const float3 origin = float3(0.0, viewHeight, 0.0);
    SkyViewLut[texel] = float4(IntegrateSkyView(origin, direction, sunDirection) * sunIlluminance, 1.0);
}
