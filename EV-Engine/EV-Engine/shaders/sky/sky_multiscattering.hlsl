// SKY-2: the multiple scattering LUT. Each texel = a sun direction (x: cos of its zenith angle) + a height (y); it
// stores Ψ_ms, the light that reaches a point after 2 or more bounces, for a sun of illuminance 1.
// Rebuilt by the "Sky Multiple Scattering LUT" pass on save, and whenever the transmittance LUT is rebuilt.
// Source: [H] §5.5 (https://sebh.github.io/publications/egsr2020.pdf#page=5) + NewMultiScattCS:
// https://github.com/sebh/UnrealEngineSkyAtmosphere/blob/183ead5bdacc701b3b626347a680a2f3cd3d4fbd/Resources/RenderSkyRayMarching.hlsl#L414-L537
//
// One thread group per texel: its 64 threads each march one direction over the whole sphere, and the group adds
// their results in groupshared memory.

#include "sky_common.hlsli"

RWTexture2D<float4> MultiScatLut     : register(u0);
Texture2D<float4>   TransmittanceLut : register(t0); // SKY-1, read from SKY-2b on
SamplerState        LinearClamp      : register(s0);

static const uint SqrtDirections = 8; // an 8 × 8 grid of directions, as in [H] (SQRTSAMPLECOUNT)
static const uint Directions = SqrtDirections * SqrtDirections; // 64: must match numthreads below
static const float MultiScatSteps = 20.0;      // segments per ray, as in [H] NewMultiScattCS (SampleCountIni)
static const float PlanetRadiusOffset = 0.01;  // km: the lowest row sits 10 m up, [H] PLANET_RADIUS_OFFSET

groupshared float3 SumL2[Directions];
groupshared float3 SumFms[Directions];

// SKY-1's LUT: T from a point viewHeight km from the planet's CENTRE, along a direction with this zenith cos, to the
// top of the atmosphere. Filtered (linear clamp) between texels.
float3 SampleTransmittanceLut(float viewHeight, float viewZenithCos)
{
    const float2 uv = TransmittanceLutParamsToUv(viewHeight, viewZenithCos);
    return TransmittanceLut.SampleLevel(LinearClamp, uv, 0).rgb;
}

// What one ray from the texel's point brings back (Hillaire eq. 6 + 8, per ray; averaged over the sphere in main).
struct MultiScatRay
{
    float3 L2;  // second order: sunlight scattered once somewhere along the ray, then towards the origin (1/sr)
    float3 fms; // transfer factor: how much of a uniform "1" scattered along the ray reaches the origin (unitless)
};

// One ray from origin (the texel's point, in the atmosphere's space: planet centre at 0, km) along a unit direction,
// until it hits the ground or leaves the atmosphere. sunDirection = unit vector TOWARDS the sun.
MultiScatRay IntegrateRay(float3 origin, float3 direction, float3 sunDirection)
{
    MultiScatRay result = (MultiScatRay) 0;

    float2 ground = RaySphereIntersect(origin, direction, float3(0, 0, 0), BottomRadius);
    float2 top = RaySphereIntersect(origin, direction, float3(0, 0, 0), TopRadius);
    float rayLength = ground.x > 0.0 ? ground.x : top.y; // the ground ends the ray when it is in the way

    // Equal segments sampled at their midpoint, as in SKY-1b.
    float dt = rayLength / MultiScatSteps;
    float3 throughput = 1.0; // nothing dimmed yet
    for (int i = 0; i < MultiScatSteps; i++)
    {
        float3 p = origin + direction * (dt * (i + 0.5)); // midpoint of segment i
        float r = length(p); // from the planet's CENTRE
        float3 up = p / r;
        MediumSample medium = SampleMedium(r - BottomRadius);
        float3 scattering = medium.scatteringRayleigh + medium.scatteringMie; // Rayleigh sigma_s + Mie sigma_s
        float3 segmentT = exp(-medium.extinction * dt); // Beer-Lambert over this one segment

        // ∫₀^dt e^(−σt·s) ds: the segment's own dimming, so a thick segment counts at most one mean free path
        // ([H] lines 203–211, "MSint"). Keeps f_ms < 1 for 2c's 1 / (1 − f_ms).
        float3 segmentIntegral = (1.0 - segmentT) / medium.extinction; // effective length (km)
        result.fms += throughput * scattering * segmentIntegral;

        // L₂ = the same, lit by the sun: T to the sun from the LUT (up = this point's), the planet's shadow, phase 1/(4π).
        float3 sunT = SampleTransmittanceLut(r, dot(sunDirection, up));
        float earthShadow = RaySphereIntersect(p, sunDirection, float3(0, 0, 0), BottomRadius).x >= 0.0 ? 0.0 : 1.0;
        result.L2 += throughput * earthShadow * sunT * scattering / (4.0 * SkyPi) * segmentIntegral;

        throughput *= segmentT; // the next segment sees less
    }

    // A ray that ends on the ground sees it lit by the sun: a Lambert surface sends albedo / π · E back, dimmed by the
    // whole ray (throughput). Only into L₂, not f_ms, as [H] lines 240–254.
    const bool endsOnGround = ground.x > 0.0;
    if (endsOnGround)
    {
        const float3 groundPoint = origin + direction * rayLength;
        const float3 groundUp = normalize(groundPoint);
        const float3 sunTGround = SampleTransmittanceLut(length(groundPoint), dot(sunDirection, groundUp));
        const float3 groundIrradiance = sunTGround * max(0.0, dot(groundUp, sunDirection)); // E for a sun of 1
        result.L2 += GroundAlbedo / SkyPi * groundIrradiance * throughput;
    }
    return result;
}

// Direction number sampleIndex (0 … 63): the centre of one cell of an 8 × 8 grid, mapped onto the unit sphere so that
// every cell covers the same solid angle. EV's convention (as in SKY-1b and M3 5a): +y = up = the pole,
// θ = the angle from +y, φ = the angle around it.
float3 SphereSampleDirection(uint sampleIndex)
{
    uint i = sampleIndex % SqrtDirections; // 0 … 7
    uint j = sampleIndex / SqrtDirections;
    float u = i + 0.5;
    float v = j + 0.5;
    float phi = 2.0 * SkyPi * u / SqrtDirections; // 0 … 2π
    float cosTheta = 1.0 - 2.0 * v / SqrtDirections; // 1 … −1
    float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
    
    return float3(sinTheta * cos(phi), cosTheta, sinTheta * sin(phi));
}

[numthreads(1, 1, 64)]
void main(uint3 groupID : SV_GroupID, uint threadIndex : SV_GroupIndex)
{
    const uint2 texel = groupID.xy;

    // The texel's parameters ([H] §5.5.2): x = cos of the sun's zenith angle (−1 … 1), y = height (0 … 100 km).
    // The first and last texel CENTRES land exactly on the ends of each range ([H] fromSubUvsToUnit).
    float2 uv = (texel + 0.5) / float(MultiScatLutSize);
    uv = (uv - 0.5 / MultiScatLutSize) * (MultiScatLutSize / (MultiScatLutSize - 1.0));
    const float sunZenithCos = uv.x * 2.0 - 1.0;
    const float3 sunDirection = float3(sqrt(saturate(1.0 - sunZenithCos * sunZenithCos)), sunZenithCos, 0.0);
    // [H]'s code writes saturate(uv.y + 0.01): that lifts the lowest row to 1 km; EV keeps 0 … 100 km and only 10 m up.
    const float viewHeight = BottomRadius + max(uv.y * (TopRadius - BottomRadius), PlanetRadiusOffset);
    const float3 origin = float3(0.0, viewHeight, 0.0);

    const MultiScatRay ray = IntegrateRay(origin, SphereSampleDirection(threadIndex), sunDirection);
    SumL2[threadIndex] = ray.L2;
    SumFms[threadIndex] = ray.fms;
    GroupMemoryBarrierWithGroupSync();

    // Tree sum 64 → 32 → … → 1: each round adds the upper half onto the lower half; the barrier waits for all threads.
    for (uint stride = Directions / 2; stride > 0; stride /= 2)
    {
        if (threadIndex < stride)
        {
            SumL2[threadIndex] += SumL2[threadIndex + stride];
            SumFms[threadIndex] += SumFms[threadIndex + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (threadIndex == 0)
    {
        // The mean over 64 uniform directions = the integral over the sphere × p_u = 1/(4π) ([H] eq. 5 + 7; why: 2c).
        const float3 L2 = SumL2[0] / Directions;
        const float3 fms = SumFms[0] / Directions;

        // Ψ_ms = all orders from 2 on: L₂ (1 + f + f² + …) = L₂ / (1 − f_ms), [H] eq. 10 + lines 530–533.
        const float3 psiMs = L2 / (1.0 - fms);
        MultiScatLut[texel] = float4(psiMs, 1.0);
    }
}
