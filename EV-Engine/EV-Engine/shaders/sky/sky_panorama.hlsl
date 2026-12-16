// SKY-4a: the physical sky baked into an equirectangular panorama (2048 × 1024), so it goes the same way as an HDR
// file: BuildEnvironment turns it into the skybox cube (PanoToCubemap), the ocean's image based lighting and the path
// tracer's environment + importance map. Baked by the "Physical Sky Panorama" pass (systems/physical_sky.cpp) when
// the sun or the camera's height changed; compiled at runtime, saving this file bakes again. No sun disk: the path
// tracer has the sun as its own light (NEE + MIS), so baking it in would count it twice.

#include "sky_common.hlsli"

RWTexture2D<float4> Panorama    : register(u0);
Texture2D<float4>   SkyViewLut  : register(t0); // SKY-3: radiance per view direction (rgb)
SamplerState        LinearClamp : register(s0);

// Must match SkyPanoramaConstants in systems/physical_sky.cpp (4 root constants).
struct SkyPanoramaConstants
{
    float  cameraAltitude; // km above the ground
    float3 sunDirection;   // unit vector TOWARDS the sun, world space (+y up)
};
ConstantBuffer<SkyPanoramaConstants> Constants : register(b0);

static const float PlanetRadiusOffset = 0.01; // km: never below 10 m, as sky_view.hlsl

// The inverse of PanoToCubemap's lookup (OceanRenderer/shaders/pano_to_cubemap_CS.hlsl, "panoUV":
// u = atan2(−x, −z) / 2π, v = acos(y) / π). φ starts on −z and turns towards −x; θ starts on +y (straight up).
// The start axis gets the cos, the turn-towards axis the sin; −z and −x are negative axes, hence the minus signs.
float3 PanoramaUvToDirection(float2 uv)
{

    float phi = uv.x * 2.0 * SkyPi;
    float theta = uv.y * SkyPi;
    float cosTheta = cos(theta);
    float floorLength = sin(theta);
    float height = cosTheta;

    return float3(floorLength * -sin(phi), height, -cos(phi) * floorLength);
}

[numthreads(8, 8, 1)]
void main(uint3 threadID : SV_DispatchThreadID)
{
    uint width, height;
    Panorama.GetDimensions(width, height);
    const uint2 texel = threadID.xy;
    if (any(texel >= uint2(width, height)))
    {
        return;
    }

    // Texel centres (+ 0.5): a normal sampler reads this panorama, unlike the sky view LUT's texel / (N − 1).
    const float2 uv = float2((threadID.x + 0.5) / (float) width, ( threadID.y + 0.5) / (float) height);
    const float3 direction = PanoramaUvToDirection(uv);
    // Same lookup as sky_raster.hlsl, minus the sun disk.
    const float viewHeight = BottomRadius + max(Constants.cameraAltitude, PlanetRadiusOffset);
    const float2 angles = ViewToLutAngles(direction, Constants.sunDirection);
    const float2 skyUv = SkyViewDirectionToUv(angles.x, angles.y, viewHeight);
    const float3 sky = SampleSkyViewLut(SkyViewLut, LinearClamp, skyUv);

    Panorama[texel] = float4(sky, 1.0);
}
