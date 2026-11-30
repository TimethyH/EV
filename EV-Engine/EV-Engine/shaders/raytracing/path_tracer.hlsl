// The path tracer (M3). Compiled at runtime by ShaderLibrary::LoadSource("path_tracer", L"cs_6_6"); saving this file
// or pt_common.hlsli while EV runs recompiles it.
//
// One thread per Scene panel pixel, ONE path per frame: a camera ray through a random point of the pixel, followed
// bounce by bounce; its radiance is added to the running average in Accumulation.

#include "pt_common.hlsli"

// Step 3b: every surface is a grey Lambert material and the sky is the only light. Hot reload: edit and save.
static const uint   MaxBounces = 4;              // path length cap (Russian roulette comes in step 7)
static const float3 Albedo = float3(0.7, 0.7, 0.7); // fraction of light a surface reflects (materials come in 3d)

// The running average of every sample since the last reset. RGBA32F: fp16 would stop changing after ~1000 samples
// (the 1/n step falls below fp16 precision; the same reason RC-0's reference texture is fp32).
RWTexture2D<float4> Accumulation : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThreadID.xy;
    if (any(pixel >= OutputSize))
    {
        return;
    }

    // A random point inside the pixel instead of its centre: averaged over many frames this is anti-aliasing.
    uint rng = RandomSeed(pixel, FrameIndex);
    const float2 jitter = float2(RandomFloat(rng), RandomFloat(rng));
    const float2 uv = (pixel + jitter) / float2(OutputSize);
    RayDesc ray = MakeCameraRay(uv);

    float3 radiance = float3(0.0, 0.0, 0.0);   // light gathered along the path so far
    float3 throughput = float3(1.0, 1.0, 1.0); // how much of light found further along still reaches the camera

    // Follow the path backwards from the camera. A miss = the sky lights it (weighted by what the bounces let through);
    // a hit = Lambert with cosine sampling, where f·cos/pdf = (ρ/π)·cos / (cos/π) = ρ. Paths that don't escape within
    // MaxBounces add nothing (slightly too dark; Russian roulette in step 7).
    for (uint bounce = 0; bounce < MaxBounces; ++bounce)
    {
        HitInfo info = TraceScene(ray);
        if (info.hit == false)
        {
            radiance += throughput * SkyRadiance(ray.Direction);
            break;
        }
        if(info.hit == true)
        {
            SurfaceHit surface = GetSurfaceHit(ray, info);
            throughput = throughput * Albedo;

            // Off the triangle along the geometric normal; the light's direction around the smooth shading normal.
            ray.Origin = OffsetRay(surface.position, surface.geometricNormal);
            ray.Direction = CosineSampleHemisphere(surface.shadingNormal, rng);
            ray.TMin = 0.0;
            ray.TMax = 1e30;
        }
        

    }
    
    
    // Running average: start at the stored average, step 1/(n+1) toward this sample (n = SampleCount, 0 after a reset
    // → the old contents count zero times).
        float3 accumulated = (Accumulation[pixel].xyz + (radiance - Accumulation[pixel].xyz) / (SampleCount + 1));
    Accumulation[pixel] = float4(accumulated, 1.0);
}
