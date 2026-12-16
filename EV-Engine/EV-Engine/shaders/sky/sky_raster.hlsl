// SKY-3c: the raster sky. Every pixel turns its view direction into the sky view LUT's uv (SKY-3a's mapping run
// backwards) and reads the sky's radiance there; the sun disk goes on top, dimmed by the air between the camera and
// space. Drawn at depth 1 by the "Physical Sky" pass (systems/physical_sky.cpp).
// Source: [H] §5.3 (https://sebh.github.io/publications/egsr2020.pdf#page=4); SkyViewLutParamsToUv (RenderSkyCommon.hlsl),
// the sky view branch of RenderSkyRayMarchingPS and GetSunLuminance (RenderSkyRayMarching.hlsl) in
// https://github.com/sebh/UnrealEngineSkyAtmosphere.

#include "sky_common.hlsli"

Texture2D<float4> SkyViewLut       : register(t0); // SKY-3b: radiance per view direction (rgb)
Texture2D<float4> TransmittanceLut : register(t1); // SKY-1
SamplerState      LinearClamp      : register(s0);

// Must match SkyRasterConstants in systems/physical_sky.cpp (8 root constants).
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

// ViewToLutAngles + SampleSkyViewLut are in sky_common.hlsli (the SKY-4 panorama bake uses them too).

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

    const float3 sky = SampleSkyViewLut(SkyViewLut, LinearClamp, uv);
    return float4(sky + SunDisk(direction, Constants.sunDirection, viewHeight, angles.x), 1.0);
}
