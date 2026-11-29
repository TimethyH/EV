// Path tracer debug view (M2). Compiled at runtime by ShaderLibrary::LoadSource("pt_debug", L"cs_6_6"): there is
// no .cso, the build does not compile this file. Saving it while EV runs recompiles it (hot reload).
//
// Step 1: one thread per pixel of the Scene panel, writes a test colour. Step 2: a camera ray per pixel + RayQuery.

RWTexture2D<float4> Output : register(u0);

cbuffer Constants : register(b0)
{
    uint2 OutputSize; // Scene panel size in pixels (= the "PT Debug" texture size)
};

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    const uint2 pixel = dispatchThreadID.xy;

    // The last row/column of groups sticks out past the texture when the size is not a multiple of 8.
    if (any(pixel >= OutputSize))
    {
        return;
    }

    // Pixel centre as a fraction of the screen: (0,0) top left, (1,1) bottom right. Step 2 turns it into NDC.
    float2 uv = (pixel + 0.5) / float2(OutputSize);
    Output[pixel] = float4(uv, 0.0, 1.0);
}
