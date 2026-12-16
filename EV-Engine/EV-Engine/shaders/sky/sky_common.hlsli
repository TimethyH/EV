// SKY: the Earth's atmosphere as a participating medium, shared by every sky shader (compiled at runtime, hot reload).
// Units: km and 1/km (EV's world is in metres, so × 0.001 before it meets the sky).
//
// Sources (derivations + checks: docs/path-tracing/paper-notes.md, "SKY"):
// [H]   Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique", EGSR.
//       §4 + Table 1: https://sebh.github.io/publications/egsr2020.pdf#page=3
//       Code: https://github.com/sebh/UnrealEngineSkyAtmosphere/blob/183ead5bdacc701b3b626347a680a2f3cd3d4fbd/Application/SkyAtmosphereCommon.cpp#L11-L51
// [B17] Bruneton 2017, "Precomputed Atmospheric Scattering: a New Implementation" (where [H]'s values come from):
//       https://github.com/ebruneton/precomputed_atmospheric_scattering/blob/34f14e745cff948f4ca3157d1b62a445ffa7286f/atmosphere/demo/demo.cc#L208-L250

#ifndef SKY_COMMON_HLSLI
#define SKY_COMMON_HLSLI

// The planet, centred at the origin of the atmosphere's space. [H] (100 km of air; [B17] uses 60 km).
static const float BottomRadius = 6360.0; // the ground (km)
static const float TopRadius    = 6460.0; // the top of the atmosphere, 100 km up (km)

// Rayleigh = air molecules: scatter ∝ 1/λ⁴ (blue sky, red sunset), no absorption. [H] Table 1 + §4.
static const float3 RayleighScattering  = float3(0.005802, 0.013558, 0.033100); // σs at the ground (1/km)
static const float  RayleighScaleHeight = 8.0; // km: the density is exp(−h / 8), so 37 % (1/e) of the ground's at 8 km

// Mie = aerosols (haze): grey, and they absorb a little (σt − σs). [H] code (its Table 1 prints 4.40 for the absorption,
// a likely typo: the code and [B17] give 0.444·10⁻⁶ /m).
static const float MieScattering  = 0.003996; // σs at the ground (1/km)
static const float MieExtinction  = 0.004440; // σt at the ground (1/km)
static const float MieScaleHeight = 1.2;      // km: the haze stays low

// Ozone: absorbs only (mostly green + red: the deep blue twilight), a tent from 10 to 40 km. [H] Table 1 + §4, from [B17].
static const float3 OzoneAbsorption = float3(0.000650, 0.001881, 0.000085); // σa where the density is 1 (1/km)
static const float  OzonePeakHeight = 25.0; // km
static const float  OzoneHalfWidth  = 15.0; // km: the tent runs from 25 − 15 to 25 + 15

// The ground: a grey Lambert surface. [B17] demo.cc kGroundAlbedo = 0.1 ([H]'s Earth preset sets 0, a black planet).
static const float3 GroundAlbedo = float3(0.1, 0.1, 0.1); // unitless, 0 … 1: the share of light the ground reflects

// The transmittance LUT (SKY-1): x = the view direction, y = the height. Size as in [B17]; must match systems/physical_sky.cpp.
static const uint2 TransmittanceLutSize = uint2(256, 64);

// The multiple scattering LUT (SKY-2): x = cos of the sun's zenith angle, y = the height. 32 × 32 as in [H] §5.5;
// must match systems/physical_sky.cpp.
static const uint MultiScatLutSize = 32;

// The sky view LUT (SKY-3): x = the view azimuth from the sun's, y = the view zenith angle (the horizon in the middle).
// 192 × 108 as in [H] §5.3; must match systems/physical_sky.cpp.
static const uint2 SkyViewLutSize = uint2(192, 108);

// The aerial perspective volume (SKY-5): x, y = the screen in 32 × 32 froxels, z = 32 distance slices from the camera.
// Slice count as [H]'s code (RenderSkyRayMarching.hlsl AP_SLICE_COUNT = 32); must match systems/physical_sky.cpp.
static const uint3 AerialPerspectiveSize = uint3(32, 32, 32);
// km of (scaled) distance per slice unit: distance = slice × this. [H] AP_KM_PER_SLICE = 4 (a 128 km reach). EV: 1,
// because EV's scene ends at ~1 km × the distance scale (the panel's slider, at most 32), so 32 km is enough.
static const float AerialPerspectiveKmPerSlice = 1.0;

static const float SkyPi = 3.14159265358979; // own name: pt_common.hlsli already has Pi, and SKY-5 includes both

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

// The transmittance LUT's mapping ([B17], as in [H]'s code): a texel to (viewHeight from the planet's CENTRE in km,
// viewZenithCos). Only rays that reach the top without hitting the ground; most rows go to the low, dense air.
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

// The sky view LUT's mapping (SKY-3a, [H] §5.3): the view direction texel uv stores, as seen from a camera viewHeight km
// from the planet's CENTRE. uv = 0 … 1 with the edge texel CENTRES on 0 and 1 (sky_view.hlsl's main).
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

// SKY-3c: the inverse of SkyViewUvToDirection. Where in the LUT (uv, 0 … 1, as above) a view is stored whose zenith cos
// is viewZenithCos and whose azimuth from the sun has the cos cosPhi, seen from viewHeight km from the planet's CENTRE.
// uv.y undoes 3a's rows (the half from θ against π − β, then the square), uv.x undoes cos φ = 1 − 2u².
float2 SkyViewDirectionToUv(float viewZenithCos, float cosPhi, float viewHeight)
{
    const float beta = asin(BottomRadius / viewHeight);
    const float zenith = SkyPi - beta;
    const float angle = acos(clamp(viewZenithCos, -1.0, 1.0));
    float v;
    if (angle < zenith)
    {
        const float a = sqrt(saturate(1.0 - angle / zenith));
        v = (1.0 - a) * 0.5;
    }
    else
    {
        const float a = sqrt(saturate((angle - zenith) / beta));
        v = (1.0 + a) * 0.5;
    }
    const float u = sqrt(saturate((1.0 - cosPhi) * 0.5));
    return float2(u, v);
}

// SKY-3c (moved here in SKY-4, the panorama bake uses it too): (the view's zenith cos, cos φ). φ = the azimuth between
// the view and the sun measured AROUND up, from the two floor shadows (x, z). Straight up every φ reads the same LUT
// value, so the length-0 guard can return any cos φ.
float2 ViewToLutAngles(float3 direction, float3 sunDirection)
{
    float height = direction.y;
    float2 camFloor = direction.xz;
    float2 sunFloor = sunDirection.xz;
    float magnitude = length(camFloor) * length(sunFloor);
    float cosPhi = dot(camFloor, sunFloor) / (magnitude > 0.0001 ? magnitude : 1.0);

    return float2(height, clamp(cosPhi, -1.0, 1.0));
}

// SKY-3c (moved here in SKY-4): read the sky view LUT at uv 0 … 1 with the edge texel centres on 0 and 1 (as
// SkyViewUvToDirection), remapped onto the texture's own 0 … 1.
float3 SampleSkyViewLut(Texture2D<float4> skyViewLut, SamplerState linearClamp, float2 uv)
{
    const float2 size = float2(SkyViewLutSize);
    const float2 texcoord = (saturate(uv) * (size - 1.0) + 0.5) / size;
    return skyViewLut.SampleLevel(linearClamp, texcoord, 0).rgb;
}

#endif // SKY_COMMON_HLSLI
