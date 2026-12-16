// SKY-3: the sky view LUT. Each texel = one view direction seen from the camera; it stores the sky's radiance in that
// direction (single scattering + SKY-2's Ψ_ms), for the camera's height and the current sun.
// Rebuilt every frame by the "Sky View LUT" pass (192 × 108 texels: cheap).
// Source: [H] §5.3 (https://sebh.github.io/publications/egsr2020.pdf#page=4); UvToSkyViewLutParams (RenderSkyCommon.hlsl)
// and IntegrateScatteredLuminance (RenderSkyRayMarching.hlsl) in https://github.com/sebh/UnrealEngineSkyAtmosphere.
// SKY-5: the LUT helpers, the phases and the march (IntegrateSkyView) moved to sky_march.hlsli, unchanged, so the
// aerial perspective volume can use the same march.

#include "sky_march.hlsli" // t0 = transmittance, t1 = multiple scattering, s0 = linear clamp; includes sky_common.hlsli

RWTexture2D<float4> SkyViewLut : register(u0);

// Must match SkyViewConstants in systems/physical_sky.cpp (8 root constants).
struct SkyViewConstants
{
    float  cameraAltitude; // km above the ground
    float3 sunDirection;   // unit vector TOWARDS the sun, world space (+y up)
    float3 sunIlluminance; // the sun's irradiance facing it, per color
    float  padding;
};
ConstantBuffer<SkyViewConstants> Constants : register(b0);

static const float SkyViewSteps = 30.0; // segments per view ray: [H] SkyViewLutPS calls the march with 30
static const float NoEnd = 1.0e9;       // km: a tMax the march never reaches (it ends at the ground or the top)

// SkyViewUvToDirection (texel to view direction, SKY-3a) is in sky_common.hlsli.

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
    const SkyMarchResult march = IntegrateSkyView(origin, direction, sunDirection, NoEnd, SkyViewSteps);
    SkyViewLut[texel] = float4(march.radiance * sunIlluminance, 1.0);
}
