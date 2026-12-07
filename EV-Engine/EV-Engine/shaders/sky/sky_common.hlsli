// SKY milestone: the Earth's atmosphere as a participating medium (Hillaire 2020, "A Scalable and Production Ready Sky
// and Atmosphere Rendering Technique", EGSR). Shared by every sky shader. Compiled at runtime (ShaderLibrary): saving
// this file or a shader that includes it while EV runs recompiles it.
//
// UNITS: everything in this file is in KILOMETRES (heights, radii, distances) and 1/km (coefficients). EV's world is
// in metres, so a camera position gets × 0.001 before it meets the sky (SKY-3).
//
// SOURCES (each constant below names the one it comes from):
// [H]  Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique", EGSR / Computer
//      Graphics Forum 39(4). Paper §4 "Atmospheric model" + Table 1 (the coefficients, the three density profiles):
//      https://sebh.github.io/publications/egsr2020.pdf#page=3 . §5.2 "Transmittance LUT": #page=4 .
//      Reference code, SetupEarthAtmosphere() (its header: "Refer to
//      https://github.com/ebruneton/precomputed_atmospheric_scattering for details"):
//      https://github.com/sebh/UnrealEngineSkyAtmosphere/blob/183ead5bdacc701b3b626347a680a2f3cd3d4fbd/Application/SkyAtmosphereCommon.cpp#L11-L51
// [B17] Bruneton 2017, "Precomputed Atmospheric Scattering: a New Implementation" (code: metres, spectrum 360–830 nm).
//      Earth constants: https://github.com/ebruneton/precomputed_atmospheric_scattering/blob/34f14e745cff948f4ca3157d1b62a445ffa7286f/atmosphere/demo/demo.cc#L208-L250
//      LUT sizes: atmosphere/constants.h in the same repo. A layer's density: GetLayerDensity, functions.glsl#L263-L267.
// [B08] Bruneton & Neyret 2008, "Precomputed Atmospheric Scattering", EGSR / CGF 27(4). [H] §4 names it (with [B17]) as
//      the source of the atmosphere model; the exact values in it are not checked yet.
// Checked against [H]'s paper + code and [B17]'s code on 2026-12-07. "(by hand)" below = my own arithmetic that links
// [B17]'s formulas to [H]'s RGB numbers, not a line from any source.

#ifndef SKY_COMMON_HLSLI
#define SKY_COMMON_HLSLI

// The planet: a sphere around its centre (the origin of the atmosphere's own space).
// Both radii: [H] EarthBottomRadius / EarthTopRadius. Bottom = [B17] kBottomRadius (6360000 m). Top: [H]'s comment:
// "100km atmosphere radius, less edge visible and it contain 99.99% of the atmosphere medium" (Kármán line);
// [B17]'s demo stops at 6420 km (60 km of air).
static const float BottomRadius = 6360.0; // the ground (km)
static const float TopRadius    = 6460.0; // the top of the atmosphere, 100 km up (km)

// Rayleigh = air molecules. They scatter blue ≈ 5.7× more than red (∝ 1/λ⁴): blue sky, red sunset. No absorption.
// Source: [H] Table 1 + §4 (density profile), code rayleigh_scattering + EarthRayleighScaleHeight. Origin: [B17] kRayleigh = 1.24062e-6 (σs = kRayleigh / λ⁴,
// λ in µm, 1/m); (by hand) at λ = 680 / 550 / 440 nm that gives 5.802 / 13.558 / 33.100 ·10⁻⁶ /m = [H]'s values in 1/km.
// Scale height: [B17] kRayleighScaleHeight = 8000 m, [B08].
static const float3 RayleighScattering  = float3(0.005802, 0.013558, 0.033100); // σs at the ground (1/km)
static const float  RayleighScaleHeight = 8.0; // km: the density is exp(−h / 8), so 37 % (1/e) of the ground's at 8 km

// Mie = aerosols (dust, haze, droplets). Grey (the same for every color) and they absorb a little:
// extinction = scattering + absorption (0.004440 = 0.003996 + 0.000444).
// Source: [H] code mie_scattering, mie_extinction + EarthMieScaleHeight (the code stores no absorption; it is σt − σs).
// NOTE: [H] Table 1 prints Mie absorption σma = 4.40·10⁻⁶ /m, but the code (and [B17]) give 0.444·10⁻⁶ /m; EV follows
// the code (a likely typo in the table: 4.40 is close to the EXTINCTION 4.44).
// Origin: [B17] kMieAngstromAlpha = 0 (so grey), kMieAngstromBeta = 5.328e-3, kMieSingleScatteringAlbedo = 0.9,
// kMieScaleHeight = 1200 m; (by hand) 5.328·10⁻³ / 1.2 km = 0.00444 /km = σt, and 0.9 · σt = 0.003996 /km = σs.
// Scale height also [B08].
static const float MieScattering  = 0.003996; // σs at the ground (1/km)
static const float MieExtinction  = 0.004440; // σt at the ground (1/km)
static const float MieScaleHeight = 1.2;      // km: the haze stays low

// Ozone: absorbs only (no scattering), in a layer around 25 km; mostly green + red, which causes the deep blue twilight sky.
// Its density is a tent: 0 at 10 km, 1 at 25 km, 0 at 40 km.
// Source: [H] Table 1 + §4 ("a tent function of width 30km centered at altitude 25km", following [B17]), code
// absorption_extinction + absorption_density (two linear layers, the same as [B17]'s).
// Origin: [B17] kOzoneCrossSection (measured at 233 K, from the Univ. of Bremen IUP reference spectra "o3spectra2011")
// × kMaxOzoneNumberDensity ("computed so as to get 300 Dobson units of ozone"). The tent is [B17]'s profile: "increasing
// linearly from 0 to 1 between 10 and 25km, and decreasing linearly from 1 to 0 between 25 and 40km" ("an approximate
// profile" from an atmospheric chemistry course PDF, page 10, linked at demo.cc#L242-L245). How [B17]'s
// spectrum became [H]'s three RGB numbers is not stated in either file (not checked by hand).
static const float3 OzoneAbsorption = float3(0.000650, 0.001881, 0.000085); // σa where the density is 1 (1/km)
static const float  OzonePeakHeight = 25.0; // km
static const float  OzoneHalfWidth  = 15.0; // km: the tent runs from 25 − 15 to 25 + 15

// The transmittance LUT (SKY-1): x = the view direction (zenith cos), y = the height. Must match ocean_scene.cpp.
// Size: [B17] constants.h TRANSMITTANCE_TEXTURE_WIDTH = 256, TRANSMITTANCE_TEXTURE_HEIGHT = 64.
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
    float densityRayleigh = exp(-h / RayleighScaleHeight);
    float densityMie = exp(-h / MieScaleHeight);
    float2 ozoneHeightFactors = float2((OzonePeakHeight - OzoneHalfWidth) / OzoneHalfWidth, (OzonePeakHeight + OzoneHalfWidth) / OzoneHalfWidth);
    // Ozone tent: 0 at peak − halfWidth, 1 at the peak, 0 at peak + halfWidth (min of the two slopes, clamped at 0).
    float densityOzone = max(0.0, min((h / OzoneHalfWidth) - ozoneHeightFactors.x, ozoneHeightFactors.y - (h / OzoneHalfWidth)));
    float3 rayleighScatter = RayleighScattering * densityRayleigh;
    float mieScatter = MieScattering * densityMie;
    float mieAbsorb = (MieExtinction * densityMie) - mieScatter;
    medium.scatteringRayleigh = rayleighScatter;
    medium.scatteringMie = mieScatter;
    medium.extinction = rayleighScatter + mieScatter + mieAbsorb + OzoneAbsorption * densityOzone;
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
