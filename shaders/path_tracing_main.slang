//SET 0 SLOT 0: TLAS
[[vk::binding(0, 0)]] RaytracingAccelerationStructure sceneTLAS;

//SET 0 SLOT 1: scene meshes attributes
[[vk::binding(1, 0)]] StructuredBuffer<MeshPassportGPU> sceneMeshes;

//SET 0 SLOT 2
[[vk::binding(2, 0)]] StructuredBuffer<uint32_t> materialIDs; 

//SET 0 SLOT 3
[[vk::binding(3, 0)]] StructuredBuffer<MaterialPBR> materials;

[[vk::binding(4, 0)]] SamplerState globalSamplers[];

[[vk::binding(5, 0)]] Texture2D    globalTextures[];

//SET 1 SLOT 0: swapchain image
[[vk::binding(0, 1)]] RWTexture2D<float4> storageImage;

[[vk::push_constant]]
ConstantBuffer<Camera> pushData;

static const uint INVALID_ID = 0xFFFFFFFF;

struct Camera
{
    float4x4 invProjView;
    float4x4 projView;
    float3 position;
    float width;
    float height;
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
    float3 emissive;
    float roughness;
    float metallic;
    float ior;        
    float transmission;
    uint32_t albedoTexID;
    uint32_t albedoSamplerID;
    uint32_t normalTexID;
    uint32_t metallicRoughnessTexID;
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

    const uint rayFlags = RAY_FLAG_FORCE_OPAQUE;

    RayQuery<rayFlags> sq;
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


        finalColor = finalColor * diff;
        storageImage[uint2(x, y)] = float4(finalColor, 1.0f);
    }
    else
    {
        storageImage[uint2(x, y)] = float4(0.1f, 0.1f, 0.15f, 1.0f);
    }
}

