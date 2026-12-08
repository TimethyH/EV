// SKY-3c: the raster sky. Every pixel turns its view direction into the sky view LUT's uv (SKY-3a's mapping run
// backwards) and reads the sky's radiance there; the sun disk goes on top, dimmed by the air between the camera and
// space. Drawn at depth 1 by the "Physical Sky" pass (ocean_scene.cpp).
// Source: [H] §5.3 (https://sebh.github.io/publications/egsr2020.pdf#page=4); SkyViewLutParamsToUv (RenderSkyCommon.hlsl),
// the sky view branch of RenderSkyRayMarchingPS and GetSunLuminance (RenderSkyRayMarching.hlsl) in
// https://github.com/sebh/UnrealEngineSkyAtmosphere.

#include "sky_common.hlsli"

Texture2D<float4> SkyViewLut       : register(t0); // SKY-3b: radiance per view direction (rgb)
Texture2D<float4> TransmittanceLut : register(t1); // SKY-1
SamplerState      LinearClamp      : register(s0);

// Must match SkyRasterConstants in ocean_scene.cpp (8 root constants).
struct SkyRasterConstants
{
    float  cameraAltitude;  // km above the ground
    float3 sunDirection;    // unit vector TOWARDS the sun, world space (+y up)
    float  sunCosRadius;    // cos of the sun disk's angular RADIUS
    float3 sunDiskRadiance; // E / Ω per color above the atmosphere (0 when "Sun disk" is off)
};
ConstantBuffer<SkyRasterConstants> Constants : register(b1);

static const float PlanetRadiusOffset = 0.01; // km: never below 10 m, as sky_view.hlsl

struct SkyRasterPsInput
{
    float3 direction : TEXCOORD0; // world space, not unit length
    float4 position  : SV_POSITION;
};

// T to the top of the atmosphere (SKY-1), only for rays that don't hit the ground.
float3 SampleTransmittanceLut(float viewHeight, float viewZenithCos)
{
    const float2 uv = TransmittanceLutParamsToUv(viewHeight, viewZenithCos);
    return TransmittanceLut.SampleLevel(LinearClamp, uv, 0).rgb;
}

// uv 0 … 1 with the edge texel centres on 0 and 1 (as SkyViewUvToDirection), onto the texture's own 0 … 1.
float3 SampleSkyViewLut(float2 uv)
{
    const float2 size = float2(SkyViewLutSize);
    const float2 texcoord = (saturate(uv) * (size - 1.0) + 0.5) / size;
    return SkyViewLut.SampleLevel(LinearClamp, texcoord, 0).rgb;
}

// (the view's zenith cos, cos φ): φ = the azimuth between the view and the sun measured AROUND up, from the two
// floor shadows (x, z). Straight up every φ reads the same LUT value, so the length-0 guard can return any cos φ.
float2 ViewToLutAngles(float3 direction, float3 sunDirection)
{
    float height = direction.y;
    float2 camFloor = direction.xz;
    float2 sunFloor = sunDirection.xz;
    float magnitude = length(camFloor) * length(sunFloor);
    float cosPhi = dot(camFloor, sunFloor) / (magnitude > 0.0001 ? magnitude : 1.0);

    return float2(height, clamp(cosPhi, -1.0, 1.0));
}

// The sun disk along direction: inside the cone of radius ρ and not behind the planet, its radiance × T along the view.
float3 SunDisk(float3 direction, float3 sunDirection, float viewHeight, float viewZenithCos)
{
    if (dot(direction, sunDirection) < Constants.sunCosRadius)
        return float3(0.0, 0.0, 0.0);
    const float3 camera = float3(0.0, viewHeight, 0.0);
    if (RaySphereIntersect(camera, direction, float3(0.0, 0.0, 0.0), BottomRadius).x >= 0.0)
        return float3(0.0, 0.0, 0.0); // T is only stored for rays that reach the top
    return Constants.sunDiskRadiance * SampleTransmittanceLut(viewHeight, viewZenithCos);
}

float4 main(SkyRasterPsInput input) : SV_Target
{
    const float3 direction = normalize(input.direction);
    const float viewHeight = BottomRadius + max(Constants.cameraAltitude, PlanetRadiusOffset);

    const float2 angles = ViewToLutAngles(direction, Constants.sunDirection);
    const float2 uv = SkyViewDirectionToUv(angles.x, angles.y, viewHeight);

    const float3 sky = SampleSkyViewLut(uv);
    return float4(sky + SunDisk(direction, Constants.sunDirection, viewHeight, angles.x), 1.0);
}
