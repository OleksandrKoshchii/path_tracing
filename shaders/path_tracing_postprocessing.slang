[[vk::binding(0, 0)]] RWTexture2D<float4> accumulationImage;

[[vk::binding(0, 1)]] RWTexture2D<float4> swapchainImage;

[[vk::push_constant]]
ConstantBuffer<uint32_t> samplesQuantity;

float3 tonemapACES(float3 x) 
{
    float a = 2.51f;
    float b = 0.03f;
    float c = 2.43f;
    float d = 0.59f;
    float e = 0.14f;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

[numthreads(16, 16, 1)]
[shader("compute")]
void main(uint3 globalID : SV_DispatchThreadID)
{
    uint x = globalID.x;
    uint y = globalID.y;
    float3 color = tonemapACES(accumulationImage[uint2(x, y)].xyz / samplesQuantity);

    swapchainImage[uint2(x, y)] = float4(color, 1.f);
}
