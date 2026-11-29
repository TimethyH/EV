// Path tracer debug view (M2). Compiled at runtime by ShaderLibrary::LoadSource("pt_debug", L"cs_6_6"): there is
// no .cso, the build does not compile this file. Saving it while EV runs recompiles it (hot reload).
//
// One thread per Scene panel pixel: a camera ray through the pixel centre, traced against the TLAS (round 2b),
// written as one of the debug views chosen in the Path Tracing panel.

RWTexture2D<float4> Output : register(u0);
RaytracingAccelerationStructure Scene : register(t0); // the TLAS from M1 (root SRV)
Texture2D<float> RasterDepth : register(t1);          // the raster passes' depth buffer, 0 = near … 1 = far/cleared

// Per instance (index = InstanceID): its mesh's vertex and index buffer as raw bytes (fixed-size table until M8a's
// bindless heap; unused slots are null views). Must match g_maxRtInstances in ocean_scene.cpp.
static const uint MaxRtInstances = 128;
ByteAddressBuffer InstanceVertices[MaxRtInstances] : register(t0, space1);
ByteAddressBuffer InstanceIndices[MaxRtInstances]  : register(t0, space2);

struct InstanceInfo
{
    uint indexSize;    // 2 (16-bit indices) or 4 (32-bit)
    uint vertexStride; // bytes per vertex: 60 = position, normal, tangent, bitangent, texCoord (5 × float3)
    uint2 padding;
};
StructuredBuffer<InstanceInfo> InstanceData : register(t2);

// Same layout as PtDebugConstants in ocean_scene.cpp (144 bytes).
cbuffer Constants : register(b0)
{
    float4x4 InverseView;       // view space → world space
    float4x4 InverseProjection; // clip space → view space
    uint2    OutputSize;        // Scene panel size in pixels (= the "PT Debug" texture size)
    uint     ViewMode;          // g_ptDebugViews in ocean_scene.cpp
    uint     Padding;
};

static const uint ViewUV           = 0;
static const uint ViewRayDirection = 1;
static const uint ViewHitMiss      = 2;
static const uint ViewDepth        = 3;
static const uint ViewInstance     = 4;
static const uint ViewBarycentrics = 5;
static const uint ViewDepthDifference = 6;
static const uint ViewNormal          = 7;

// The ray from the camera through this pixel centre, in world space. EV's matrices are multiplied as
// mul(matrix, vector), like ocean_vertex.hlsl.
RayDesc MakeCameraRay(float2 uv)
{
    RayDesc ray;
    float2 NDC = uv * 2.0 - 1.0;
    NDC.y = -NDC.y; // NDC y points up, uv y down

    // A point on the far plane, back to view space (w = 1: a point; /w: projective), seen from the camera at 0.
    float4 viewSpacePoint = mul(InverseProjection, float4(NDC, 1.0, 1.0));
    float3 viewDirection = normalize(viewSpacePoint.xyz / viewSpacePoint.w);

    // To world: the direction only rotates (w = 0), the camera position also moves (w = 1).
    ray.Direction = normalize(mul(InverseView, float4(viewDirection, 0.0)).xyz);
    ray.Origin = mul(InverseView, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    ray.TMin = 0.0;
    ray.TMax = 1e30;
    return ray;
}

// What the closest hit of a ray reports (round 2b).
struct HitInfo
{
    bool   hit;            // false = the ray left the scene
    float  t;              // distance along ray.Direction (normalized, so in world units)
    uint   instanceID;     // D3D12_RAYTRACING_INSTANCE_DESC::InstanceID = index in Ocean's m_rtInstanceTable (M1)
    uint   primitiveIndex; // triangle index inside that instance's BLAS
    float2 barycentrics;   // (b1, b2) of the hit inside that triangle; b0 = 1 − b1 − b2
    float3x4 objectToWorld; // the instance's transform (object space → world space), rows like the instance desc
};

// Traces the ray against the TLAS (Scene) and returns its closest hit.
HitInfo TraceScene(RayDesc ray)
{
    HitInfo info = (HitInfo)0; // all zero: hit = false
    // Compile-time flags: all EV geometry is opaque triangles, so the driver drops both checks.
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> rq;
    rq.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, ray); // 0xFF = the instances' mask
    while(rq.Proceed())
    {
        //nothing, all is opaque
    }

    if(rq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        info.hit = true;
        info.t = rq.CommittedRayT();
        info.instanceID = rq.CommittedInstanceID();
        info.primitiveIndex = rq.CommittedPrimitiveIndex();
        info.barycentrics = rq.CommittedTriangleBarycentrics();
        info.objectToWorld = rq.CommittedObjectToWorld3x4();
    }
    
    return info;
    
}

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

// Round 2d: the hit's surface normal, from the mesh's own vertex normals.

// The 3 vertex indices of triangle primitiveIndex of instance instanceID. Different pixels hit different instances,
// so the table index differs per thread: NonUniformResourceIndex tells the compiler (without it the GPU may use one
// thread's index for the whole wave).
uint3 LoadTriangleIndices(uint instanceID, uint primitiveIndex)
{
    if (InstanceData[instanceID].indexSize == 4)
    {
        return InstanceIndices[NonUniformResourceIndex(instanceID)].Load3(primitiveIndex * 12); // 3 × 4 bytes
    }

    // 16-bit: 3 indices = 6 bytes, but ByteAddressBuffer loads start at multiples of 4. Load the 8 aligned bytes
    // around them and pick the right halves. (Known gap: with an odd triangle count the last 2 bytes of the buffer
    // are outside the raw view, so the very last triangle reads its third index as 0.)
    const uint offset = primitiveIndex * 6;
    const uint aligned = offset & ~3u;
    const uint2 words = InstanceIndices[NonUniformResourceIndex(instanceID)].Load2(aligned);
    if (offset == aligned)
    {
        return uint3(words.x & 0xFFFF, words.x >> 16, words.y & 0xFFFF);
    }
    return uint3(words.x >> 16, words.y & 0xFFFF, words.y >> 16);
}

// The world-space normal at the hit: the triangle's 3 vertex normals (+12 bytes into each vertex), blended with the
// barycentrics (x → vertex 1, y → vertex 2, rest → vertex 0), rotated by the instance's 3×3 (no translation).
// Assumes uniform scale; non-uniform scale needs the inverse transpose.
float3 HitWorldNormal(HitInfo info)
{
    if (info.instanceID >= MaxRtInstances)
    {
        return float3(0.0, 0.0, 0.0);
    }
    uint3 indices = LoadTriangleIndices(info.instanceID, info.primitiveIndex);
    float3 n0 = asfloat(InstanceVertices[NonUniformResourceIndex(info.instanceID)].Load3(indices.x * InstanceData[info.instanceID].vertexStride + 12));
    float3 n1 = asfloat(InstanceVertices[NonUniformResourceIndex(info.instanceID)].Load3(indices.y * InstanceData[info.instanceID].vertexStride + 12));
    float3 n2 = asfloat(InstanceVertices[NonUniformResourceIndex(info.instanceID)].Load3(indices.z * InstanceData[info.instanceID].vertexStride + 12));
    float3 normal = (1.0 - info.barycentrics.x - info.barycentrics.y) * n0 + info.barycentrics.x * n1 + info.barycentrics.y * n2;
    normal = normalize(mul((float3x3)info.objectToWorld, normal));
    return normal;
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
    else
    {
        const HitInfo info = TraceScene(ray);
        const float3 missColor = float3(0.05, 0.05, 0.08);

        if (ViewMode == ViewHitMiss)
        {
            color = info.hit ? float3(0.1, 0.9, 0.2) : missColor;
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
                color = float3(0.45, 0.45, 0.45); // raster only: not in the TLAS yet (the ocean, until M2 step 3–4)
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
