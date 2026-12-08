#define BLOCK_SIZE 16
#define PI 3.14159265358979323846f

cbuffer SpecularCB : register(b0)
{
    uint cubemapSize;
    uint sampleCount;
    float roughness; // set per mip level dispatch (0.0 -> 1.0)
    float padding;
}

TextureCube<float4> environmentMap : register(t0);
RWTexture2DArray<float4> specularMap : register(u0);

SamplerState linearSampler : register(s0);

static const float3x3 RotateUV[6] =
{
    // +X
    float3x3(0, 0, 1, 0, -1, 0, -1, 0, 0),
    // -X
    float3x3(0, 0, -1, 0, -1, 0, 1, 0, 0),
    // +Y
    float3x3(1, 0, 0, 0, 0, 1, 0, 1, 0),
    // -Y
    float3x3(1, 0, 0, 0, 0, -1, 0, -1, 0),
    // +Z
    float3x3(1, 0, 0, 0, -1, 0, 0, 0, 1),
    // -Z
    float3x3(-1, 0, 0, 0, -1, 0, 0, 0, -1)
};

float RadicalInverse_VdC(uint bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

float2 Hammersley(uint i, uint N)
{
    return float2(float(i) / float(N), RadicalInverse_VdC(i));
}

float DistributionGGX(float NdotH, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    return a2 / (PI * denom * denom);
}


float3 ImportanceSampleGGX(float2 Xi, float3 N, float roughness)
{
    float a = roughness * roughness;
    float phi = 2.0 * PI * Xi.x;
    float cosTheta = sqrt((1.0 - Xi.y) / (1.0 + (a * a - 1.0) * Xi.y));
    float sinTheta = sqrt(1.0 - cosTheta * cosTheta);

    float3 H;
    H.x = cos(phi) * sinTheta;
    H.y = sin(phi) * sinTheta;
    H.z = cosTheta;

    float3 up = abs(N.z) < 0.999 ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tangent = normalize(cross(up, N));
    float3 bitangent = cross(N, tangent);

    return normalize(tangent * H.x + bitangent * H.y + N * H.z);
}

// Split-sum prefilter with n = v = r and NoL weighting: Karis 2013, "Real Shading in Unreal Engine 4", p. 5-6
// (PrefilterEnvMap). Filtered importance sampling: each sample reads the mip whose texel solid angle matches the
// sample's (GPU Gems 3 ch. 20 §20.4, eq. 13, with its +1 mip bias).
float3 Prefilter(float3 N, float sampleRoughness, uint count)
{
    float3 V = N;

    // The solid angle of a texel of the environment map that is sampled (not of the map being written): each
    // sample reads the mip whose texels are about as big as the sample's share of the lobe. Using the smaller
    // output size here read far too detailed mips, so the sun and clouds showed up as streaks and blocks on rough
    // objects.
    float envWidth, envHeight, envMipCount;
    environmentMap.GetDimensions(0, envWidth, envHeight, envMipCount);
    float saTexel = 4.0 * PI / (6.0 * envWidth * envWidth);

    float3 prefilteredColor = 0;
    float totalWeight = 0;
    for (uint i = 0u; i < count; ++i)
    {
        float2 Xi = Hammersley(i, count);
        float3 H = ImportanceSampleGGX(Xi, N, sampleRoughness);
        float3 L = normalize(2.0 * dot(V, H) * H - V);

        float NdotL = max(dot(N, L), 0.0);
        float NdotH = max(dot(N, H), 0.0);
        float HdotV = max(dot(H, V), 0.0);

        if (NdotL > 0.0)
        {
            float D = DistributionGGX(NdotH, sampleRoughness);
            float pdf = (D * NdotH / (4.0 * HdotV)) + 0.0001;
            float saSample = 1.0 / (float(count) * pdf + 0.0001);
            // One mip blurrier than the exact size hides what is left of the sampling pattern.
            float mipLevel = clamp(0.5 * log2(saSample / saTexel) + 1.0, 0.0, envMipCount - 1.0);

            prefilteredColor += environmentMap.SampleLevel(linearSampler, L, mipLevel).rgb * NdotL;
            totalWeight += NdotL;
        }
    }
    return prefilteredColor / max(totalWeight, 0.001f);
}

[numthreads(BLOCK_SIZE, BLOCK_SIZE, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
    if (DTid.x >= cubemapSize || DTid.y >= cubemapSize)
        return;

    float2 uv = (float2(DTid.xy) + 0.5f) / float(cubemapSize) * 2.0f - 1.0f;
    float3 N = normalize(mul(RotateUV[DTid.z], float3(uv, 1.0f)));

    // Roughness 0 is a mirror: GGX with alpha 0 puts every half vector on N, so every sample is L = N and one read
    // of mip 0 is exactly what any number of samples would average to.
    if (roughness == 0.0)
    {
        specularMap[DTid] = float4(environmentMap.SampleLevel(linearSampler, N, 0.0).rgb, 1.0f);
        return;
    }

    specularMap[DTid] = float4(Prefilter(N, roughness, sampleCount), 1.0f);
}