// Shared by the path tracer shaders (pt_debug.hlsl, path_tracer.hlsl): the bindings both passes use (one root
// signature, PtDebugRoot in systems/path_tracer.cpp), camera rays, the RayQuery trace, vertex fetch, the sky and
// random numbers. Each shader declares its own u0 output. Saving this file hot reloads every shader that includes it.

#ifndef PT_COMMON_HLSLI
#define PT_COMMON_HLSLI

// SKY-4b: the atmosphere's constants + LUT mappings (BottomRadius, RaySphereIntersect, TransmittanceLutParamsToUv).
#include "../sky/sky_common.hlsli"

RaytracingAccelerationStructure Scene : register(t0); // the TLAS from M1 (root SRV)

// Per instance (index = InstanceID): its mesh's vertex and index buffer as raw bytes (fixed-size table until M8a's
// bindless heap; unused slots are null views). Must match g_maxRtInstances in systems/path_tracer.h.
static const uint MaxRtInstances = 256;
ByteAddressBuffer InstanceVertices[MaxRtInstances] : register(t0, space1);
ByteAddressBuffer InstanceIndices[MaxRtInstances]  : register(t0, space2);

struct InstanceInfo
{
    uint indexSize;    // 2 (16-bit indices) or 4 (32-bit)
    uint vertexStride; // bytes per vertex: 60 = position, normal, tangent, bitangent, texCoord (5 × float3)
    uint emissiveTriangleCount; // M3 4d: its triangles when it is in the light list (EmissiveLights), else 0
    uint doubleSided;  // S0 1a: 1 = the emission leaves BOTH sides (glTF doubleSided), 0 = only the front (4c+)
    float4 baseColor;  // M3 3d: Lambert albedo (rgb)
    float4 emission;   // M3 3d: light the surface gives off itself (rgb), 0 for most surfaces
    float4 objectToWorld[3]; // M3 4b: the instance transform's 3 rows (from object to world), see InstanceToWorld
    uint hasEmissiveTexture; // S0 1b: 1 = MaterialTextures holds its emissive texture (slot TextureSlotEmissive)
    float metallic;          // M3 6a: glTF metallicFactor (0 = dielectric, 1 = metal)
    float roughness;         // M3 6a: glTF roughnessFactor (the slider, NOT yet GGX's alpha = roughness²)
    uint hasBaseColorTexture;         // M3 6c: 1 = slot TextureSlotBaseColor holds its base color texture
    uint hasMetallicRoughnessTexture; // M3 6c: 1 = slot TextureSlotMetallicRoughness holds its metal-rough texture
    uint hasNormalTexture;            // M3 6c: 1 = slot TextureSlotNormal holds its normal map
    float transmission;      // M3 6d: glTF transmission factor (0 = opaque, 1 = glass: what isn't reflected goes through)
    float ior;               // M3 6d: the material's index of refraction (glass 1.5, glTF's default); outside = air 1.0
    float3 attenuationColor;   // M3 6e: glTF volume: white light that travels attenuationDistance inside becomes this
    float attenuationDistance; // M3 6e: in world units (metres); 0 = no absorption (glTF's default, infinity)
};
StructuredBuffer<InstanceInfo> InstanceData : register(t2);

// S0 1b: slot s of instance i = MaterialTextures[i * PtTextureSlots + s] (NonUniformResourceIndex; null view = 0).
// sRGB textures read as linear. Same layout as g_ptTextureSlots in systems/path_tracer.cpp.
static const uint PtTextureSlots = 4;
static const uint TextureSlotEmissive = 0;
static const uint TextureSlotBaseColor = 1;         // M3 6c: rgb = base color (sRGB file, the view decodes it to linear)
static const uint TextureSlotMetallicRoughness = 2; // M3 6c: linear; g = roughness, b = metallic (glTF)
static const uint TextureSlotNormal = 3;            // M3 6c: linear; rgb = tangent-space normal stored as 0…1
Texture2D<float4> MaterialTextures[MaxRtInstances * PtTextureSlots] : register(t0, space3);
SamplerState LinearWrapSampler : register(s1); // glTF's default: uvs outside 0…1 repeat

// M3: the environment = the skybox's HDR cubemap (all mips), sampled like skybox_PS.hlsl.
TextureCube<float4> Environment : register(t3);
SamplerState LinearClampSampler : register(s0);

// Same layout as PtDebugConstants in systems/path_tracer.cpp (192 bytes = 48 root DWORDs; the root signature has 64).
cbuffer Constants : register(b0)
{
    float4x4 InverseView;       // from view space to world space
    float4x4 InverseProjection; // from clip space to view space
    uint2    OutputSize;        // Scene panel size in pixels (= the output texture size)
    uint     ViewMode;          // PT Debug: g_ptDebugViews in systems/path_tracer.cpp
    uint     FrameIndex;        // +1 every frame: seeds the random numbers
    uint     SampleCount;       // path tracer: samples already in the accumulation (0 right after a reset)
    uint     EmissiveLightCount; // M3 4a: entries in EmissiveLights (0 = no lights to sample)
    uint     PointLightCount;    // M3 5d-3: entries in PointLights (0 = none)
    uint     Padding;
    // M3 5d: the sun disk (Path Tracing panel; direction = the Directional Light panel's "Position" seen from the origin).
    float3   SunDirection;      // unit, from a surface TOWARDS the sun's centre
    float    SunCosThetaMax;    // cos of the disk's angular RADIUS θ_max: a direction ω is on the disk if dot(ω, SunDirection) ≥ this
    float3   SunRadiance;       // L of every direction on the disk = E / Ω (E = irradiance facing the sun); 0 = sun off. With the physical sky: ABOVE the air (SKY-4b dims it)
    float    CameraAltitude;    // SKY-4b: the camera's height in km while "Physical sky" is on; −1 = the HDR sky (no air: T = 1)
};

// M3 4a: every instance that gives off light (built on the CPU each frame, systems/path_tracer.cpp). NEE picks from
// this list.
struct EmissiveLight
{
    uint  instanceID;    // index into InstanceData + the vertex/index tables
    uint  triangleCount; // its triangles
    uint2 padding;
};
StructuredBuffer<EmissiveLight> EmissiveLights : register(t4);

// The sky's importance map (env_importance.hlsl): 512² equirectangular, 10 mips, each texel = average of its 4 children.
Texture2D<float> EnvImportance : register(t5);

// M3 5d-3: the point lights (Light Parameters panel, PathTracer::GetPtPointLights), enabled ones only. A point has no size:
// it sends I (W/sr) into every direction, so a surface at distance d that faces it gets E = I / d².
struct PointLight
{
    float3 position;  // world space
    float  padding0;
    float3 intensity; // I per color channel (W/sr)
    float  padding1;
};
StructuredBuffer<PointLight> PointLights : register(t6);

// SKY-4b: SKY-1's transmittance LUT, T from a height (km from the planet's CENTRE) along a direction to the top of the
// atmosphere; only for rays that don't hit the ground. Read with LinearClampSampler at mip 0.
Texture2D<float4> TransmittanceLut : register(t7);
static const float PlanetRadiusOffset = 0.01; // km: never below 10 m, as the sky shaders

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
    uint   instanceID;     // D3D12_RAYTRACING_INSTANCE_DESC::InstanceID = index in RaytracingScene's m_rtInstanceTable (M1)
    uint   primitiveIndex; // triangle index inside that instance's BLAS
    float2 barycentrics;   // (b1, b2) of the hit inside that triangle; b0 = 1 − b1 − b2
    float3x4 objectToWorld; // the instance's transform (from object space to world space), rows like the instance desc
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
// barycentrics (x goes to vertex 1, y goes to vertex 2, rest goes to vertex 0), rotated by the instance's 3×3 (no translation).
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

// S0 1b: the texture uv at a point inside a triangle, from RayQuery-style barycentrics (b1, b2), b0 = 1 − b1 − b2.
// The texCoord sits at byte 48 of the 60-byte vertex (position, normal, tangent, bitangent, texCoord).
float2 TriangleUV(uint instanceID, uint primitiveIndex, float2 barycentrics)
{
	if (instanceID >= MaxRtInstances)
	{
        return float2(0.0, 0.0);
    }
    uint3 indices = LoadTriangleIndices(instanceID, primitiveIndex);
    float2 t0 = asfloat(InstanceVertices[NonUniformResourceIndex(instanceID)].Load2(indices.x * InstanceData[instanceID].vertexStride + 48));
    float2 t1 = asfloat(InstanceVertices[NonUniformResourceIndex(instanceID)].Load2(indices.y * InstanceData[instanceID].vertexStride + 48));
    float2 t2 = asfloat(InstanceVertices[NonUniformResourceIndex(instanceID)].Load2(indices.z * InstanceData[instanceID].vertexStride + 48));
    float2 coords = (1.0 - barycentrics.x - barycentrics.y) * t0 + barycentrics.x * t1 + t2 * barycentrics.y;
    return coords;
}

// M3 6c: the smooth world normal (HitWorldNormal, unflipped) tilted by the normal map; unit, world space.
// Vertex layout: tangent at byte 24, bitangent at byte 36.
float3 NormalMappedNormal(HitInfo info, float3 normal)
{
    uint3 indices = LoadTriangleIndices(info.instanceID, info.primitiveIndex);
    uint stride = InstanceData[info.instanceID].vertexStride;
    float b0 = info.barycentrics.x;
    float b1 = info.barycentrics.y;
    float b2 = 1.0 - b0 - b1;
    ByteAddressBuffer vertices = InstanceVertices[NonUniformResourceIndex(info.instanceID)];
    float3 tangent = b2 * asfloat(vertices.Load3(indices.x * stride + 24)) + b0 * asfloat(vertices.Load3(indices.y * stride + 24)) + b1 * asfloat(vertices.Load3(indices.z * stride + 24));
    float3 bitangent = b2 * asfloat(vertices.Load3(indices.x * stride + 36)) + b0 * asfloat(vertices.Load3(indices.y * stride + 36)) + b1 * asfloat(vertices.Load3(indices.z * stride + 36));
    tangent = normalize(mul((float3x3) info.objectToWorld, tangent));
    bitangent = normalize(mul((float3x3) info.objectToWorld, bitangent));
    const float2 uv = TriangleUV(info.instanceID, info.primitiveIndex, info.barycentrics);
    const float3 n = MaterialTextures[NonUniformResourceIndex(info.instanceID * PtTextureSlots + TextureSlotNormal)].SampleLevel(LinearWrapSampler, uv, 0).xyz * 2.0 - 1.0;
    return normalize(n.x * tangent + n.y * bitangent + n.z * normal);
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

// M3 step 3: sampling directions around a surface normal.
static const float Pi = 3.14159265358979;

// Two unit vectors that, with n, form a right-angled frame (tangent, bitangent, normal). Branchless version of
// Duff et al. 2017, "Building an Orthonormal Basis, Revisited" (JCGT), listing 3: no special case near the poles.
void BuildOrthonormalBasis(float3 n, out float3 tangent, out float3 bitangent)
{
    const float s = n.z >= 0.0 ? 1.0 : -1.0;
    const float a = -1.0 / (s + n.z);
    const float b = n.x * n.y * a;
    tangent = float3(1.0 + s * n.x * n.x * a, s * b, -s * n.x);
    bitangent = float3(b, s + n.y * n.y * a, -n.y);
}

// A random direction in the hemisphere around `normal` with pdf = cos θ / π (near the normal more often).
// Malley's method (pbr-book 4ed A.5.3, "Cosine-Weighted Hemisphere Sampling"): a uniform point on the unit disk
// (r = √u1: area grows with r²) lifted onto the hemisphere; unit length by construction (r² + z² = 1).
float3 CosineSampleHemisphere(float3 normal, inout uint rng)
{
    const float u1 = RandomFloat(rng);
    const float u2 = RandomFloat(rng);
    float r = sqrt(u1);
    float angle = 2.0 * Pi * u2;
    float3 local = float3(r * cos(angle), r * sin(angle), sqrt(1.0 - u1));
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(normal, tangent, bitangent);
    float3 world = local.x * tangent + local.y * bitangent + local.z * normal;
    return world;
}

// M3 step 3b: what a bounce needs to know about the surface it hit.
struct SurfaceHit
{
    float3 position;        // world-space hit point
    float3 geometricNormal; // the flat triangle's normal, turned towards the incoming ray (for the ray offset)
    float3 shadingNormal;   // the smooth interpolated normal, on the same side (for sampling the next direction)
    bool   frontFace;       // M3 4c+: the ray hit the FRONT side = the side cross(p1 − p0, p2 − p0) points to, the
                            // same rule as LightSample.normal (emitters only shine from their front)
};

// The hit point and both normals. The geometric normal comes from the triangle's 3 positions (first float3 of each
// vertex); both normals are flipped to face the side the ray came from, so the next ray leaves on that side.
SurfaceHit GetSurfaceHit(RayDesc ray, HitInfo info)
{
    SurfaceHit surface;
    surface.position = ray.Origin + info.t * ray.Direction;

    const uint3 indices = LoadTriangleIndices(info.instanceID, info.primitiveIndex);
    const uint stride = InstanceData[info.instanceID].vertexStride;
    const float3 p0 = asfloat(InstanceVertices[NonUniformResourceIndex(info.instanceID)].Load3(indices.x * stride));
    const float3 p1 = asfloat(InstanceVertices[NonUniformResourceIndex(info.instanceID)].Load3(indices.y * stride));
    const float3 p2 = asfloat(InstanceVertices[NonUniformResourceIndex(info.instanceID)].Load3(indices.z * stride));
    float3 geometricNormal = normalize(mul((float3x3)info.objectToWorld, cross(p1 - p0, p2 - p0)));
    surface.frontFace = dot(geometricNormal, ray.Direction) < 0.0; // ray and front normal point at each other
    if (!surface.frontFace)
    {
        geometricNormal = -geometricNormal; // we hit the back side: face the ray
    }

    // M3 6c: the map tilts the smooth normal; both flip together (the smooth one decides the side), so the tilt stays
    // the same seen from either side.
    float3 smoothNormal = HitWorldNormal(info);
    float3 shadingNormal = InstanceData[info.instanceID].hasNormalTexture != 0 ? NormalMappedNormal(info, smoothNormal) : smoothNormal;
    if (dot(smoothNormal, geometricNormal) < 0.0)
    {
        smoothNormal = -smoothNormal;
        shadingNormal = -shadingNormal;
    }

    // 6c D1: the eye (wo = -ray.Direction) on or below the mapped normal would make the BSDF return 0: use the smooth one.
    if (dot(-ray.Direction, shadingNormal) <= 0.0)
    {
        shadingNormal = smoothNormal;
    }
    surface.geometricNormal = geometricNormal;
    surface.shadingNormal = shadingNormal;
    return surface;
}

// Moves a ray origin off the surface it starts on, so the new ray can't hit that same triangle again ("acne").
// Wächter & Binder 2019, "A Fast and Robust Method for Avoiding Self-Intersection", Ray Tracing Gems ch. 6, listing 6-1:
// nudge the float's integer bits along the normal (scales with the coordinate's size); near the origin, where that
// step would be tiny, add a small fixed offset instead.
float3 OffsetRay(float3 p, float3 n)
{
    const float originThreshold = 1.0 / 32.0;
    const float floatScale = 1.0 / 65536.0;
    const float intScale = 256.0;

    const int3 offsetInt = int3(intScale * n);
    const float3 pInt = float3(
        asfloat(asint(p.x) + ((p.x < 0.0) ? -offsetInt.x : offsetInt.x)),
        asfloat(asint(p.y) + ((p.y < 0.0) ? -offsetInt.y : offsetInt.y)),
        asfloat(asint(p.z) + ((p.z < 0.0) ? -offsetInt.z : offsetInt.z)));

    return float3(
        abs(p.x) < originThreshold ? p.x + floatScale * n.x : pInt.x,
        abs(p.y) < originThreshold ? p.y + floatScale * n.y : pInt.y,
        abs(p.z) < originThreshold ? p.z + floatScale * n.z : pInt.z);
}

// M3 step 4: points on lights (NEE).

// The 3 corner positions of a triangle in OBJECT space (first float3 of each vertex, like GetSurfaceHit).
void LoadTrianglePositions(uint instanceID, uint primitiveIndex, out float3 p0, out float3 p1, out float3 p2)
{
    const uint3 indices = LoadTriangleIndices(instanceID, primitiveIndex);
    const uint stride = InstanceData[instanceID].vertexStride;
    p0 = asfloat(InstanceVertices[NonUniformResourceIndex(instanceID)].Load3(indices.x * stride));
    p1 = asfloat(InstanceVertices[NonUniformResourceIndex(instanceID)].Load3(indices.y * stride));
    p2 = asfloat(InstanceVertices[NonUniformResourceIndex(instanceID)].Load3(indices.z * stride));
}

// An object-space point is converted to world space with the instance's transform (3 rows: dot with (p, 1) = rotate + move).
float3 InstanceToWorld(uint instanceID, float3 p)
{
    const float4 point4 = float4(p, 1.0);
    return float3(dot(InstanceData[instanceID].objectToWorld[0], point4),
                  dot(InstanceData[instanceID].objectToWorld[1], point4),
                  dot(InstanceData[instanceID].objectToWorld[2], point4));
}

// One random point on one random light.
struct LightSample
{
    float3 position; // world space
    float3 normal;   // the light triangle's FRONT normal = normalize(cross(p1 − p0, p2 − p0)) in world space (4c+: the
                     // side it emits to; same rule as SurfaceHit.frontFace)
    float3 emission; // the light's emitted radiance AT THIS POINT (S0 1b: its instance's emission × its texture there)
    float  pdfArea;  // probability density of picking THIS point, per unit of area (1 / m²)
    uint   instanceID; // S0 1a: which instance the light is, e.g. for InstanceData[instanceID].doubleSided
};

// Picks a light, a triangle on it and a point on that triangle, each uniformly. Only call with EmissiveLightCount > 0.
LightSample SampleEmissiveLight(inout uint rng)
{
    LightSample result = (LightSample)0; // ("sample" is an HLSL keyword)

    // Uniform point on the triangle: square-root barycentrics, pbr-book 3ed §13.6.5 "Sampling a Triangle".
    // pdfArea = 1/lights × 1/triangles × 1/area (independent uniform choices multiply); area = ½·|cross of two edges|.
        float u1 = RandomFloat(rng);
        float u2 = RandomFloat(rng);
        float u3 = RandomFloat(rng);
        uint eLightId = min(uint(u1 * EmissiveLightCount), EmissiveLightCount - 1);
        EmissiveLight eLight = EmissiveLights[eLightId];
        uint selectedTriangle = min(uint(u2 * eLight.triangleCount), eLight.triangleCount - 1);
        float3 P0, P1, P2;
        LoadTrianglePositions(eLight.instanceID, selectedTriangle, P0, P1, P2);
        float3 worldP0 = InstanceToWorld(eLight.instanceID, P0);
        float3 worldP1 = InstanceToWorld(eLight.instanceID, P1);
        float3 worldP2 = InstanceToWorld(eLight.instanceID, P2);
        
        float su1 = sqrt(RandomFloat(rng));
        float weight1 = 1.0 - su1;
        float weight2 = u3 * su1;
        float weight3 = 1.0 - weight1 - weight2;
        float3 samplePoint = weight1 * worldP0 + weight2 * worldP1 + weight3 * worldP2;
        float lightProb = 1.0 / EmissiveLightCount;
        float triangleProb = 1.0 / eLight.triangleCount;
        float area = length(cross(worldP1 - worldP0, worldP2 - worldP0)) * 0.5;
        float pdfArea = lightProb * triangleProb * (1.0 / area);
		// S0 1b: the same emission rule as the hit branch (MIS needs both to agree); (b1, b2) = (weight2, weight3).
		float3 emission = InstanceData[eLight.instanceID].emission.xyz;
		emission *=(InstanceData[eLight.instanceID].hasEmissiveTexture ? MaterialTextures[NonUniformResourceIndex(eLight.instanceID * PtTextureSlots + TextureSlotEmissive)].SampleLevel(LinearWrapSampler, TriangleUV(eLight.instanceID, selectedTriangle, float2(weight2, weight3)), 0).xyz : 1.0);
        result.pdfArea = pdfArea;
		result.emission = emission;
        result.instanceID = eLight.instanceID;
        result.position = samplePoint;
        result.normal = normalize(cross(worldP1 - worldP0, worldP2 - worldP0));

    
    return result;
}

// M3 4d: a ray HIT a point on an emitter. How likely would SampleEmissiveLight have picked that same point? Same chain
// of choices: 1/lights × 1/triangles × 1/area (per m² of light). 0 = the instance is not in the light list.
float EmissivePdfArea(uint instanceID, uint primitiveIndex)
{
    const uint triangleCount = InstanceData[instanceID].emissiveTriangleCount;
    if (triangleCount == 0 || EmissiveLightCount == 0)
    {
        return 0.0;
    }
    float3 p0, p1, p2;
    LoadTrianglePositions(instanceID, primitiveIndex, p0, p1, p2);
    const float3 world0 = InstanceToWorld(instanceID, p0);
    const float3 world1 = InstanceToWorld(instanceID, p1);
    const float3 world2 = InstanceToWorld(instanceID, p2);
    const float area = 0.5 * length(cross(world1 - world0, world2 - world0));
    return 1.0 / (EmissiveLightCount * triangleCount * area);
}

// M3 4c: the shadow ray. True when nothing blocks the straight line from `from` to `to`.
// - from: already offset off its surface (OffsetRay), so it can't hit its own triangle
// - TMax stops just BEFORE `to`: `to` lies ON the light, and the light's own triangle must not count as a blocker
// - any hit is enough to say "blocked", so the search ends at the first one (cheaper than finding the closest)
bool IsVisible(float3 from, float3 to)
{
    const float3 delta = to - from;
    const float distance = length(delta);

    RayDesc ray;
    ray.Origin = from;
    ray.Direction = delta / distance;
    ray.TMin = 0.0;
    ray.TMax = distance * 0.999;

    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> rq;
    rq.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, ray);
    while (rq.Proceed())
    {
        // nothing: all geometry is opaque
    }
    return rq.CommittedStatus() == COMMITTED_NOTHING;
}

// M3 5c-2: the shadow ray for the SKY. The sky has no point to aim at, it's infinitely far away: true when nothing at
// all lies along `direction` (unit) from `from` (already offset). Same flags as IsVisible.
bool IsVisibleDirection(float3 from, float3 direction)
{
    RayDesc ray;
    ray.Origin = from;
    ray.Direction = direction;
    ray.TMin = 0.0;
    ray.TMax = 1e30;

    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> rq;
    rq.TraceRayInline(Scene, RAY_FLAG_NONE, 0xFF, ray);
    while (rq.Proceed())
    {
        // nothing: all geometry is opaque
    }
    return rq.CommittedStatus() == COMMITTED_NOTHING;
}

// Must match g_envImportanceSize in systems/environment.cpp. Mip 9 = the 1 × 1 average weight w̄.
static const uint EnvImportanceSize = 512;
static const uint EnvImportanceTopMip = 9;

// Rec. 709 luminance.
float Luminance(float3 color)
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

// (u, v) is turned into a unit direction: φ = 2π·u around +y, θ = π·v down from +y. Shared by the map build and SampleEnvironment.
float3 EquirectDirection(float2 uv)
{
    const float phi = 2.0 * Pi * uv.x;
    const float theta = Pi * uv.y;
    return float3(sin(theta) * cos(phi), cos(theta), sin(theta) * sin(phi));
}

struct EnvSample
{
    float3 direction; // unit, world space
    float  pdf;       // per steradian; 0 = nothing to sample (an all-black sky)
};

// A sky direction picked ∝ the importance map. xi = two random numbers in [0, 1), passed in so PT Debug can feed it uv.
// Hierarchical sample warping down the mips: Clarberg et al. 2005, "Wavelet Importance Sampling".
// pdf per sr = p_uv / (2π² sin θ): pbr-book 4ed, "Image Infinite Lights".
EnvSample SampleEnvironment(float2 xi)
{
    EnvSample result = (EnvSample)0;

    float avg= EnvImportance.Load(int3(0,0, EnvImportanceTopMip));
    if (avg < 0.0001)
    {
        return result;
    }

    // Each level: pick the column with rng.x, then the row in it with rng.y, and rescale both back to [0, 1).
    uint2 uv = 0;
    float2 rng = xi;
    for (int i = 8; i >= 0; i--)
    {
        uint2 a = 2 * uv + uint2(0,0);
        uint2 b = 2 * uv + uint2(1,0);
        uint2 c = 2 * uv + uint2(0,1);
        uint2 d = 2 * uv + uint2(1,1);
        float wA = EnvImportance.Load(int3(a, i));
        float wB = EnvImportance.Load(int3(b, i));
        float wC = EnvImportance.Load(int3(c, i));
        float wD = EnvImportance.Load(int3(d, i));
	
        float chanceLeft = (wA + wC) / (wA + wB + wC + wD);
			
        uint texelX = chanceLeft > rng.x ? 0 : 1;
        
    	float chanceUp = texelX ? wB / (wB + wD) : wA / (wA + wC);
        uint texelY = chanceUp > rng.y ? 0 : 1;
        uv = 2 * uv + uint2(texelX, texelY);

        rng.x = texelX == 0 ? rng.x / chanceLeft : (rng.x - chanceLeft) / (1 - chanceLeft);
        rng.y = texelY == 0 ? rng.y / chanceUp : (rng.y - chanceUp) / (1 - chanceUp);

    }
    
    // What is left of rng = a uniform point inside the picked texel.
    float2 uvf = (float2(uv) + rng) / EnvImportanceSize;
    float sinTheta = sin(Pi * uvf.y);
    if (sinTheta < 0.0001)
    {
        return result;
    }
    float texelWeight = EnvImportance.Load(int3(uv, 0));
    float pW = texelWeight / (avg * 2.0 * Pi * Pi * sinTheta);
    result.direction = EquirectDirection(uvf);
    result.pdf = pW;
    return result;
}

// M3 5c: how likely SampleEnvironment would have picked `direction` (unit, world space), per sr. A BSDF ray that leaves
// the scene needs this for its MIS weight (the miss branch), just like EmissivePdfArea for a ray that hits a lamp.
// = the inverse of EquirectDirection, then the same pdf formula as at the end of SampleEnvironment. 0 = never sampled.
float EnvironmentPdf(float3 direction)
{
    float wAvg = EnvImportance.Load(int3(0, 0, EnvImportanceTopMip));
	if (wAvg < 0.0001)
    {
        return 0.0;
    }
    // atan2(sin side, cos side): EquirectDirection has z = sinθ·sinφ, x = sinθ·cosφ. Result is in (−π, π], so wrap to [0, 2π).
    float phi = atan2(direction.z, direction.x);
    phi = phi < 0.0 ? phi + 2.0 * Pi : phi;
    float u = phi / (2.0 * Pi);
    float v = acos(clamp(direction.y, -1.0, 1.0)) / Pi;
    uint texelX = clamp(u * EnvImportanceSize, 0u, EnvImportanceSize - 1);
    uint texelY = clamp(v * EnvImportanceSize, 0u, EnvImportanceSize - 1);
    if (sin(Pi * v) < 0.0001)
    {
        return 0.0;
    }   
    float w = EnvImportance.Load(int3(texelX, texelY, 0));
    float pdf = w / (wAvg * 2.0 * Pi * Pi * sin(Pi * v));
    return pdf;
}

struct SunSample
{
    float3 direction; // unit, world space, on the sun disk
    float  pdf;       // per steradian; 0 = no sun
};

// A direction uniform per solid angle in the sun's cone (half-angle θ_max around SunDirection); pdf = 1/Ω.
// xi passed in so PT Debug can feed it uv. pbr-book 4ed A.5.4 "Sampling Cones".
SunSample SampleSun(float2 xi)
{
    SunSample result = (SunSample)0;
    if (!any(SunRadiance > 0.0))
    {
        return result;
    }

    // cos θ linear in xi.x (from 1 at the centre to cos θ_max at the rim) = uniform per solid angle.
    float cosTheta = 1.0 - (xi.x * (1.0 - SunCosThetaMax));
    float sinTheta = sqrt(max(0.0,1.0 - cosTheta * cosTheta));
    float phi = 2.0 * Pi * xi.y;
    float3 localDir = float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(SunDirection, tangent, bitangent);
    float3 world = localDir.x * tangent + localDir.y * bitangent + localDir.z * SunDirection;
    float solidAngle = (2.0 * Pi) * (1.0 - SunCosThetaMax);
    float pdf = 1.0 / solidAngle;

    result.direction = world;
    result.pdf = pdf;
	return result;
}

#endif

