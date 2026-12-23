[[vk::binding(0, 0)]] RWTexture2D<float4> inAccumulation;
[[vk::binding(1, 0)]] RWTexture2D<float4> inDiffuseRadianceHitT;
[[vk::binding(2, 0)]] RWTexture2D<float4> inSpecularRadianceHitT;
[[vk::binding(3, 0)]] RWTexture2D<float4> inBeautyColor;
[[vk::binding(4, 0)]] RWTexture2D<float4> inAlbedo;
[[vk::binding(5, 0)]] RWTexture2D<float4> inNormalRoughness;
[[vk::binding(6, 0)]] RWTexture2D<float>  inViewZ;
[[vk::binding(7, 0)]] RWTexture2D<float4> inMotionVectors;
[[vk::binding(8, 0)]] RWTexture2D<float4> inDenoisedDiffuse;
[[vk::binding(9, 0)]] RWTexture2D<float4> inDenoisedSpecular;

[[vk::binding(0, 1)]] RWTexture2D<float4> swapchainImage;

struct PostProcessPushData
{
    uint32_t samplesQuantity;
    uint32_t debugMode;
};

[[vk::push_constant]]
ConstantBuffer<PostProcessPushData> ppData;

float3 tonemapACES(float3 x) 
{
    float a = 2.51f;
    float b = 0.03f;
    float c = 2.43f;
    float d = 0.59f;
    float e = 0.14f;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

float weightByDistance(int dx, int dy)
{
    float sigma = 1.5f;

    return exp(-(dx * dx + dy * dy) / (2.f * sigma * sigma));
}

float weightByNormals(float3 n1, float3 n2)
{
    int k = 128;

    return pow(max(0, dot(n1, n2)), k);
}

float weightByDepth(float d1, float d2)
{
    float sigma = 0.1f;//10 cm...    deltaD = 30 cm ---> w ~ 0.01

    float deltaD = d1 - d2;

    return exp(- (deltaD * deltaD) / (2.f * sigma * sigma));
}

float weightByAlbedo(float3 alb1, float3 alb2)
{
    float sigma = 0.1f;

    float dist = length(alb1 - alb2);

    return exp(-(dist * dist) / (2.f * sigma * sigma));
}

float3 blendPixels(int2 pixelCoords, int width, int height, int radius)
{
    float samplesQuantity = float(max(ppData.samplesQuantity, 1u));

    float3 pixelInColor = tonemapACES(inAccumulation[pixelCoords].xyz / samplesQuantity);
    float3 pixelInNormal = inNormalRoughness[pixelCoords].xyz;
    float pixelInDepth = inViewZ[pixelCoords];
    float3 pixelInAlbedo = inAlbedo[pixelCoords].xyz;

    float3 outPixelColor = pixelInColor;

    float divider = 1;

    for(int dx = -radius; dx <= radius; dx++)
    {
        for(int dy = -radius; dy <= radius; dy++)
        {
            if(dx == 0 && dy == 0) continue;

            int2 curPixelCoords = pixelCoords + int2(dx, dy);

            if (curPixelCoords.x >= width || curPixelCoords.y >= height || curPixelCoords.x < 0 || curPixelCoords.y < 0) continue;

            float3 curPixelColor = tonemapACES(inAccumulation[curPixelCoords].xyz / samplesQuantity);

            float wDist = weightByDistance(dx, dy);                       

            float3 curPixelNormal = inNormalRoughness[curPixelCoords].xyz;
            float wNormals = weightByNormals(pixelInNormal, curPixelNormal);

            float curPixelDepth = inViewZ[curPixelCoords];
            float wDepths = weightByDepth(pixelInDepth, curPixelDepth);

            float3 curPixelAlbedo = inAlbedo[curPixelCoords].xyz;
            float wAlbedo = weightByAlbedo(pixelInAlbedo, curPixelAlbedo);

            float wInputColors = weightByAlbedo(pixelInColor, curPixelColor);

            float wTotal = wDist * wNormals * wDepths * wAlbedo * wInputColors;

            outPixelColor += curPixelColor * wTotal;

            divider += wTotal;
        }
    }

    return outPixelColor / divider;
}

[numthreads(16, 16, 1)]
[shader("compute")]
void main(uint3 globalID : SV_DispatchThreadID)
{
    int2 pixel = globalID.xy;
    uint width, height;
    swapchainImage.GetDimensions(width, height);
    if (pixel.x >= width || pixel.y >= height) return;

    float3 finalColor = float3(0.0f);

    switch (ppData.debugMode)
    {
        case 0: // reference(no smooth)
            finalColor = tonemapACES(inAccumulation[pixel].xyz / float(max(ppData.samplesQuantity, 1u)));
            break;
        case 1: // diff
            finalColor = tonemapACES(inDiffuseRadianceHitT[pixel].xyz);
            break;
        case 2: // spec
            finalColor = tonemapACES(inSpecularRadianceHitT[pixel].xyz);
            break;
        case 3: // diff + spec
            finalColor = tonemapACES(inBeautyColor[pixel].xyz);
            break;
        case 4: // Albedo
            finalColor = inAlbedo[pixel].xyz;
            break;
        case 5: // world normals(transformated from[-1 ... 1] to [0 ... 1])
        {
            float4 nr = inNormalRoughness[pixel];
            finalColor = nr.xyz * 0.5f + 0.5f;
            break;
        }
        case 6: // depth
        {
            float z = clamp(inViewZ[pixel] / 15.0f, 0.0f, 1.0f);
            finalColor = float3(z, z, z);
            break;
        }
        case 7: // Motion Vectors
        {
            float2 mv = abs(inMotionVectors[pixel].xy) * 20.0f;
            finalColor = float3(mv.x, mv.y, 0.0f);
            break;
        }
        case 8: // Roughness
        {
            float4 nr = inNormalRoughness[pixel];
            finalColor = float3(nr.w, nr.w, nr.w);
            break;
        }
        case 9: // reference(after smooth)
            finalColor = blendPixels(pixel, width, height, 3);
            break;
/*case 9:
{
    float3 diff = REBLUR_BackEnd_UnpackRadianceAndNormHitDist(inDenoisedDiffuse[pixel]).xyz * inAlbedo[pixel].rgb;
    float3 spec = REBLUR_BackEnd_UnpackRadianceAndNormHitDist(inDenoisedSpecular[pixel]).xyz;
    finalColor = tonemapACES(diff + spec);
    break;
}*/
    }

    swapchainImage[pixel] = float4(finalColor, 1.0f);
}
