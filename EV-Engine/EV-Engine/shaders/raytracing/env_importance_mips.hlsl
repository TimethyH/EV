// One mip of the sky's importance map: each texel = the average of its 4 children, so the 1 × 1 mip = the average w̄.

RWTexture2D<float> Destination : register(u0); // mip k
RWTexture2D<float> Source      : register(u1); // mip k − 1

[numthreads(8, 8, 1)]
void main(uint3 dispatchThreadID : SV_DispatchThreadID)
{
    uint width, height;
    Destination.GetDimensions(width, height);
    const uint2 texel = dispatchThreadID.xy;
    if (any(texel >= uint2(width, height)))
    {
        return;
    }

    const uint2 child = texel * 2;
    Destination[texel] = 0.25 * (Source[child] + Source[child + uint2(1, 0)] + Source[child + uint2(0, 1)] +
        Source[child + uint2(1, 1)]);
}
