// M3 step 6: the surface BSDF of the path tracer = glTF's metal-roughness model: a GGX microfacet specular lobe on
// top of a Lambert diffuse lobe (glTF 2.0 spec, Appendix B "BRDF Implementation").
// 6a (this round): EVALUATE it, f(ωo, ωi), used by every NEE block and by the bounce. Directions are still picked by
// cosine sampling, so every MIS pdf stays cos/π; 6b replaces the sampling with VNDF + lobe selection.
//
// What I added for you (Claude, 6a plumbing):
//   InstanceData[id].metallic, .roughness   glTF metallicFactor / roughnessFactor (0 … 1, from the Material panel)
//   GgxD, FresnelSchlick, EvalBsdf          ported from the developer's raster pixel.hlsl (same D, F and mix)
//   Pi                                      pt_common.hlsli
// Conventions in this file: n = the shading normal, ωo = towards where the light goes (the camera side, = −ray
// direction), ωi = towards where the light comes from; all unit vectors, all pointing AWAY from the surface.
// α (alpha) = roughness², glTF's convention (pbrt-v4 uses its own mapping; EV's raster pixel.hlsl squares it too).

#ifndef PT_BSDF_HLSLI
#define PT_BSDF_HLSLI

// GGX (Trowbridge-Reitz) normal distribution D(h), isotropic: the density of microfacet normals along h (1/sr).
// Ported from the developer's raster PBRCalculateNormalDistribution (OceanRenderer/shaders/pixel.hlsl), with α passed
// in instead of roughness. = pbr-book 4ed eq. 9.16 with αx = αy, written with cos θh only. α = 1 gives 1/π everywhere.
float GgxD(float nDotH, float alpha)
{
    const float a2 = alpha * alpha;
    const float denom = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / (Pi * denom * denom);
}

// TODO(human) 6a · A: Smith Λ and the height-correlated masking-shadowing G2(ωo, ωi) = 1 / (1 + Λ(ωo) + Λ(ωi))
//    Λ(ω) = (√(1 + α² tan²θ) − 1) / 2 (pbr-book eq. 9.20); you get cos θ = n · ω (> 0), so build tan²θ from it.
//    Check: straight above (cos θ = 1) gives Λ = 0, so G2 = 1 when both directions are at the normal.
float SmithLambda(float cosTheta, float alpha)
{
    return 0.0;
}

float SmithG2(float nDotO, float nDotI, float alpha)
{
    return 0.0;
}

// Schlick's Fresnel: the reflected fraction at angle cos θ between the light and the microfacet normal h.
// Ported from the raster's fresnelSchlick (pixel.hlsl).
float3 FresnelSchlick(float cosTheta, float3 f0)
{
    return f0 + (1.0 - f0) * pow(saturate(1.0 - cosTheta), 5.0);
}

// The whole BSDF f(ωo, ωi) = diffuse + specular (rgb, 1/sr), glTF metal-roughness. The same mix as the raster's point
// light (pixel.hlsl: kd = (1 − F)(1 − metallic), kd·albedo/π + D·G·F / (4 NdotV NdotL), roughness ≥ 0.04); the one
// difference is G: exact height-correlated Smith (SmithG2) instead of Schlick-GGX with k = α/2.
float3 EvalBsdf(float3 baseColor, float metallic, float roughness, float3 n, float3 wo, float3 wi)
{
    const float nDotO = dot(n, wo);
    const float nDotI = dot(n, wi);
    if (nDotO <= 0.0 || nDotI <= 0.0)
    {
        return float3(0.0, 0.0, 0.0); // a reflection BSDF: both directions on the normal's side
    }

    const float3 h = normalize(wo + wi);
    const float r = max(roughness, 0.04); // α = 0 would make D a spike of infinite height (the raster clamps the same)
    const float alpha = r * r;

    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor, metallic);
    const float3 F = FresnelSchlick(dot(wo, h), f0);
    const float3 specular = GgxD(dot(n, h), alpha) * SmithG2(nDotO, nDotI, alpha) * F / (4.0 * nDotO * nDotI);
    const float3 diffuse = (1.0 - F) * (1.0 - metallic) * baseColor / Pi;
    return diffuse + specular;
}

#endif
