// SKY-5: the aerial perspective volume. The air between the camera and a surface adds light (in-scattering: haze) and
// dims what lies behind it (transmittance). Both depend on the view direction and the distance, so they are stored in
// a 32 × 32 × 32 volume that hangs in front of the camera: x, y = where on the screen (32 × 32 froxels), z = how far
// (32 slices, squared: more slices close by). Each froxel = the march from the camera to that froxel's distance.
// Rebuilt every frame by the "Sky Aerial Perspective" pass (camera + sun can change); sky_aerial_apply.hlsl reads it
// per pixel at the depth buffer's distance.
// Source: [H] RenderCameraVolumePS + AerialPerspectiveSliceToDepth (RenderSkyRayMarching.hlsl in
// https://github.com/sebh/UnrealEngineSkyAtmosphere, commit 183ead5).
// The march runs in world directions (+y = up at the camera, camera at (0, viewHeight, 0)): no LUT space rotation as in
// sky_view.hlsl, because the volume follows the screen, not the sun.

#include "sky_march.hlsli" // t0 = transmittance, t1 = multiple scattering, s0 = linear clamp; includes sky_common.hlsli

RWTexture3D<float4> AerialPerspective : register(u0); // rgb = in-scattered radiance, a = 1 − mean T (see C)

// Must match SkyAerialPerspectiveConstants in systems/physical_sky.cpp (24 root constants).
struct AerialPerspectiveConstants
{
    float4x4 inverseViewProjection; // inverse(view without translation × projection): NDC to world directions
    float    cameraAltitude;        // km above the ground, × the distance scale (the whole scene is scaled)
    float3   sunDirection;          // unit vector TOWARDS the sun, world space (+y up)
    float3   sunIlluminance;        // the sun's irradiance facing it, per color (as the sky view's)
    float    padding;
};
ConstantBuffer<AerialPerspectiveConstants> Constants : register(b0);

[numthreads(8, 8, 1)]
void main(uint3 threadID : SV_DispatchThreadID)
{
    const uint3 froxel = threadID; // dispatched as 4 × 4 × 32 groups of 8 × 8 × 1: one thread per froxel
    if (any(froxel >= AerialPerspectiveSize))
    {
        return;
    }

    // The froxel's cell centre to a world direction (uv y down, NDC y up; the matrix has no translation).
    float2 uv = (froxel.xy + 0.5) / AerialPerspectiveSize.xy;
    float2 NDC = uv * 2.0 - 1.0;
    NDC.y = -NDC.y;
    float4 farPoint = mul(Constants.inverseViewProjection, float4(NDC, 1.0, 1.0));
    farPoint /= farPoint.w;
    const float3 direction = normalize(farPoint.xyz);

    // Slice z's centre, squared (dense close by), in km; far slices get more march segments ([H]: 2 per slice index).
    float t = (froxel.z + 0.5) / AerialPerspectiveSize.z;
    float slice = t * t * AerialPerspectiveSize.z;
    float tMax = slice * AerialPerspectiveKmPerSlice;
    float steps = max(1.0, (froxel.z + 1.0) * 2.0);

    const float viewHeight = BottomRadius + max(Constants.cameraAltitude, PlanetRadiusOffset);
    const float3 origin = float3(0.0, viewHeight, 0.0);
    const SkyMarchResult march = IntegrateSkyView(origin, direction, Constants.sunDirection, tMax, steps);

    // rgb = haze for the real sun; a = 1 − mean T (a blend has one alpha, so T is grey).
    const float meanT = dot(march.transmittance, float3(1.0, 1.0, 1.0) / 3.0);
    AerialPerspective[froxel] = float4(march.radiance * Constants.sunIlluminance, 1.0 - meanT);
}
