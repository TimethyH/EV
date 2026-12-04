// M3 step 5a: mip 0 of the environment's importance map (EnvImportance in pt_common.hlsli). Compiled at runtime
// (ShaderLibrary::LoadSource("env_importance", L"cs_6_6")); the "Env Importance" pass in ocean_scene.cpp runs it again
// when the sky changes or when this file is saved. env_importance_mips.hlsl then averages it down to 1 × 1.
//
// The map is an equirectangular picture of the sky (like the .hdr panoramas): texel (x, y) of the N × N map covers
//   φ (the angle AROUND the up axis +y)  from 2π·x/N to 2π·(x+1)/N, so u = φ / 2π,
//   θ (the angle DOWN from +y)           from  π·y/N to  π·(y+1)/N, so v = θ / π   (row 0 = straight up).
// A texel's value says how often step 5b's sampler should pick a direction inside it (only ratios matter: a texel with
// twice the weight is picked twice as often).

#include "pt_common.hlsli"

RWTexture2D<float> Weights : register(u0); // mip 0 of the importance map (R32_FLOAT)

// The cubemap mip the weights read. Mip 1 (512² per face) is about as fine as the 4 × 4 sub-samples per texel below,
// so together they see every part of the sky once, and a small bright sun can't fall between two samples.
static const float ImportanceCubeMip = 1.0;
static const uint SubSamples = 4; // per texel and per axis

// The weight of ONE direction, given by its map coordinates uv (0…1 each; see the top of this file for u → φ, v → θ).
float ImportanceWeight(float2 uv)
{
    // Make UV a direction (EquirectDirection in pt_common.hlsli: the same mapping SampleEnvironment uses)
    float theta = Pi * uv.y;
    float3 direction = EquirectDirection(uv);
    float3 radiance = Environment.SampleLevel(LinearClampSampler, direction, ImportanceCubeMip).rgb;
    float weight = Luminance(radiance) * sin(theta); // × sin θ: the Jacobian, polar texels cover little sky
    return weight;
}

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint width, height;
    Weights.GetDimensions(width, height);
    const uint2 texel = dispatchThreadID.xy;
    if (any(texel >= uint2(width, height)))
    {
        return;
    }

    // The average over a 4 × 4 grid of points inside the texel (each at the centre of its sub-cell), so the texel's
    // weight stands for its whole patch of sky, not for one point of it.
    float sum = 0.0;
    for (uint j = 0; j < SubSamples; ++j)
    {
        for (uint i = 0; i < SubSamples; ++i)
        {
            const float2 uv = (float2(texel) + (float2(i, j) + 0.5) / SubSamples) / float2(width, height);
            sum += ImportanceWeight(uv);
        }
    }
    Weights[texel] = sum / (SubSamples * SubSamples);
}
