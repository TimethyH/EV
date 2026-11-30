// The path tracer (M3). Compiled at runtime by ShaderLibrary::LoadSource("path_tracer", L"cs_6_6"); saving this file
// or pt_common.hlsli while EV runs recompiles it.
//
// One thread per Scene panel pixel, ONE sample per frame: a camera ray through a random point of the pixel, its
// radiance added to the running average in Accumulation. Step 2: the "radiance" is still a placeholder (sky on a
// miss, the normal on a hit); step 3 replaces it with real light transport (bounces).

#include "pt_common.hlsli"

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
    const RayDesc ray = MakeCameraRay(uv);

    const HitInfo info = TraceScene(ray);
    const float3 radiance = info.hit ? HitWorldNormal(info) * 0.5 + 0.5 : SkyRadiance(ray.Direction);

    // Running average: start at the stored average, step 1/(n+1) toward this sample (n = SampleCount, 0 after a reset
    // → the old contents count zero times).
    float3 accumulated = (Accumulation[pixel].xyz + (radiance - Accumulation[pixel].xyz) / (SampleCount + 1));
    Accumulation[pixel] = float4(accumulated, 1.0);
}
