// SKY milestone: the Earth's atmosphere as a participating medium (Hillaire 2020, "A Scalable and Production Ready Sky
// and Atmosphere Rendering Technique", EGSR). Shared by every sky shader. Compiled at runtime (ShaderLibrary): saving
// this file or a shader that includes it while EV runs recompiles it.
//
// UNITS: everything in this file is in KILOMETRES (heights, radii, distances) and 1/km (coefficients). EV's world is
// in metres, so a camera position gets × 0.001 before it meets the sky (SKY-3).
// The values are Hillaire's Earth (github.com/sebh/UnrealEngineSkyAtmosphere, SetupEarthAtmosphere).

#ifndef SKY_COMMON_HLSLI
#define SKY_COMMON_HLSLI

// The planet: a sphere around its centre (the origin of the atmosphere's own space).
static const float BottomRadius = 6360.0; // the ground (km)
static const float TopRadius    = 6460.0; // the top of the atmosphere, 100 km up (km)

// Rayleigh = air molecules. They scatter blue ≈ 5.7× more than red (∝ 1/λ⁴): blue sky, red sunset. No absorption.
static const float3 RayleighScattering  = float3(0.005802, 0.013558, 0.033100); // σs at the ground (1/km)
static const float  RayleighScaleHeight = 8.0; // km: the density is exp(−h / 8), so 37 % (1/e) of the ground's at 8 km

// Mie = aerosols (dust, haze, droplets). Grey (the same for every color) and they absorb a little:
// extinction = scattering + absorption (0.004440 = 0.003996 + 0.000444).
static const float MieScattering  = 0.003996; // σs at the ground (1/km)
static const float MieExtinction  = 0.004440; // σt at the ground (1/km)
static const float MieScaleHeight = 1.2;      // km: the haze stays low

// Ozone: absorbs only (no scattering), in a layer around 25 km; mostly green + red, which causes the deep blue twilight sky.
// Its density is a tent: 0 at 10 km, 1 at 25 km, 0 at 40 km.
static const float3 OzoneAbsorption = float3(0.000650, 0.001881, 0.000085); // σa where the density is 1 (1/km)
static const float  OzonePeakHeight = 25.0; // km
static const float  OzoneHalfWidth  = 15.0; // km: the tent runs from 25 − 15 to 25 + 15

// The transmittance LUT (SKY-1): x = the view direction (zenith cos), y = the height. Must match ocean_scene.cpp.
static const uint2 TransmittanceLutSize = uint2(256, 64);

// What the air does at one height. Everything per km of path.
struct MediumSample
{
    float3 scatteringRayleigh; // σs of the molecules (1/km)
    float  scatteringMie;      // σs of the aerosols (1/km), grey
    float3 extinction;         // σt = ALL scattering + ALL absorption (Rayleigh, Mie, ozone): what dims a ray (1/km)
};

// The air at height h km above the ground (h = 0 at the ground).
MediumSample SampleMedium(float h)
{
    MediumSample medium = (MediumSample)0;
    // TODO(human) SKY-1a: the three densities at height h, then the three fields (stepper board, steps 2–5).

    return medium;
}

// Where a ray meets a sphere: x = distance to the first hit (0 when the ray starts inside), y = the length of the ray
// inside the sphere; (−1, 0) = a miss. rayDirection must be unit length.
// Your own function from the old atmosphere-scatter branch (08d6ef6), unchanged.
float2 RaySphereIntersect(float3 rayOrigin, float3 rayDirection, float3 spherePos, float radius)
{
    float3 offset = rayOrigin - spherePos;
    float a = 1.0; // dotproduct of normalized rayDir
    float b = 2.0 * dot(offset, rayDirection);
    float c = dot(offset, offset) - radius * radius;
    float d = b * b - 4.0 * a * c;

    if (d > 0)
    {
        float s = sqrt(d);
        float dstToSphereNear = max(0.0, (-b - s) / (2.0 * a));
        float dstToSphereFar = (-b + s) / (2.0 * a);

        if (dstToSphereFar >= 0)
        {
            return float2(dstToSphereNear, dstToSphereFar - dstToSphereNear);
        }
    }

    return float2(-1.0, 0.0);
}

// The transmittance LUT's mapping (Bruneton 2017, as in Hillaire's RenderSkyCommon.hlsl / SkyAtmosphereCommon.hlsl).
// A texel ↔ (viewHeight = distance from the planet's CENTRE in km, viewZenithCos = cos of the angle between "up" and
// the view direction). Only directions that reach the top of the atmosphere without hitting the ground are stored.
// y: rho = the distance to the horizon point, 0 at the ground … H at the top, so most rows go to the low, dense air.
// x: d = the distance to the top along the view, d_min (straight up) … d_max (along the horizon).
void UvToTransmittanceLutParams(float2 uv, out float viewHeight, out float viewZenithCos)
{
    const float H = sqrt(TopRadius * TopRadius - BottomRadius * BottomRadius); // ≈ 1132 km
    const float rho = H * uv.y;
    viewHeight = sqrt(rho * rho + BottomRadius * BottomRadius);

    const float dMin = TopRadius - viewHeight;
    const float dMax = rho + H;
    const float d = dMin + uv.x * (dMax - dMin);
    viewZenithCos = d == 0.0 ? 1.0 : (H * H - rho * rho - d * d) / (2.0 * viewHeight * d);
    viewZenithCos = clamp(viewZenithCos, -1.0, 1.0);
}

// The inverse: where in the LUT a height + direction is stored (used to READ the LUT, SKY-2 on).
float2 TransmittanceLutParamsToUv(float viewHeight, float viewZenithCos)
{
    const float H = sqrt(max(0.0, TopRadius * TopRadius - BottomRadius * BottomRadius));
    const float rho = sqrt(max(0.0, viewHeight * viewHeight - BottomRadius * BottomRadius));

    const float discriminant = viewHeight * viewHeight * (viewZenithCos * viewZenithCos - 1.0) + TopRadius * TopRadius;
    const float d = max(0.0, -viewHeight * viewZenithCos + sqrt(discriminant)); // distance to the top of the atmosphere

    const float dMin = TopRadius - viewHeight;
    const float dMax = rho + H;
    return float2((d - dMin) / (dMax - dMin), rho / H);
}

#endif // SKY_COMMON_HLSLI
