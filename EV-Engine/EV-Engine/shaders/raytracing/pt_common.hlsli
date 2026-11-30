// Shared by the path tracer shaders (pt_debug.hlsl, path_tracer.hlsl): the bindings both passes use (one root
// signature, PtDebugRoot in ocean_scene.cpp), camera rays, the RayQuery trace, vertex fetch, the sky and random numbers.
// Each shader declares its own u0 output. Saving this file hot reloads every shader that includes it.

#ifndef PT_COMMON_HLSLI
#define PT_COMMON_HLSLI

RaytracingAccelerationStructure Scene : register(t0); // the TLAS from M1 (root SRV)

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

// M3: the environment = the skybox's HDR cubemap (all mips), sampled like skybox_PS.hlsl.
TextureCube<float4> Environment : register(t3);
SamplerState LinearClampSampler : register(s0);

// Same layout as PtDebugConstants in ocean_scene.cpp (160 bytes).
cbuffer Constants : register(b0)
{
    float4x4 InverseView;       // view space → world space
    float4x4 InverseProjection; // clip space → view space
    uint2    OutputSize;        // Scene panel size in pixels (= the output texture size)
    uint     ViewMode;          // PT Debug: g_ptDebugViews in ocean_scene.cpp
    uint     FrameIndex;        // +1 every frame: seeds the random numbers
    uint     SampleCount;       // path tracer: samples already in the accumulation (0 right after a reset)
    uint3    Padding;
};

// The ray from the camera through point uv of the screen (0…1, y down), in world space. EV's matrices are multiplied
// as mul(matrix, vector), like ocean_vertex.hlsl.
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

// What the closest hit of a ray reports.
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

// What a ray that leaves the scene sees = the light arriving from the sky in that direction.
// Mip 0 via SampleLevel: Sample() would pick a mip from neighbouring pixels, which mean nothing to a path tracer's
// rays (it averages over directions itself).
float3 SkyRadiance(float3 direction)
{
    float3 radiance = Environment.SampleLevel(LinearClampSampler, direction, 0).xyz;
    return radiance;
}

// Random numbers (M3 step 2; the replayable counter-based sampler of G5 comes in step 8). PCG hash from Jarzynski &
// Olano 2020, "Hash Functions for GPU Rendering": a uint in, a well-mixed uint out.
uint PcgHash(uint value)
{
    uint state = value * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// A different start value for every pixel AND every frame, so no two samples repeat.
uint RandomSeed(uint2 pixel, uint frame)
{
    return PcgHash(pixel.x + PcgHash(pixel.y + PcgHash(frame)));
}

// The next random number in [0, 1): hash the state again, keep the top 24 bits (what a float can hold exactly).
float RandomFloat(inout uint state)
{
    state = PcgHash(state);
    return (state >> 8) * (1.0 / 16777216.0);
}

#endif
