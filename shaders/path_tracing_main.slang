[[vk::binding(0, 0)]] RaytracingAccelerationStructure sceneTLAS;
[[vk::binding(1, 0)]] RWTexture2D<float4> outAccumulation;
[[vk::binding(2, 0)]] RWTexture2D<float4> outDiffuseRadianceHitT;
[[vk::binding(3, 0)]] RWTexture2D<float4> outSpecularRadianceHitT;
[[vk::binding(4, 0)]] RWTexture2D<float4> outBeautyColor;
[[vk::binding(5, 0)]] RWTexture2D<float4> outAlbedo;
[[vk::binding(6, 0)]] RWTexture2D<float4> outNormalRoughness;
[[vk::binding(7, 0)]] RWTexture2D<float>  outViewZ;
[[vk::binding(8, 0)]] RWTexture2D<float4> outMotionVectors;
[[vk::binding(9, 0)]]  StructuredBuffer<MeshPassportGPU> sceneMeshes;
[[vk::binding(10, 0)]] StructuredBuffer<uint32_t> materialIDs; 
[[vk::binding(11, 0)]] StructuredBuffer<MaterialPBR> materials;
[[vk::binding(12, 0)]] SamplerState globalSamplers[];
[[vk::binding(13, 0)]] Texture2D    globalTextures[];
[[vk::binding(0, 1)]] RWTexture2D<float4> storageImage;
[[vk::push_constant]]

ConstantBuffer<PushData> pushData;

struct PushData
{
    float4x4 invProjView;
    float4x4 projView;
    float4x4 prevProjView;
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
    uint32_t emissiveTexID;
    uint32_t emissiveSamplerID;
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

struct PathResult
{
    float3 beautyColor;
    float3 diffuseRadiance;
    float3 specularRadiance;
    float  firstBounceHitT;
    float  primaryRoughness;
    bool   isDiffusePath;
};

static const uint INVALID_ID = 0xFFFFFFFF;
static const float PI = 3.14159265358979323846f;
static const uint RAY_FLAGS = RAY_FLAG_FORCE_OPAQUE;
static const uint32_t MAX_BOUNCES = 32;
static const float3 ENVIRONMENT_COLOR = float3(0.1f, 0.1f, 0.15f);
static const float DEPTH_MAX = 10000.f; 

uint pcgHash(inout uint state)
{
    uint prev = state * 747796405u + 2891336453u;
    uint word = ((prev >> ((prev >> 28u) + 4u)) ^ prev) * 277803737u;
    state = prev;
    return (word >> 22u) ^ word;
}

float nextRand(inout uint state)
{
    return float(pcgHash(state)) / 4294967296.0f;
}

float clamp01(float input)
{
    return max(0, min(1, input));
}

float safeRoughness(float input)
{
    return max(0.035f, input);
}

float specularSamplingProbability(float metallic, float roughness)
{
    metallic = clamp01(metallic);
    roughness = safeRoughness(roughness);
    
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

    float viewDotHalf = max(dot(viewDir, halfVector), 1e-3f);

    float distribution = distributionGGX(surfaceNormal, halfVector, roughness);

    float pdfHalfVector = distribution * normalDotHalf;

    return pdfHalfVector / (4.0f * viewDotHalf + 1e-3f);
}

float3 sampleSpecularVNDF(float3 V, float3 N, float roughness, inout uint seed)
{
    roughness = safeRoughness(roughness);
    float alpha = roughness * roughness;

    float3 T, B;
    makeBasisFromNormal(N, T, B);

    float3 Vlocal = float3(dot(V, T), dot(V, B), dot(V, N));
    float3 Vh = normalize(float3(alpha * Vlocal.x, alpha * Vlocal.y, Vlocal.z));

    float lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    float3 T1 = lensq > 0.0f ? float3(-Vh.y, Vh.x, 0.0f) * rsqrt(lensq) : float3(1.0f, 0.0f, 0.0f);
    float3 T2 = cross(Vh, T1);

    float u1 = nextRand(seed);
    float u2 = nextRand(seed);
    float r = sqrt(u1);
    float phi = 2.0f * PI * u2;
    float t1 = r * cos(phi);
    float t2 = r * sin(phi);
    float s = 0.5f * (1.0f + Vh.z);
    t2 = (1.0f - s) * sqrt(max(0.0f, 1.0f - t1 * t1)) + s * t2;

    float3 Nh = t1 * T1 + t2 * T2 + sqrt(max(0.0f, 1.0f - t1 * t1 - t2 * t2)) * Vh;
    float3 Hlocal = normalize(float3(alpha * Nh.x, alpha * Nh.y, max(0.0f, Nh.z)));
    float3 H = normalize(T * Hlocal.x + B * Hlocal.y + N * Hlocal.z);

    return normalize(reflect(-V, H));
}

float pdfSpecularVNDF(float3 V, float3 L, float3 N, float roughness)
{
    roughness = safeRoughness(roughness);
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;

    float3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 1e-3f);
    float D = distributionGGX(N, H, roughness);
    float G1 = 1.0f / (1.0f + smithLambda(NdotV, alpha2));

    return (D * G1) / (4.0f * NdotV);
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

float pdfDiffuseCosine(float3 N, float3 L)
{
    float angle = max(dot(N, L), 0.0f);
    return angle / PI;
}

float3 fresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(clamp01(1.0f - cosTheta), 5.0f);
}

float smithLambda(float NdotX, float alpha2)
{
    float NdotX2 = NdotX * NdotX;
    return (-1.0f + sqrt(1.0f + alpha2 * (1.0f - NdotX2) / max(NdotX2, 1e-6f))) * 0.5f;
}

float geometrySmith(float NdotV, float NdotL, float roughness)
{
    roughness = safeRoughness(roughness);
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    
    float lambdaV = smithLambda(NdotV, alpha2);
    float lambdaL = smithLambda(NdotL, alpha2);
    
    return 1.0f / (1.0f + lambdaV + lambdaL);
}

float3 totalBRDF(float3 viewDir, float3 lightDir, float3 normal, float metallic, float roughness, float3 albedo)
{
    float NdotV = max(dot(normal, viewDir), 1e-3f);
    float NdotL = max(dot(normal, lightDir), 1e-3f);
    float3 H = normalize(viewDir + lightDir);
    float VdotH = max(dot(viewDir, H), 0.0f);

    metallic = clamp01(metallic);
    roughness = safeRoughness(roughness);

    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 F = fresnelSchlick(VdotH, F0);

    float D = distributionGGX(normal, H, roughness);
    float G = geometrySmith(NdotV, NdotL, roughness);
    float3 specular = (D * G * F) / (4.0f * NdotV * NdotL + 1e-6f);

    float3 kD = (1.0f - F) * (1.0f - metallic);
    float3 diffuse = kD * (albedo / PI);

    return diffuse + specular;
}

float3 diffuseBRDF(float3 viewDir, float3 lightDir, float metallic, float roughness, float3 albedo) 
{
    float3 H = normalize(viewDir + lightDir);
    float VdotH = max(dot(viewDir, H), 0.0f);

    metallic = clamp01(metallic);
    roughness = safeRoughness(roughness);

    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 F = fresnelSchlick(VdotH, F0);

    float3 kD = (1.0f - F) * (1.0f - metallic);
    return kD * (albedo / PI);
}

float3 specBRDF(float3 viewDir, float3 lightDir, float3 normal, float metallic, float roughness, float3 albedo) 
{
    float NdotV = max(dot(normal, viewDir), 1e-3f);
    float NdotL = max(dot(normal, lightDir), 1e-3f);
    float3 H = normalize(viewDir + lightDir);
    float VdotH = max(dot(viewDir, H), 0.0f);

    metallic = clamp01(metallic);
    roughness = safeRoughness(roughness);

    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 F = fresnelSchlick(VdotH, F0);

    float D = distributionGGX(normal, H, roughness);
    float G = geometrySmith(NdotV, NdotL, roughness);

    return (D * G * F) / (4.0f * NdotV * NdotL + 1e-6f);
}

PathResult TracePixelAOV(RayDesc startRay, uint2 pixelCoord, float2 cleanUV, inout uint seed)
{
    PathResult res = (PathResult)0;
    res.firstBounceHitT = 0.0f;

    float3 throughput = float3(1.0f, 1.0f, 1.0f);
    RayDesc currentRay = startRay;

    float3 primaryAlbedo = float3(0.0f);
    float3 primarySpecFactor = float3(1.0f);//float3 primarySpecFactor = float3(0.04f);

    for (uint bounce = 0; bounce < MAX_BOUNCES; bounce++)
    {
        RayQuery<RAY_FLAGS> query;
        query.TraceRayInline(sceneTLAS, RAY_FLAGS, 0xFF, currentRay);
        query.Proceed();

        if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        {
            if (bounce == 0) //environment
            {   
                outAlbedo[pixelCoord]          = float4(0.0f, 0.0f, 0.0f, 1.0f);
                outNormalRoughness[pixelCoord] = float4(0.0f, 0.0f, 1.0f, 1.0f);
                outViewZ[pixelCoord]           = DEPTH_MAX;
                outMotionVectors[pixelCoord]   = float4(0.0f, 0.0f, 0.0f, 0.0f);
                res.beautyColor = ENVIRONMENT_COLOR;
                res.primaryRoughness = 1.0f;
                return res;
            }

            if (res.isDiffusePath) res.diffuseRadiance += ENVIRONMENT_COLOR * throughput;
            else                   res.specularRadiance += ENVIRONMENT_COLOR * throughput;
            break;
        }

        if (bounce == 1)
        {
            res.firstBounceHitT = query.CommittedRayT();
        }

        // --- GETTING INFO ABOUT TRIANGLE ---
        uint meshIndex = query.CommittedInstanceID();
        uint primitiveIndex = query.CommittedPrimitiveIndex();
        MeshPassportGPU passport = sceneMeshes[meshIndex];
        
        Vertex*   vertexArray = (Vertex*)passport.vertexAddress;
        uint32_t* indexArray  = (uint32_t*)passport.indexAddress;
        uint32_t materialID = materialIDs[passport.materialIDsOffset + primitiveIndex];
        
        Vertex v0 = vertexArray[indexArray[primitiveIndex * 3 + 0]];
        Vertex v1 = vertexArray[indexArray[primitiveIndex * 3 + 1]];
        Vertex v2 = vertexArray[indexArray[primitiveIndex * 3 + 2]];
        
        float2 bary = query.CommittedTriangleBarycentrics();
        float3 objNormal = v0.normal * (1.0f - bary.x - bary.y) + v1.normal * bary.x + v2.normal * bary.y;
        float2 texUV = v0.uv * (1.0f - bary.x - bary.y) + v1.uv * bary.x + v2.uv * bary.y;  
        float3x4 objectToWorld = query.CommittedObjectToWorld3x4();

        float3 N = normalize(mul((float3x3)objectToWorld, objNormal));

        MaterialPBR mat = materials[materialID];

        if (mat.normalTexID != INVALID_ID)
        {
            float3 mapN = globalTextures[NonUniformResourceIndex(mat.normalTexID)].SampleLevel(
                                                                                      globalSamplers[NonUniformResourceIndex(mat.normalSamplerID)], texUV, 0.0f
            ).rgb * 2.f - 1.f;

            float3 e1 = mul(objectToWorld, float4(v1.pos - v0.pos, 0.0f));
            float3 e2 = mul(objectToWorld, float4(v2.pos - v0.pos, 0.0f));
            float2 duv1 = v1.uv - v0.uv;
            float2 duv2 = v2.uv - v0.uv;
            float det = duv1.x * duv2.y - duv2.x * duv1.y;

            if (abs(det) > 1e-7f)
            {
                float signDet = det < 0.0f ? -1.0f : 1.0f;
                float3 T = (e1 * duv2.y - e2 * duv1.y) * signDet;
                T = normalize(T - N * dot(T, N));
                float3 B = cross(N, T) * signDet;
                N = normalize(T * mapN.x + B * mapN.y + N * mapN.z);
            }
        }

        if (dot(N, currentRay.Direction) > 0.0f) N = -N;

        float3 albedo = mat.albedo;
        if (mat.albedoTexID != INVALID_ID)
        {
            albedo = globalTextures[NonUniformResourceIndex(mat.albedoTexID)].SampleLevel(
                globalSamplers[NonUniformResourceIndex(mat.albedoSamplerID)], texUV, 0.0f
            ).rgb;
        }

        float3 emissiveColor = mat.emissive.xyz * mat.emissive.w;
        if (mat.emissiveTexID != INVALID_ID) 
        {
            emissiveColor = globalTextures[NonUniformResourceIndex(mat.emissiveTexID)].SampleLevel(
                globalSamplers[NonUniformResourceIndex(mat.emissiveSamplerID)], texUV, 0.0f
            ).rgb * mat.emissive.w;
        }

        float metallic = mat.metallic;
        float roughness = mat.roughness;
        if (mat.metallicRoughnessTexID != INVALID_ID) 
        {
            float4 metallicRoughness = globalTextures[NonUniformResourceIndex(mat.metallicRoughnessTexID)].SampleLevel(
                globalSamplers[NonUniformResourceIndex(mat.metallicRoughnessSamplerID)], texUV, 0.0f
            );

            metallic = metallicRoughness.b;
            roughness = metallicRoughness.g;
        }

        float3 hitPos = currentRay.Origin + currentRay.Direction * query.CommittedRayT();
        float3 V = -currentRay.Direction;

        if (bounce == 0)
        {
            outAlbedo[pixelCoord]          = float4(albedo, 1.0f);
            outNormalRoughness[pixelCoord] = float4(N, roughness);

            float4 currClip = mul(pushData.projView, float4(hitPos, 1.0f));
            float4 prevClip = mul(pushData.prevProjView, float4(hitPos, 1.0f));

            float2 currUV = (currClip.xy / currClip.w) * float2(0.5f, -0.5f) + 0.5f;
            float2 prevUV = (prevClip.xy / prevClip.w) * float2(0.5f, -0.5f) + 0.5f;

            outMotionVectors[pixelCoord] = float4(prevUV - currUV, 0.0f, 0.0f);
            outViewZ[pixelCoord] = abs(currClip.w);

            primaryAlbedo = max(albedo, float3(0.001f));
            res.primaryRoughness = roughness;
            if (any(emissiveColor > 0.0f))
            {
                res.beautyColor = emissiveColor;
                res.diffuseRadiance = emissiveColor;
                outAlbedo[pixelCoord] = float4(1.0f, 1.0f, 1.0f, 1.0f);
                return res;
            }
        }
        else
        {
            if (res.isDiffusePath) res.diffuseRadiance += emissiveColor * throughput;
            else                   res.specularRadiance += emissiveColor * throughput;

            if (any(emissiveColor > 0.0f)) break;
        }

        float specularProbability = specularSamplingProbability(metallic, roughness);
        float3 L;
        bool choseSpecular = (nextRand(seed) < specularProbability);

        if (bounce == 0) res.isDiffusePath = !choseSpecular;

        if (choseSpecular) L = sampleSpecularVNDF(V, N, roughness, seed);
        else               L = sampleDiffuseCosine(N, seed);

        if (dot(L, N) <= 0.0f) break;

        float pdfDiffuse = pdfDiffuseCosine(N, L);
        float pdfSpecular = pdfSpecularVNDF(V, L, N, roughness);
        float pdfMixed = (1.0f - specularProbability) * pdfDiffuse + specularProbability * pdfSpecular;
        if (pdfMixed <= 1e-4f) break;

        float NdotL = max(0.0f, dot(N, L));

        if (bounce == 0)
        {
            if (res.isDiffusePath)
            {
                float pdf = pdfDiffuse * max(1.0f - specularProbability, 1e-4f);
                if (pdf <= 1e-4f) break;
                float3 brdf = diffuseBRDF(V, L, metallic, roughness, albedo);
                throughput *= ((brdf / primaryAlbedo) * NdotL) / pdf;
            }
            else
            {
                float pdf = pdfSpecular * max(specularProbability, 1e-4f);
                if (pdf <= 1e-4f) break;
                float3 brdf = specBRDF(V, L, N, metallic, roughness, albedo);
                throughput *= ((brdf / primarySpecFactor) * NdotL) / pdf;
            }
        }
        else
        {
            float3 brdf = totalBRDF(V, L, N, metallic, roughness, albedo);
            throughput *= (brdf * NdotL) / pdfMixed;
        }

        if (all(throughput < 0.001f)) break;

        currentRay.Origin    = hitPos + N * 0.0001f;
        currentRay.TMin      = 0.001f;
        currentRay.Direction = L;
        currentRay.TMax      = 10000.0f;
    }

    res.beautyColor = res.diffuseRadiance * primaryAlbedo + res.specularRadiance * primarySpecFactor;
    return res;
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

    if (x >= uint(pushData.width) || y >= uint(pushData.height)) return;

    uint2 pixel = uint2(x, y);
    uint seed = (x * 1973u) ^ (y * 9277u) ^ (pushData.sampleIndex * 26699u);
    pcgHash(seed);
    pcgHash(seed);

    // no jitter
    float2 cleanUV = float2(
        -1.0f + (float(x) + 0.5f) * 2.0f / pushData.width,
         1.0f - (float(y) + 0.5f) * 2.0f / pushData.height
    );

    // UV with subpixel jitter
    float2 jitterUV = pushData.sampleIndex == 0 ? cleanUV : float2(
        -1.0f + (float(x) + nextRand(seed)) * 2.0f / pushData.width,
         1.0f - (float(y) + nextRand(seed)) * 2.0f / pushData.height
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

    float4 targetWorld = mul(pushData.invProjView, float4(jitterUV.x, jitterUV.y, 0.0f, 1.0f));
    targetWorld /= targetWorld.w;

    RayDesc ray;
    ray.Origin    = pushData.position;
    ray.TMin      = 0.001f;
    ray.Direction = normalize(targetWorld.xyz - pushData.position);
    ray.TMax      = 10000.0f;

    PathResult res = TracePixelAOV(ray, pixel, cleanUV, seed);

    outBeautyColor[pixel]          = float4(res.beautyColor, 1.0f);

    float diffHitT = res.isDiffusePath ? res.firstBounceHitT : 0.0f;
    float specHitT = !res.isDiffusePath ? res.firstBounceHitT : 0.0f;

    outDiffuseRadianceHitT[pixel]  = float4(res.diffuseRadiance, diffHitT);
    outSpecularRadianceHitT[pixel] = float4(res.specularRadiance, specHitT);
    
    if (pushData.sampleIndex == 0)
        outAccumulation[pixel] = float4(res.beautyColor, 1.0f);
    else
        outAccumulation[pixel].xyz += res.beautyColor;
}
