#pragma once

#include <glm/glm.hpp>

struct MaterialPBR //64 bytes
{
    alignas(16) glm::vec3 albedo;
    alignas(16) glm::vec4 emissive; // xyz-color w-strength
    float     roughness;
    float     metallic;
    float     ior;        
    float     transmission;
    uint32_t  albedoTexID;
    uint32_t  albedoSamplerID;
    uint32_t  emissiveTexID;
    uint32_t  emissiveSamplerID;
    uint32_t  normalTexID;
    uint32_t  normalSamplerID;
    uint32_t  metallicRoughnessTexID;
    uint32_t  metallicRoughnessSamplerID;
    uint32_t  transmissionTexID;
    float     clearcoat;
    float     clearcoatRoughness;
};
