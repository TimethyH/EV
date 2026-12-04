// M3 step 5a: one mip level of the environment's importance map from the level above it. The "Env Importance" pass
// runs it once per level (512 → 256 → … → 1). Each texel = the average of its 4 children, so every level keeps the
// same ratios as mip 0 and the last 1 × 1 level holds the average weight of the whole map.
// Step 5b walks these levels from the top down to pick a texel (each step: one of 4 children, ∝ their weights).

RWTexture2D<float> Destination : register(u0); // mip k
RWTexture2D<float> Source      : register(u1); // mip k − 1 (twice as wide and high)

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
