// Path tracer debug view (M2). Compiled at runtime by ShaderLibrary::LoadSource("pt_debug", L"cs_6_6"): there is
// no .cso, the build does not compile this file. Saving it (or pt_common.hlsli) while EV runs recompiles it.
//
// One thread per Scene panel pixel: a camera ray through the pixel centre, traced against the TLAS, written as one
// of the debug views chosen in the Path Tracing panel. The shared ray code is in pt_common.hlsli.

#include "pt_common.hlsli"

RWTexture2D<float4> Output : register(u0);
Texture2D<float> RasterDepth : register(t1); // the raster passes' depth buffer, 0 = near … 1 = far/cleared

static const uint ViewUV              = 0;
static const uint ViewRayDirection    = 1;
static const uint ViewHitMiss         = 2;
static const uint ViewDepth           = 3;
static const uint ViewInstance        = 4;
static const uint ViewBarycentrics    = 5;
static const uint ViewDepthDifference = 6;
static const uint ViewNormal          = 7;
static const uint ViewSky             = 8;
static const uint ViewEnvWarp         = 9;  // M3 5b: the sky as SampleEnvironment sees it
static const uint ViewEnvPdfCheck     = 10; // M3 5b: does the pdf match the map?

// Round 2c: both depths as VIEW depth = distance along the camera's forward axis (view-space z), in world units,
// so the traced hit and the raster pixel can be subtracted.

// The depth buffer stores non-linear clip z / w: unproject the pixel's point (w = 1) and keep its view z.
float RasterViewDepth(float2 uv, float rasterDepth)
{
    float2 NDC = uv * 2.0 - 1.0;
    NDC.y = -NDC.y;
    float3 clipSpacePoint = float3(NDC, rasterDepth);
    float4 viewSpacePoint = mul(InverseProjection, float4(clipSpacePoint, 1.0));
    viewSpacePoint /= viewSpacePoint.w;
    return viewSpacePoint.z;
}

// t runs along the slanted ray: project it onto the camera's forward axis (a direction, w = 0).
float TracedViewDepth(RayDesc ray, float t)
{
    float3 cameraForward = normalize(mul(InverseView, float4(0.0, 0.0, 1.0, 0.0)).xyz);
    return t * dot(ray.Direction, cameraForward);
}

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThreadID.xy;

    // The last row/column of groups sticks out past the texture when the size is not a multiple of 8.
    if (any(pixel >= OutputSize))
    {
        return;
    }

    // Pixel centre as a fraction of the screen: (0,0) top left, (1,1) bottom right.
    float2 uv = (pixel + 0.5) / float2(OutputSize);
    const RayDesc ray = MakeCameraRay(uv);

    float3 color = float3(1.0, 0.0, 1.0); // magenta = unknown view
    if (ViewMode == ViewUV)
    {
        color = float3(uv, 0.0);
    }
    else if (ViewMode == ViewRayDirection)
    {
        color = ray.Direction * 0.5 + 0.5; // −1…1 → 0…1 per axis
    }
    else if (ViewMode == ViewEnvWarp || ViewMode == ViewEnvPdfCheck)
    {
        // M3 5b checks, no camera and no trace: the pixel's uv IS the pair of random numbers (ξ1, ξ2), so the screen
        // shows what SampleEnvironment does to every possible pair.
        const EnvSample envSample = SampleEnvironment(uv);
        if (envSample.pdf <= 0.0)
        {
            color = float3(0.3, 0.0, 0.3); // dark purple = pdf 0 (not written yet, or an all-black sky)
        }
        else if (ViewMode == ViewEnvWarp)
        {
            // The sky at the picked direction. A good sampler hands bright parts (the sun) screen area in proportion
            // to their weight, so the sun grows from a dot into a big patch and the dark ground shrinks.
            color = SkyRadiance(envSample.direction);
        }
        else
        {
            // Luminance / pdf is the one-sample estimate of ∫ Y dω, and that integral is exactly 2π²·w̄ (the map's
            // Jacobian). The map stores Y·sin θ, so with the right pdf the ratio is ≈ 1 for EVERY sample.
            // Read the sky at the map's own cube mip (1, ImportanceCubeMip in env_importance.hlsl).
            // green = within 10 %, red = pdf too small (ratio > 1), blue = pdf too big (ratio < 1). A few red/blue
            // pixels at the sun's rim are fine: the map is a texel average, the sky inside a texel is not.
            const float averageWeight = EnvImportance.Load(int3(0, 0, EnvImportanceTopMip));
            const float luminance = Luminance(Environment.SampleLevel(LinearClampSampler, envSample.direction, 1.0).rgb);
            const float ratio = luminance / (envSample.pdf * 2.0 * Pi * Pi * averageWeight);
            color = abs(ratio - 1.0) < 0.1 ? float3(0.1, 0.8, 0.2)
                  : (ratio > 1.0 ? float3(1.0, 0.0, 0.0) : float3(0.0, 0.3, 1.0));
        }
    }
    else
    {
        const HitInfo info = TraceScene(ray);
        const float3 missColor = float3(0.05, 0.05, 0.08);

        if (ViewMode == ViewHitMiss)
        {
            color = info.hit ? float3(0.1, 0.9, 0.2) : missColor;
        }
        else if (ViewMode == ViewSky)
        {
            // Misses see the sky; hits show their normal until M3 shades them.
            color = info.hit ? HitWorldNormal(info) * 0.5 + 0.5 : SkyRadiance(ray.Direction);
        }
        else if (ViewMode == ViewDepthDifference)
        {
            const float rasterDepth = RasterDepth[pixel];
            const bool rasterHit = rasterDepth < 1.0; // still the clear value 1 = nothing drawn here (sky)
            if (info.hit && rasterHit)
            {
                // traced − raster in world units: green ≈ equal (< 1 mm), red = trace further, blue = trace closer.
                const float difference = TracedViewDepth(ray, info.t) - RasterViewDepth(uv, rasterDepth);
                color = abs(difference) < 0.001 ? float3(0.1, 0.8, 0.2)
                      : (difference > 0.0 ? float3(1.0, 0.0, 0.0) : float3(0.0, 0.3, 1.0)) * saturate(abs(difference) * 10.0 + 0.2);
            }
            else if (rasterHit)
            {
                color = float3(0.45, 0.45, 0.45); // raster only: not in the TLAS (the ocean, until before M5)
            }
            else if (info.hit)
            {
                color = float3(1.0, 1.0, 0.0); // trace only: something the raster passes don't draw — a bug
            }
            else
            {
                color = missColor;
            }
        }
        else if (!info.hit)
        {
            color = missColor;
        }
        else if (ViewMode == ViewDepth)
        {
            color = (1.0 - saturate(info.t / 20.0)).xxx; // white = at the camera, black = 20 units or more
        }
        else if (ViewMode == ViewInstance)
        {
            // A stable, distinct colour per InstanceID (integer hash → 3 bytes).
            uint h = info.instanceID * 747796405u + 2891336453u;
            h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
            color = float3(h & 0xFF, (h >> 8) & 0xFF, (h >> 16) & 0xFF) / 255.0;
        }
        else if (ViewMode == ViewBarycentrics)
        {
            color = float3(1.0 - info.barycentrics.x - info.barycentrics.y, info.barycentrics); // b0, b1, b2
        }
        else if (ViewMode == ViewNormal)
        {
            color = HitWorldNormal(info) * 0.5 + 0.5; // world axes: +X red, +Y green, +Z blue
        }
    }
    Output[pixel] = float4(color, 1.0);
}
