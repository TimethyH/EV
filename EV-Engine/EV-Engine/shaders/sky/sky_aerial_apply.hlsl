// SKY-5: aerial perspective on everything the raster passes drew (ocean + models). A full-screen pass after "Objects":
// per pixel the distance to the surface (from the depth buffer) picks a point in the aerial perspective volume
// (sky_aerial_perspective.hlsl), and the blend puts the air on top: final = surface × (1 − a) + rgb = surface × T + haze.
// Sky pixels (depth 1) are skipped: the sky view LUT already holds the air all the way out.
// Vertex shader: sky_raster_vs.hlsl (one full-screen triangle). Blend state (systems/physical_sky.cpp
// CreateSkyAerialApplyPipelineState): color = src × 1 + dst × (1 − src.a), the target's alpha kept.
// Source: [H] the FASTAERIALPERSPECTIVE_ENABLED branch of RenderRayMarchingPS (RenderSkyRayMarching.hlsl in
// https://github.com/sebh/UnrealEngineSkyAtmosphere, commit 183ead5).

#include "sky_common.hlsli"

Texture3D<float4> AerialPerspective : register(t0); // rgb = haze, a = 1 − mean T (SKY-5 C)
Texture2D<float>  SceneDepth        : register(t1); // the raster depth buffer, 0 = near … 1 = far / nothing drawn
SamplerState      LinearClamp       : register(s0);

// Must match SkyAerialApplyConstants in systems/physical_sky.cpp (20 root constants).
struct AerialApplyConstants
{
    float4x4 inverseProjection; // clip space to view space (the camera's, as the path tracer's InverseProjection)
    float2   viewportSize;      // pixels (the Scene panel)
    float    distanceScale;     // the panel's slider: 1 = real air, 20 = the scene is read as 20 × bigger
    float    padding;
};
ConstantBuffer<AerialApplyConstants> Constants : register(b1);

struct SkyRasterPsInput // sky_raster_vs.hlsl's output (direction unused here)
{
    float3 direction : TEXCOORD0;
    float4 position  : SV_POSITION; // xy = the pixel's centre in pixels (x + 0.5, y + 0.5)
};

// The distance from the camera to the surface this pixel shows, in metres: back from (uv, depth) to view space.
float ViewDistanceMetres(float2 uv, float depth)
{
    float2 ndc = uv * 2.0 - 1.0;
    ndc.y = -ndc.y; // NDC y points up, uv y down
    float4 viewPoint = mul(Constants.inverseProjection, float4(ndc, depth, 1.0));
    viewPoint /= viewPoint.w;
    return length(viewPoint.xyz); // the camera sits at the view space origin
}

float4 main(SkyRasterPsInput input) : SV_Target
{
    const float depth = SceneDepth[uint2(input.position.xy)];
    if (depth >= 1.0)
    {
        discard; // the sky: nothing drawn here
    }
    const float2 uv = input.position.xy / Constants.viewportSize;
    const float distanceKm = ViewDistanceMetres(uv, depth) * 0.001 * Constants.distanceScale; // the volume's units
    float slice = distanceKm / AerialPerspectiveKmPerSlice;

    // Near fade ([H]): haze and 1 − T grow about linearly from 0, so below slice 0.5 read slice 0.5 and scale it down.
    float weight = 1.0;
    if (slice < 0.5)
    {
        weight = slice * 2.0;
        slice = 0.5;
    }
    float t = sqrt(saturate(slice / AerialPerspectiveSize.z)); // undo the volume's squared slices
    return AerialPerspective.SampleLevel(LinearClamp, float3(uv, t), 0) * weight;
}
