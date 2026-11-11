//SET 0 SLOT 0: TLAS
[[vk::binding(0, 0)]] RaytracingAccelerationStructure sceneTLAS;

[[vk::binding(1, 0)]] RWTexture2D<float4> accumulationImage;

//SET 0 SLOT 1: scene meshes attributes
[[vk::binding(2, 0)]] StructuredBuffer<MeshPassportGPU> sceneMeshes;

//SET 0 SLOT 2
[[vk::binding(3, 0)]] StructuredBuffer<uint32_t> materialIDs; 

//SET 0 SLOT 3
[[vk::binding(4, 0)]] StructuredBuffer<MaterialPBR> materials;

[[vk::binding(5, 0)]] SamplerState globalSamplers[];

[[vk::binding(6, 0)]] Texture2D    globalTextures[];

//SET 1 SLOT 0: swapchain image
[[vk::binding(0, 1)]] RWTexture2D<float4> storageImage;

[[vk::push_constant]]
ConstantBuffer<PushData> pushData;

static const uint INVALID_ID = 0xFFFFFFFF;

struct PushData
{
    float4x4 invProjView;
    float4x4 projView;
    float3 position;
    float width;
    float height;
    uint32_t sampleIndex;
};

struct MeshPassportGPU
{
    uint64_t vertexAddress;
    uint64_t indexAddress;
    uint32_t materialIDsOffset;
};

struct MaterialPBR
{
    float3 albedo;
    float4 emissive; //xyz-color w-strength
    float roughness;
    float metallic;
    float ior;        
    float transmission;
    uint32_t albedoTexID;
    uint32_t albedoSamplerID;
    uint32_t normalTexID;
    uint32_t normalSamplerID;
    uint32_t metallicRoughnessTexID;
    uint32_t metallicRoughnessSamplerID;
    uint32_t transmissionTexID;
    float clearcoat;
    float clearcoatRoughness;
};

struct Vertex
{
    float3 pos;
    float3 normal;
    float2 uv;
};

static const float PI = 3.14159265358979323846f;
static const uint rayFlags = RAY_FLAG_FORCE_OPAQUE;
static const uint32_t maxBounces = 32;
static const float3 environmentColor = float3(0.1f, 0.1f, 0.15f);
//static const float3 environmentColor = float3(0.f, 0.f, 0.f);

uint pcgHash(uint input)
{
    uint state = input * 747796405u + 289133645u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float nextRand(inout uint seed)
{
    seed = seed * 1664525u + 1013904223u;
    return float(seed) / 4294967295.0f;
}

float clamp01(float input)
{
    return max(0, min(1, input));
}

float safeRoughness(float input)
{
    return max(0.035f, input);
}

float3 tonemapACES(float3 x) 
{
    float a = 2.51f;
    float b = 0.03f;
    float c = 2.43f;
    float d = 0.59f;
    float e = 0.14f;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

float specularSamplingProbability(MaterialPBR mat)
{
    float metallic = clamp01(mat.metallic);
    float roughness = safeRoughness(mat.roughness);
    
    float probability = 0.08f * (1.0f - metallic) + metallic;
    // Smooth surfaces need more specular samples.
    probability += (1.0f - roughness) * 0.25f;
    return clamp01(probability);
}

void makeBasisFromNormal(
    inout float3 normal,
    inout float3 tangent,
    inout float3 bitangent
) 
{
    float3 helper =
        abs(normal.z) < 0.999 ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    tangent = normalize(cross(helper, normal));
    bitangent = normalize(cross(normal, tangent));
}

float3 localToWorld(
    inout float3 local_direction,
    inout float3 normal
) {
    float3 tangent;
    float3 bitangent;
    makeBasisFromNormal(normal, tangent, bitangent);

    return normalize(
        tangent * local_direction.x +
            bitangent * local_direction.y +
            normal * local_direction.z
            );
}

float3 sampleSpecularGGX(float3 viewDir, float3 surfaceNormal, float roughness, inout uint seed)
{
    roughness = safeRoughness(roughness);
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;

    float u1 = nextRand(seed);
    float u2 = nextRand(seed);

    float phi = 2.0f * PI * u1;

    float cos_theta = sqrt((1.0f - u2) / (1.0f + (alpha2 - 1.0f) * u2));

    float sin_theta = sqrt(max(0.0f, 1.0f - cos_theta * cos_theta));

    float3 halfVectorLocal = float3( sin_theta * cos(phi), sin_theta * sin(phi), cos_theta );

    float3 halfVector = localToWorld(halfVectorLocal, surfaceNormal);

    float3 lightDir = normalize(reflect(-viewDir, halfVector));

    return lightDir;
}

float distributionGGX(float3 surfaceNormal, float3 halfVector, float roughness)
{
    roughness = safeRoughness(roughness);

    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;

    float normalDotHalf = max(dot(surfaceNormal, halfVector), 0.0f);

    float normalDotHalf2 = normalDotHalf * normalDotHalf;

    float denominator =  normalDotHalf2 * (alpha2 - 1.0f) + 1.0f;

    return alpha2 / (PI * denominator * denominator + 1e-7f);
}

float pdfSpecularGGX(float3 viewDir, float3 lightDir, float3 surfaceNormal, float roughness)
{
    roughness = safeRoughness(roughness);

    float3 halfVector = normalize(viewDir + lightDir);

    float normalDotHalf = max(dot(surfaceNormal, halfVector), 0.f);

    float viewDotHalf = max(dot(viewDir, halfVector), 1e-4f);

    float distribution = distributionGGX(surfaceNormal, halfVector, roughness);

    float pdfHalfVector = distribution * normalDotHalf;

    return pdfHalfVector / (4.0f * viewDotHalf + 1e-4f);
}

float3 sampleDiffuseCosine(float3 surfaceNormal, inout uint seed)
{
    float u1 = nextRand(seed);
    float u2 = nextRand(seed);

    float r = sqrt(u1);
    float phi = 2.0f * PI * u2;

    float x = r * cos(phi);
    float y = r * sin(phi);
    float z = sqrt(max(0.0f, 1.0f - x * x - y * y));

    float3 localNormal = float3(x,y,z);
    return localToWorld(localNormal, surfaceNormal);
}

float pdfDiffuseCosine(float3 surfaceNormal, float3 bounceDir)
{
    float angle = max(dot(surfaceNormal, bounceDir), 0.0f);
    return angle / PI;
}

float3 fresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(clamp01(1.0f - cosTheta), 5.0f);
}

float geometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0f;

    float alpha = roughness * roughness;
    float k = (alpha * alpha) / 2.0f;
    return NdotV / (NdotV * (1.0f - k) + k + 1e-6f);
}

float geometrySmith(float NdotV, float NdotL, float roughness)
{
    return geometrySchlickGGX(NdotV, roughness) * geometrySchlickGGX(NdotL, roughness);
}

float3 evalBRDF(float3 viewDir, float3 lightDir, float3 normal, MaterialPBR mat, float3 albedo)
{
    float NdotV = max(dot(normal, viewDir), 1e-4f);
    float NdotL = max(dot(normal, lightDir), 1e-4f);
    float3 H = normalize(viewDir + lightDir);
    float VdotH = max(dot(viewDir, H), 0.0f);

    float metallic = clamp01(mat.metallic);
    float roughness = safeRoughness(mat.roughness);

    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 F = fresnelSchlick(VdotH, F0);

    float D = distributionGGX(normal, H, roughness);
    float G = geometrySmith(NdotV, NdotL, roughness);
    float3 specular = (D * G * F) / (4.0f * NdotV * NdotL + 1e-6f);

    float3 kD = (1.0f - F) * (1.0f - metallic);
    float3 diffuse = kD * (albedo / PI);

    return diffuse + specular;
}

float3 PathTracingIterative(RayDesc startRay, inout uint seed)
{
    float3 accumulatedColor = float3(0.0f, 0.0f, 0.0f);
    float3 throughput       = float3(1.0f, 1.0f, 1.0f); // RayEnergy

    RayDesc currentRay = startRay;

    for (uint bounce = 0; bounce < maxBounces; bounce++)
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
        query.TraceRayInline(sceneTLAS, rayFlags, 0xFF, currentRay);
        query.Proceed();

        if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        {
            accumulatedColor += environmentColor * throughput;
            break;
        }

        uint meshIndex = query.CommittedInstanceID();
        uint primitiveIndex = query.CommittedPrimitiveIndex();
        MeshPassportGPU passport = sceneMeshes[meshIndex];
        
        Vertex*   vertexArray = (Vertex*)passport.vertexAddress;
        uint32_t* indexArray  = (uint32_t*)passport.indexAddress;
        uint32_t materialID = materialIDs[passport.materialIDsOffset + primitiveIndex];
        
        uint i0 = indexArray[primitiveIndex * 3 + 0];
        uint i1 = indexArray[primitiveIndex * 3 + 1];
        uint i2 = indexArray[primitiveIndex * 3 + 2];
        
        Vertex v0 = vertexArray[i0];
        Vertex v1 = vertexArray[i1];
        Vertex v2 = vertexArray[i2];
        
        float2 bary = query.CommittedTriangleBarycentrics();
        float3 objNormal = v0.normal * (1.0f - bary.x - bary.y) + v1.normal * bary.x + v2.normal * bary.y;
        float2 texUV = v0.uv * (1.0f - bary.x - bary.y) + v1.uv * bary.x + v2.uv * bary.y;
        
        float3x4 objectToWorld = query.CommittedObjectToWorld3x4();
        float3 surfaceNormal = normalize(mul((float3x3)objectToWorld, objNormal));

        MaterialPBR mat = materials[materialID];

        float3 albedo = mat.albedo;
        if (mat.albedoTexID != INVALID_ID)
        {
            albedo = globalTextures[NonUniformResourceIndex(mat.albedoTexID)].SampleLevel(
                globalSamplers[NonUniformResourceIndex(mat.albedoSamplerID)], 
                texUV, 
                0.0f
            ).rgb;
        }

        float roughness = mat.roughness;

        float3 emissiveColor = mat.emissive.xyz * mat.emissive.w;
        accumulatedColor += emissiveColor * throughput;

        if (any(emissiveColor > 0.0f))
        {
            break;
        }


        float3 viewDir = -currentRay.Direction;

        float3 bounceDir;
        
        float specularProbability = specularSamplingProbability(mat);

        if(nextRand(seed) < specularProbability)
        {

            bounceDir = sampleSpecularGGX( viewDir, surfaceNormal, roughness, seed );
        }
        else
        {
            bounceDir = sampleDiffuseCosine(surfaceNormal, seed);
        }

        if(dot(bounceDir, surfaceNormal) < 0.f) break;

        float pdfDiffuse = pdfDiffuseCosine(surfaceNormal, bounceDir);

        float pdfSpecular = pdfSpecularGGX(viewDir, bounceDir, surfaceNormal, roughness);

        float pdfMixed = (1.0f - specularProbability) * pdfDiffuse + specularProbability * pdfSpecular;

        if(pdfMixed <= 1e-6f) break;

        float normalDotBounce = max(0.f, dot(surfaceNormal, bounceDir));

        if(normalDotBounce <= 0.0f) break;

        float cosTheta = max(dot(bounceDir, surfaceNormal), 0.0f);

        float3 brdf = evalBRDF(viewDir, bounceDir, surfaceNormal, mat, albedo);
        throughput *= (brdf * normalDotBounce) / pdfMixed;

        if (all(throughput < 0.001f))
        {
            break;
        }

        RayDesc bouncedRay;
        bouncedRay.Origin    = currentRay.Origin + currentRay.Direction * query.CommittedRayT() + surfaceNormal * 0.001f;
        bouncedRay.TMin      = 0.001f;
        bouncedRay.Direction = bounceDir;
        bouncedRay.TMax      = 10000.0f;

        currentRay = bouncedRay;
    }

    return accumulatedColor;
}


[numthreads(16, 16, 1)]
[shader("compute")]
void main(uint3 globalID : SV_DispatchThreadID)
{
    uint x = globalID.x;
    uint y = globalID.y;


    /*
    ################################
    #(0,0)                (2560, 0)#
    #                              #
    #                              #
    #                              #
    #                              #
    #(0, 1440)         (2560, 1440)#
    ################################

    storageImage[(x, y)]...
    */

    float width = pushData.width;
    float height = pushData.height;

    if (x >= width || y >= height) return;

    //new.number = new.low + (old.number - old.low) * (new.high - new.low) / (old.high - old.low)

    float oldLowX = 0.f;
    float oldHighX = 2560.f;
    float oldX = float(x);
    float newLowX = -1.f;
    float newHighX = 1.f;
    
    float oldLowY = 0.f;
    float oldHighY = 1440.f;
    float oldY = float(y);
    float newLowY =  1.f;
    float newHighY = -1.f;

    float2 uv = float2(
        newLowX + (oldX - oldLowX) * (newHighX - newLowX) / (oldHighX - oldLowX),
        newLowY + (oldY - oldLowY) * (newHighY - newLowY) / (oldHighY - oldLowY),
    ); 

    /*
    #################################
    #(-1,-1)     (0, -1)     (1, -1)#
    #                               #
    #                               #
    #(-1, 0)                  (1, 0)#
    #                               #
    #                               #
    #(-1, 1)     (0, 1)       (1, 1)#
    #################################
    */

    uint pixelIndex = y * uint(pushData.width) + x;
    uint seed = pcgHash(pixelIndex + pushData.sampleIndex * 71311u);

    float4 targetWorld = mul(pushData.invProjView, float4(uv.x, uv.y, 0.0f, 1.0f));
    targetWorld /= targetWorld.w;

    float3 cameraPos = pushData.position;
    float3 rayOrigin = cameraPos; 
    float3 rayDir    = normalize(targetWorld.xyz - cameraPos);

    RayDesc ray;
    ray.Origin    = rayOrigin;
    ray.TMin      = 0.001f;
    ray.Direction = rayDir;
    ray.TMax      = 10000.0f;

    RayQuery<rayFlags> sq;

    
    float3 result = float3(0.f, 0.f, 0.f);
    //for(int i = 0; i < 1; i++)
    //{
    result += PathTracingIterative(ray, seed);
    //}

    if(pushData.sampleIndex == 0)
    {
        accumulationImage[uint2(x, y)] = float4(0.f, 0.f, 0.f, 0.f);
        accumulationImage[uint2(x, y)].xyz += result;
    }
    else
    {
        accumulationImage[uint2(x, y)].xyz += result;
    }

    //result = tonemapACES(result / 1.f);

    //storageImage[uint2(x, y)] = float4(result, 1.0f);
    
/*
    
    sq.TraceRayInline(sceneTLAS, rayFlags, 0xFF, ray);

    sq.Proceed();

    float4 pixelColor;

    if (sq.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
    {
        uint meshIndex = sq.CommittedInstanceID();
        uint primitiveIndex = sq.CommittedPrimitiveIndex();

        MeshPassportGPU passport = sceneMeshes[meshIndex];

        Vertex*   vertexArray = (Vertex*)passport.vertexAddress;
        uint32_t* indexArray  = (uint32_t*)passport.indexAddress;

        uint32_t materialID = materialIDs[passport.materialIDsOffset + primitiveIndex];

        uint i0 = indexArray[primitiveIndex * 3 + 0];
        uint i1 = indexArray[primitiveIndex * 3 + 1];
        uint i2 = indexArray[primitiveIndex * 3 + 2];

        Vertex v0 = vertexArray[i0];
        Vertex v1 = vertexArray[i1];
        Vertex v2 = vertexArray[i2];

        float2 bary = sq.CommittedTriangleBarycentrics();

        float3 objNormal = v0.normal * (1.0f - bary.x - bary.y) + v1.normal * bary.x + v2.normal * bary.y;

        float2 texUV = v0.uv * (1.0f - bary.x - bary.y) + v1.uv * bary.x + v2.uv * bary.y;

        float3x4 objectToWorld = sq.CommittedObjectToWorld3x4();

        float3 worldNormal = mul((float3x3)objectToWorld, objNormal);

        worldNormal = normalize(worldNormal);

        float diff = max(dot(worldNormal, -rayDir), 0.1f);

        MaterialPBR mat = materials[materialID];

        float3 finalColor = mat.albedo;

        if (mat.albedoTexID != INVALID_ID)
        {
            float3 texColor = globalTextures[NonUniformResourceIndex(mat.albedoTexID)].SampleLevel(
                globalSamplers[NonUniformResourceIndex(mat.albedoSamplerID)], 
                texUV, 
                0.0f
            ).rgb;
        
            finalColor *= texColor;
        }


        //finalColor = finalColor * diff;
        storageImage[uint2(x, y)] = float4(finalColor, 1.0f);
    }
    else
    {
        storageImage[uint2(x, y)] = float4(0.1f, 0.1f, 0.15f, 1.0f);
    }*/
}

