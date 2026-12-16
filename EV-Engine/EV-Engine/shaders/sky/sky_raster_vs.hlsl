// SKY-3c: the raster sky's vertex shader. One triangle that covers the whole screen, at the far plane, handing every
// pixel its world-space view direction. No vertex buffer: the three corners come from SV_VertexID.
// Drawn by the "Physical Sky" pass (systems/physical_sky.cpp) instead of the skybox cube when "Physical sky" is on.

// Must match SkyRasterVsConstants in systems/physical_sky.cpp (16 root constants).
struct SkyRasterVsConstants
{
    // inverse(view without its translation × projection): screen to world DIRECTIONS (the camera sits at the origin).
    float4x4 inverseViewProjection;
};
ConstantBuffer<SkyRasterVsConstants> VsConstants : register(b0);

struct SkyRasterVsOutput
{
    float3 direction : TEXCOORD0; // world space, not unit length: the pixel shader normalizes it
    float4 position  : SV_POSITION;
};

SkyRasterVsOutput main(uint vertexID : SV_VertexID)
{
    // Vertex 0, 1, 2 to the corners (0, 0), (2, 0), (0, 2), then to clip space (−1, 1), (3, 1), (−1, −3): one big
    // triangle whose part outside the screen is clipped away, so every pixel is covered exactly once.
    const float2 corner = float2((vertexID << 1) & 2, vertexID & 2);
    const float2 ndc = float2(corner.x * 2.0 - 1.0, 1.0 - corner.y * 2.0);

    SkyRasterVsOutput output;
    // z = w = 1: depth 1, the far plane. With the depth test LESS_EQUAL the sky shows only where nothing was drawn
    // (the same trick as skybox_VS's xyww).
    output.position = float4(ndc, 1.0, 1.0);
    // The point on the far plane behind this corner, back in world space; its w is the same for every corner, so the
    // divide here and the linear interpolation between the corners still give the right direction per pixel.
    // (mul(M, v) with EV's untransposed XMMATRIX, as skybox_VS.)
    const float4 world = mul(VsConstants.inverseViewProjection, float4(ndc, 1.0, 1.0));
    output.direction = world.xyz / world.w;
    return output;
}
