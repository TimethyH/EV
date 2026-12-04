// Mip 0 of the sky's importance map (EnvImportance in pt_common.hlsli): equirectangular, u = φ / 2π, v = θ / π.
// Rebuilt by the "Env Importance" pass when the sky changes or this file is saved; env_importance_mips.hlsl does the rest.

#include "pt_common.hlsli"

RWTexture2D<float> Weights : register(u0);

// Cube mip 1 (512² per face) matches 4 × 4 sub-samples per texel, so a small sun can't fall between two samples.
static const float ImportanceCubeMip = 1.0;
static const uint SubSamples = 4; // per texel and per axis

// Weight of one direction: luminance × sin θ.
float ImportanceWeight(float2 uv)
{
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

    // Average over a 4 × 4 grid of sub-cell centres, so the texel stands for its whole patch of sky.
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
