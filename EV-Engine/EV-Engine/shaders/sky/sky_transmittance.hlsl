// SKY-1: the transmittance LUT. One thread per texel; the texel stands for a height + a view direction
// (UvToTransmittanceLutParams). Compiled at runtime by ShaderLibrary::LoadSource("sky_transmittance", L"cs_6_6"),
// rebuilt by the "Sky Transmittance LUT" pass in ocean_scene.cpp whenever this file or sky_common.hlsli is saved.
// Look at it in the Textures panel, then "Sky Transmittance LUT" (top row = the ground, bottom row = 100 km up).

#include "sky_common.hlsli"

RWTexture2D<float4> TransmittanceLut : register(u0);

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

    // SKY-1a check view (replaced by the real transmittance in SKY-1b): the three DENSITIES of this row's height, read
    // back out of SampleMedium. Red = Rayleigh, green = Mie, blue = ozone, each 1 at its densest.
    const MediumSample medium = SampleMedium(viewHeight - BottomRadius);
    const float densityRayleigh = medium.scatteringRayleigh.b / RayleighScattering.b;
    const float densityMie = medium.scatteringMie / MieScattering;
    const float densityOzone = (medium.extinction.g - medium.scatteringRayleigh.g - densityMie * MieExtinction)
        / OzoneAbsorption.g;
    TransmittanceLut[texel] = float4(densityRayleigh, densityMie, densityOzone, 1.0);
}
