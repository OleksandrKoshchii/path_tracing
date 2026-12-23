#pragma once

#include <vulkan/vulkan.hpp>
#include <glm/glm.hpp>

struct DenoiserInitContext {
    vk::Instance       instance;
    vk::PhysicalDevice physicalDevice;
    vk::Device         device;
    vk::Queue          queue;
    uint32_t           queueFamilyIndex;
    uint32_t           width;
    uint32_t           height;
    uint32_t           framesInFlight;
};

struct DenoiserFrameInputs {
    vk::CommandBuffer cmd;
    uint32_t          frameIndex;
    bool              resetHistory;

    glm::mat4 view;
    glm::mat4 prevView;
    glm::mat4 proj;
    glm::mat4 prevProj;


    vk::Image beautyColor;
    vk::Image diffuseRadianceHitT;
    vk::Image specularRadianceHitT;
    vk::Image albedo;
    vk::Image normalRoughness;
    vk::Image viewZ;
    vk::Image motionVectors;


    vk::Image outDenoisedDiffuse;
    vk::Image outDenoisedSpecular;
    vk::Image outDenoisedBeauty;
};

class IDenoiser {
public:
    virtual ~IDenoiser() = default;
    virtual void initialize(const DenoiserInitContext& ctx) = 0;
    virtual void denoise(const DenoiserFrameInputs& inputs) = 0;
    virtual void destroy() = 0;
};