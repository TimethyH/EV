// M3 step 6: the surface BSDF of the path tracer = glTF's metal-roughness model: a GGX microfacet specular lobe on
// top of a Lambert diffuse lobe (glTF 2.0 spec, Appendix B "BRDF Implementation").
// 6a: EvalBsdf = f(ωo, ωi). 6b: SampleBsdf picks ωi (a lobe, then VNDF for the specular one), PdfBsdf = its pdf.
// 6d: smooth glass (KHR_materials_transmission + _ior), a separate delta BSDF at the end of this file.
// Conventions in this file: n = the shading normal, ωo = towards where the light goes (the camera side, = −ray
// direction), ωi = towards where the light comes from; all unit vectors, all pointing AWAY from the surface.
// α (alpha) = roughness², glTF's convention (pbrt-v4 uses its own mapping; EV's raster pixel.hlsl squares it too).

#ifndef PT_BSDF_HLSLI
#define PT_BSDF_HLSLI

#include "pt_common.hlsli"

// GGX (Trowbridge-Reitz) normal distribution D(h), isotropic: the density of microfacet normals along h (1/sr).
// Ported from the developer's raster PBRCalculateNormalDistribution (OceanRenderer/shaders/pixel.hlsl), with α passed
// in instead of roughness. = pbr-book 4ed eq. 9.16 with αx = αy, written with cos θh only. α = 1 gives 1/π everywhere.
float GgxD(float nDotH, float alpha)
{
    const float a2 = alpha * alpha;
    const float denom = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / (Pi * denom * denom);
}

// Smith Λ for GGX (pbr-book 4ed eq. 9.20) and the height-correlated masking-shadowing G2 = 1 / (1 + Λo + Λi)
// (eq. 9.22). cos θ > 0 is guaranteed by EvalBsdf, so tan²θ = (1 − cos²θ) / cos²θ never divides by 0.
float SmithLambda(float cosTheta, float alpha)
{
    float cos2 = cosTheta * cosTheta;
    float sin2 = 1.0 - cos2;
    float tan2 = sin2 / cos2;
    float smith = (sqrt( 1.0 + alpha * alpha * tan2) - 1.0) / 2.0;

	return smith;
}

float SmithG2(float nDotO, float nDotI, float alpha)
{
    return 1.0 / (1.0 + SmithLambda(nDotO, alpha) + SmithLambda(nDotI, alpha));
}

float SmithG1(float nDotV, float alpha)
{
	float G1 = 1.0 / (1.0 + SmithLambda(nDotV, alpha));
	return G1;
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

// ---- 6b: sampling ------------------------------------------------------------------------------------------------

// Chance to pick the specular lobe: its share of the reflected light, estimated with Fresnel at ωo (the specular
// lobe's albedo ≈ F(n·ωo)) against the diffuse lobe's (1 − F)(1 − metallic)·baseColor. A metal gives 1 (no diffuse).
// Any value in (0, 1] keeps the estimate unbiased as long as PdfBsdf uses the SAME value; a good one only lowers
// noise. The 0.1 floor keeps sharp highlights on plastic from being picked too rarely. (A common heuristic: the
// lobe's chance from its estimated albedo; knowledge.md §3.6 "Lobe selection".)
float SpecularProbability(float3 baseColor, float metallic, float nDotO)
{
    const float3 f0 = lerp(float3(0.04, 0.04, 0.04), baseColor, metallic);
    const float3 F = FresnelSchlick(nDotO, f0);
    const float specular = Luminance(F);
    const float diffuse = Luminance((1.0 - F) * (1.0 - metallic) * baseColor);
    if (diffuse <= 0.0)
    {
        return 1.0; // a metal or a black base color: the diffuse lobe is 0, never pick it
    }
    return max(specular / (specular + diffuse), 0.1);
}

// A microfacet normal h picked with the GGX distribution of VISIBLE normals for ωo (Heitz 2018, JCGT 7(4)), with the
// spherical-cap method of Dupuy & Benyoub 2023, "Sampling Visible GGX Normals with Spherical Caps" (arXiv
// 2306.05044, HPG 2023): Listing 1 = the stretch around it, Listing 3 = the cap. pdf of h: pbr-book 4ed eq. 9.23.
// Local frame: the normal = +z. u = two random numbers in [0, 1).
float3 SampleGgxVndf(float2 u, float3 woLocal, float alpha)
{
    // 1. Stretch: scaling x, y by α turns the GGX surface into the α = 1 case, a plain hemisphere of unit normals.
    const float3 woStd = normalize(float3(alpha * woLocal.xy, woLocal.z));

    // 2. A uniform point on the spherical cap z ∈ [−woStd.z, 1] around +z (Listing 3); the halfway vector between it
    //    and ωo is a visible normal (the floor keeps it above the surface).
    float z = 1.0 - u.y * (1.0 + woStd.z);
    float sinTheta = sqrt(max(0.0, 1.0 - z * z));
    float phi = 2.0 * Pi * u.x;
    float3 dir = float3(sinTheta * cos(phi), sinTheta * sin(phi), z);
	float3 hStd = dir + woStd;

    // 3. Unstretch: back to the GGX surface with roughness α (normals scale the other way, so normalize).
    return normalize(float3(alpha * hStd.xy, hStd.z));
}

// The pdf (per sr) that SampleBsdf picks ωi, for the whole BSDF: both lobes, each weighted by its chance to be
// picked (one-sample MIS over the lobes, knowledge.md §3.6). 0 if either direction is below the surface.
float PdfBsdf(float3 baseColor, float metallic, float roughness, float3 n, float3 wo, float3 wi)
{
    const float nDotO = dot(n, wo);
    const float nDotI = dot(n, wi);
    if (nDotO <= 0.0 || nDotI <= 0.0)
    {
        return 0.0;
    }

    const float3 h = normalize(wo + wi);
    const float r = max(roughness, 0.04);
    const float alpha = r * r;
    const float pSpec = SpecularProbability(baseColor, metallic, nDotO);

    // Specular: VNDF pdf of h (pbr-book 4ed eq. 9.23) ÷ 4(ωo·h) for the mirror = G1(ωo) D(h) / (4 cos θo).
    float pdfSpec = SmithG1(nDotO, alpha) * GgxD(dot(n,h), alpha) / (4.0 * nDotO);
    float pdfDiffuse = nDotI / Pi;
    // Either lobe can make ωi, so the pdf = each lobe's chance × its pdf (the same pSpec as SampleBsdf).
    float pDiffuse = 1.0 - pSpec;
	return pSpec * pdfSpec + pDiffuse * pdfDiffuse;
}

// Picks the bounce direction ωi (unit, world) for the surface (n, ωo): first a lobe, then a direction from that lobe.
// The caller weighs it with EvalBsdf · cos / PdfBsdf: the pdf of the WHOLE BSDF, not only the lobe it picked.
float3 SampleBsdf(float3 baseColor, float metallic, float roughness, float3 n, float3 wo, inout uint rng)
{
    const float r = max(roughness, 0.04);
    const float alpha = r * r;
    const float pSpec = SpecularProbability(baseColor, metallic, dot(n, wo));

    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(n, tangent, bitangent);
    const float3 woLocal = float3(dot(wo, tangent), dot(wo, bitangent), dot(wo, n)); // ωo in the frame where n = +z

    // The lobe coin (the same pSpec as PdfBsdf). Specular: a visible normal h, to world, then ωo mirrored in it
    // (= reflect(−ωo, h)); can land below the surface, which PdfBsdf/EvalBsdf turn into 0. Diffuse: cosine.
    if (RandomFloat(rng) < pSpec)
    {
	    float3 hLocal = SampleGgxVndf(float2(RandomFloat(rng), RandomFloat(rng)), woLocal, alpha);
        float3 h = float3(hLocal.x * tangent + hLocal.y * bitangent + hLocal.z * n);
	    float3 wi = -wo - 2.0 * dot(h, -wo) * h;
        return wi;
    }
	else
	{
		return CosineSampleHemisphere(n, rng);
	}
}

// ---- 6d: smooth glass (a delta BSDF) ------------------------------------------------------------------------------
// Reflect a share F, refract the rest (Snell); a delta lobe, so it is only sampled (no pdf, no NEE).
// eta = η_t / η_i = far side ÷ ωo's side (entering glass 1.5, leaving ≈ 0.667). The cos into FresnelDielectric is
// clamped (the smooth n can dip below ωo at a silhouette); RefractDirection needs no clamp (its split is exact).
// Source: pbrt-v4 src/pbrt/util/scattering.h (FrDielectric, Refract), src/pbrt/bxdfs.cpp (DielectricBxDF::Sample_f).

struct GlassSample
{
    float3 direction; // ωi, unit, world
    float3 weight;    // f · |cos| / pdf of this choice: multiply the throughput with it (6f: 0 = a lost sample)
    bool refracted;   // true = transmitted (far side), false = reflected (ωo's side)
};

// The exact unpolarized Fresnel reflectance: mean of r∥² and r⊥²; total internal reflection = 1.
float FresnelDielectric(float cosThetaI, float eta)
{
	// squared values
    float sinThetaI2 = 1.0 - cosThetaI * cosThetaI;
	float sinThetaT2 = sinThetaI2 / (eta * eta);
    if (sinThetaT2 >= 1.0)
    {
        return 1.0;
    }
    float cosThetaT = sqrt(1.0 - sinThetaT2);
    float rParallel = (eta * cosThetaI - cosThetaT) / (eta * cosThetaI + cosThetaT);
    float rPerpendicular = (cosThetaI - eta * cosThetaT) / (cosThetaI + eta * cosThetaT);

    float F = (rParallel * rParallel + rPerpendicular * rPerpendicular) * 0.5;
    return F;
}

// Snell's law as a vector: the surface part of ωo flips and scales by 1/eta, the normal part becomes −cosθt n.
// false on total internal reflection. Same as HLSL refract(-wo, n, 1.0 / eta).
bool RefractDirection(float3 wo, float3 n, float eta, out float3 wi)
{
    float cosThetaI = dot(wo, n);
    float3 up = cosThetaI * n;
    float3 xLength = wo - up; // sin ThetaI scaled
    float3 xTLength = -xLength / eta; // sin ThetaT
    if (dot(xTLength, xTLength) >= 1.0)
    {
        wi = float3(0.0, 0.0, 0.0);
        return false;
    }
    float3 nT = -sqrt(1.0 - dot(xTLength, xTLength)) * n;


    wi = xTLength + nT;
    return true;
}

// One choice per hit: reflect with chance F (weight 1) or refract (weight 1/eta², radiance mode); a refraction that
// fails by rounding falls back to the mirror.
GlassSample SampleSmoothGlass(float3 n, float3 wo, bool entering, float ior, inout uint rng)
{
    GlassSample result;

    float eta = entering ? ior : 1.0 / ior;
    float F = FresnelDielectric(clamp(dot(wo, n), 0.0, 1.0), eta);
    float3 wi = float3(0.0, 0.0, 0.0);
	if (RandomFloat(rng) < F)
    {
	    // reflect
    }
	else
	{
        if (RefractDirection(wo, n, eta, wi))
        {
            float w = 1.0 / (eta * eta);
            result.direction = wi;
            result.weight = float3(w, w, w);
            result.refracted = true;
            return result;
        }
    }
    result.
        direction = reflect(-wo, n);
    result.weight = float3(1.0, 1.0, 1.0);
    result.refracted = false;
    return result;
}

// ---- 6e: tinted glass (Beer–Lambert, KHR_materials_volume) --------------------------------------------------------
// The share of light (rgb) that survives `distance` metres inside the glass. glTF: white light becomes
// attenuationColor after attenuationDistance; distance 0 = not set (infinite) = no absorption.
float3 BeerLambertTransmittance(float3 attenuationColor, float attenuationDistance, float distance)
{
    // T = e^(−σa·t), σa from glTF's T(d) = c; c clamped so log(0) can't make a NaN.
    if (attenuationDistance <= 1e-6)
    {
        return float3(1.0, 1.0, 1.0);
    }
    float3 absorb = -log(max(attenuationColor, 1e-6)) / attenuationDistance;

    return exp(-absorb * distance);
}

// ---- 6f: rough glass (Walter et al. 2007, the GGX BTDF) -----------------------------------------------------------
// Smooth glass on one visible GGX facet m per sample; f·|cos|/pdf of the full rough BSDF reduces to 6d's weight × G2/G1.
// Source: pbrt-v4 src/pbrt/bxdfs.cpp DielectricBxDF::Sample_f (rough branch); Walter et al. 2007, EGSR, §4–5.

// A visible microfacet normal m (unit, world) for ωo on the surface around n: 6b's SampleGgxVndf in the frame of n.
float3 SampleVisibleNormal(float3 n, float3 wo, float alpha, inout uint rng)
{
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(n, tangent, bitangent);
    const float3 woLocal = float3(dot(wo, tangent), dot(wo, bitangent), dot(wo, n));
    const float3 mLocal = SampleGgxVndf(float2(RandomFloat(rng), RandomFloat(rng)), woLocal, alpha);
    return normalize(mLocal.x * tangent + mLocal.y * bitangent + mLocal.z * n);
}

// One choice per hit on rough glass. n = the shading normal on ωo's side (as in 6d), alpha = roughness².
// A lost sample comes back with weight 0: the caller ends the path.
GlassSample SampleRoughGlass(float3 n, float3 wo, bool entering, float ior, float alpha, inout uint rng)
{
    GlassSample result;
    result.direction = float3(0.0, 0.0, 0.0);
    result.weight = float3(0.0, 0.0, 0.0);
    result.refracted = false;

    // ωo below the smooth normal (a silhouette dip, 6c): VNDF needs ωo above n, so this sample is lost.
    if (dot(wo, n) <= 0.0)
    {
        return result;
    }

    const float3 m = SampleVisibleNormal(n, wo, alpha, rng); // the facet this sample lands on

    // A: the facet is smooth glass: 6d's step around m (Fresnel at ωo·m, coin, mirror/Snell, weight 1 or 1/η²).
    result = SampleSmoothGlass(m, wo, entering, ior, rng);
    // B: the renderer's surface is n: a reflection must stay above it, a refraction must cross it; else lost.
    if (dot(result.direction, n) > 0.0 && !result.refracted)
    {

    }
	else if (dot(result.direction,n) < 0.0 && result.refracted)
	{

    }
	else
	{
        result.weight = 0.0;
        return result;
    }
    // C: f·|cos|/pdf = 6d's weight × G2/G1 (G2 from f, G1 from the VNDF pdf); cos to n, the sign drops out (cos²).
    result.weight *=SmithG2(dot(n, wo), dot(result.direction, n), alpha) / SmithG1(dot(n, wo), alpha);
    return result;
}

#endif
