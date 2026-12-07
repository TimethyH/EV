// SKY-1: the transmittance LUT. Each texel = a height + a view direction; it stores T = exp(−τ), the light per channel
// that survives the straight path to the top of the atmosphere. Rebuilt by the "Sky Transmittance LUT" pass on save.
// Source: Hillaire 2020 §5.2 (https://sebh.github.io/publications/egsr2020.pdf#page=4) + RenderTransmittanceLutPS:
// https://github.com/sebh/UnrealEngineSkyAtmosphere/blob/183ead5bdacc701b3b626347a680a2f3cd3d4fbd/Resources/RenderSkyRayMarching.hlsl#L547-L567

#include "sky_common.hlsli"

RWTexture2D<float4> TransmittanceLut : register(u0);

static const float TransmittanceSteps = 40.0; // segments per path, as in Hillaire's RenderTransmittanceLutPS

// T from a point viewHeight km from the planet's CENTRE, looking along viewZenithCos, to the top of the atmosphere.
float3 TransmittanceToTop(float viewHeight, float viewZenithCos)
{
    // The point straight above the centre, the ray in the xy plane (the LUT only depends on height + angle).
    float3 rayOrigin = float3(0.0, viewHeight, 0.0);
    float3 rayDirection = float3(sqrt(1.0 - viewZenithCos * viewZenithCos), viewZenithCos, 0.0); // a2 + b2 = 1.0
    float rayLength = RaySphereIntersect(rayOrigin, rayDirection, float3(0.0, 0.0, 0.0), TopRadius).y;
    
    // Optical depth τ = Σ σt · dt over equal segments, sampled at their midpoint (more accurate here than Hillaire's 0.3).
    float t = 0.0;
    float3 opticalDepth = 0.0;
    float segmentLength = rayLength / TransmittanceSteps;
    for (int i = 0; i < TransmittanceSteps; i++)
    {
        float3 p = rayOrigin + rayDirection * (t + segmentLength * 0.5); // midpoint of the segment
        float h = length(p) - BottomRadius; // height above the ground
        MediumSample medium = SampleMedium(h);
        t += segmentLength;
        opticalDepth += medium.extinction * segmentLength;
    }
    
    return exp(-opticalDepth);
}

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    const uint2 texel = dispatchThreadID.xy;
    if (any(texel >= TransmittanceLutSize))
    {
        return;
    }

    const float2 uv = (texel + 0.5) / float2(TransmittanceLutSize);
    float viewHeight;    // km from the planet's centre
    float viewZenithCos; // cos of the angle between up and the view direction
    UvToTransmittanceLutParams(uv, viewHeight, viewZenithCos);

    TransmittanceLut[texel] = float4(TransmittanceToTop(viewHeight, viewZenithCos), 1.0);
}
