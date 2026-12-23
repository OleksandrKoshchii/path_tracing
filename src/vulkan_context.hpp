#pragma once

#define VK_VERSION_1_3 1
#define VULKAN_HPP_NO_STRUCT_CONSTRUCTORS 
#define GLFW_INCLUDE_VULKAN

#include <vulkan/vulkan_raii.hpp>
#include <GLFW/glfw3.h>

#include <iostream>
#include <ranges>
#include <fstream>
#include <cmath>
#include <unordered_map>
#include <glm/gtc/matrix_transform.hpp>

#include "constants.hpp"
#include "geometry/vk_context_scene_object.hpp"
#include "geometry/mesh.hpp"
#include "scene/scene.hpp"
#include "asset_manager.hpp"
#include "geometry/vertex.hpp"
#include "texture.hpp"
#include "nrd_denoiser.hpp"
#include "external/cgltf.h"
#include "external/stb_image.h"


#ifdef NDEBUG
constexpr bool enableValidationLayers = false;
#else
constexpr bool enableValidationLayers = true;
#endif

const std::vector<char const*> validationLayers = {
    "VK_LAYER_KHRONOS_validation"
};

struct GBufferAttachment
{
    vk::raii::Image        image       = nullptr;
    vk::raii::DeviceMemory memory      = nullptr;
    vk::raii::ImageView    view        = nullptr;
    vk::Format             format      = vk::Format::eUndefined;
};

struct PostProcessPushData 
{
    uint32_t samplesQuantity;
    uint32_t debugMode; // 0=Accumulation, 1=Diffuse, 2=Specular, 3=Beauty(1spp), 4=Albedo, 5=Normals, 6=ViewZ, 7=MotionVectors
};

class VulkanContext
{
public:
    VulkanContext() {}

    VulkanContext(GLFWwindow* window, AssetManager &assetManager);

    enum class PipelineType 
    {
        Graphics,
        Compute,
        PATH_TRACING
    };

    void drawFrame(PipelineType type);

    void executePathTracing();

    void update(Scene& scene);

    void cleanup();

    uint32_t debugBufferMode_ = 0;
    bool useDenoiser_ = false;
    bool resetDenoiserHistory_ = false;
    
    void switchDenoiserAlgorithm(NrdAlgorithm algo);
private:
    GLFWwindow* window_ = nullptr;
    AssetManager assetManager_;
    vk::raii::Context  context_;             //vulkan.so/vulkan-1.dll loader. Inits ptrs to basic driver functions, which we are going to use
    vk::raii::Instance instance_ = nullptr;  //logic connection between the gpu and the application
    vk::raii::DebugUtilsMessengerEXT debugMessenger_ = nullptr;
    vk::raii::PhysicalDevice physicalDevice_ = nullptr;
    vk::raii::Device logicalDevice_ = nullptr;
    vk::raii::Queue graphicsAndComputeQueue_ = nullptr;
    vk::raii::SurfaceKHR surface_ = nullptr;
    vk::raii::SwapchainKHR swapChain_ = nullptr;
    std::vector<vk::Image> swapChainImages_;
    vk::SurfaceFormatKHR   swapChainSurfaceFormat_;
    vk::Extent2D           swapChainExtent_;
    vk::PresentModeKHR     swapPresentMode_;
    std::vector<vk::raii::ImageView> swapChainImageViews_;
    std::vector<vk::raii::ImageView> storageImageViews_;

    vk::raii::PipelineLayout pathTracingPipelineLayout_ = nullptr;
    vk::raii::Pipeline pathTracingPipeline_ = nullptr;

    vk::raii::PipelineLayout postprocessingPipelineLayout_ = nullptr;
    vk::raii::Pipeline postprocessingPipeline_ = nullptr;

    std::vector<vk::raii::DescriptorSetLayout> pathTracingDescriptorSetLayoutsRAII_;
    std::vector<vk::DescriptorSetLayout> pathTracingDescriptorSetLayouts_;

    std::vector<vk::raii::DescriptorSetLayout> postprocessingDescriptorSetLayoutsRAII_;
    std::vector<vk::DescriptorSetLayout> postprocessingDescriptorSetLayouts_;

    vk::raii::DescriptorPool descriptorPool_ = nullptr;
    std::vector<vk::raii::DescriptorSets> pathTracingDescriptorSets_; //0 - static, 1 - dynamic
    std::vector<vk::raii::DescriptorSets> postprocessingDescriptorSets_; //0 - static, 1 - dynamic

    uint32_t queueIndex_ = ~0u;
    vk::raii::CommandPool commandPool_ = nullptr;
    std::vector<vk::raii::CommandBuffer> commandBuffers_;

    std::vector<vk::raii::Semaphore> presentCompleteSemaphores_;
    std::vector<vk::raii::Semaphore> renderFinishedSemaphores_;
    std::vector<vk::raii::Fence>     inFlightFences_;
    uint32_t frameIndex = 0;
    uint32_t currentSample = 0;
    bool needClearImage = true;

    std::vector<const char*> requiredDeviceExtensions_ = 
    {
        vk::KHRSwapchainExtensionName,
        vk::KHRAccelerationStructureExtensionName,
        vk::KHRDeferredHostOperationsExtensionName,
        vk::KHRRayQueryExtensionName,
        vk::KHRPushDescriptorExtensionName,
        vk::KHRComputeShaderDerivativesExtensionName
    };


    //#####################################################
    //#      THERE ARE SCENE DEPENDENT OBJECTS BELOW      #
    //#####################################################

    //###########################################################
    //#      ALLOCATED BUFFERS(VERTICES, INDICES, IMAGES)       #
    //###########################################################
    std::vector<vk::raii::Buffer> vertexBuffers_;
    std::vector<vk::raii::DeviceMemory> vertexDeviceMemories_;
    std::vector<vk::raii::Buffer> indexBuffers_;
    std::vector<vk::raii::DeviceMemory> indexDeviceMemories_;
    std::vector<MeshInfo> meshInfos_;

    std::vector<MeshPassportGPU> meshPassports_;
    vk::raii::Buffer meshPassportsBuffer_ = nullptr;
    vk::raii::DeviceMemory meshPassportsMemory_ = nullptr;

    std::vector<uint32_t> mtlByTriangleIndexArray_; //array that describes the material ID for each triangle for each mesh. Size = meshes quantity * triangles quanity of that mesh
    vk::raii::Buffer mtlIDsBuffer_ = nullptr;
    vk::raii::DeviceMemory mtlIDsMemory_ = nullptr;

    vk::raii::Buffer mtlsBuffer_ = nullptr;
    vk::raii::DeviceMemory mtlsMemory_ = nullptr;

    GBufferAttachment outAccumulation_;
    GBufferAttachment outDiffuseRadianceHitT_;
    GBufferAttachment outSpecularRadianceHitT_;
    GBufferAttachment outBeautyColor_;
    GBufferAttachment outAlbedo_;
    GBufferAttachment outNormalRoughness_;
    GBufferAttachment outViewZ_;
    GBufferAttachment outMotionVectors_;

    GBufferAttachment outDenoisedDiffuse_;
    GBufferAttachment outDenoisedSpecular_;

    DenoiserInitContext nrdInitCtx;
    std::unique_ptr<IDenoiser> activeDenoiser_;

    glm::mat4 currentView_{1.0f};
    glm::mat4 prevView_{1.0f};
    glm::mat4 currentProj_{1.0f};
    glm::mat4 prevProj_{1.0f};

    NrdAlgorithm currentAlgorithm_ = NrdAlgorithm::Reblur;

    //####################
    //#       BLAS       #
    //####################
    std::vector<vk::raii::Buffer> blasBuffers_;
    std::vector<vk::raii::DeviceMemory> blasMemories_;
    std::vector<vk::raii::AccelerationStructureKHR> blasHandles_;
    std::unordered_map<std::string_view, uint32_t> modelNameToBlasIndex_;

    
    //##################################
    //#       TLAS AND INSTANCES       #
    //##################################   
    std::vector<vkContextSceneObject> sceneObjects_;
    std::vector<vk::AccelerationStructureInstanceKHR> instances_;
    vk::raii::Buffer instancesBuffer_ = nullptr;
    vk::raii::DeviceMemory instancesMemory_ = nullptr;
    vk::raii::Buffer tlasBuffer_ = nullptr;
    vk::raii::DeviceMemory tlasMemory_ = nullptr;
    vk::raii::AccelerationStructureKHR tlasHandle_ = nullptr;

    //##########################################
    //#       TEXTURES, SAMPLERS, IMAGES       #
    //##########################################
    std::vector<vk::raii::Image> imageBuffers_;
    std::vector<vk::raii::DeviceMemory> imageMemories_;
    std::vector<vk::raii::ImageView> imageViews_;
    std::vector<vk::raii::Sampler> samplers_;

    PushData pushData;

    static std::vector<char> readFile(const std::string& filename) 
    {
        std::ifstream file(filename, std::ios::ate | std::ios::binary);

        if (!file.is_open()) {
            throw std::runtime_error("failed to open file!");
        }

        std::vector<char> buffer(file.tellg());

        file.seekg(0, std::ios::beg);
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));

        file.close();

        return buffer;
    }    

    void createInstance();
    static VKAPI_ATTR vk::Bool32 VKAPI_CALL debugCallback(vk::DebugUtilsMessageSeverityFlagBitsEXT       severity,
                                                      vk::DebugUtilsMessageTypeFlagsEXT              type,
                                                      const vk::DebugUtilsMessengerCallbackDataEXT * pCallbackData,
                                                      void *                                         pUserData);
    void setupDebugMessenger();
    void createSurface();
    bool isDeviceSuitable( vk::raii::PhysicalDevice const & physicalDevice );
    void pickPhysicalDevice();
    void createLogicalDevice();
    void createSwapChain();
    uint32_t chooseSwapMinImageCount(vk::SurfaceCapabilitiesKHR const &surfaceCapabilities);
    vk::SurfaceFormatKHR chooseSwapSurfaceFormat(const std::vector<vk::SurfaceFormatKHR>& availableFormats);
    vk::PresentModeKHR chooseSwapPresentMode(std::vector<vk::PresentModeKHR> const &availablePresentModes);
    vk::Extent2D chooseSwapExtent(vk::SurfaceCapabilitiesKHR const &capabilities);
    void createPresentImageViews();
    void createStorageImageViews();
    void createGraphicsPipeline();
    void createPathTracingPipeline();
    void createPostprocessingPipeline();
    [[nodiscard]] vk::raii::ShaderModule createShaderModule(const std::vector<char>& code) const;
    void createPathTracingDescriptorSets();
    void createCommandPool();
    void createCommandBuffers();
    void createSyncObjects();
    void recordGraphicsPipelineCommandBuffer(uint32_t imageIndex);
    void recordComputePipelineCommandBuffer(uint32_t imageIndex);
    void recordPathTracingAndPostprocessingPipelineCommandBuffer(uint32_t imageIndex);
    void transition_image_layout(
            uint32_t                imageIndex,
            vk::ImageLayout         old_layout,
            vk::ImageLayout         new_layout,
            vk::AccessFlags2        src_access_mask,
            vk::AccessFlags2        dst_access_mask,
            vk::PipelineStageFlags2 src_stage_mask,
            vk::PipelineStageFlags2 dst_stage_mask);

    std::vector<const char*> getRequiredInstanceExtensions();

    uint32_t findMemoryType(uint32_t typeFilter, vk::MemoryPropertyFlags properties);

    vk::raii::CommandBuffer beginSingleTimeCommands();
    void endSingleTimeCommands(vk::raii::CommandBuffer& commandBuffer);

    void createBLAS(
        vk::raii::Buffer &vertexBuffer,
        vk::raii::Buffer &indexBuffer, 
        MeshInfo &meshInfo, 
        vk::raii::CommandBuffer &cmd,
        std::vector<vk::raii::Buffer> &tempScratchBuffers,
        std::vector<vk::raii::DeviceMemory> &tempScratchMemories
    );
    void createInstances();

    void uploadAllModels(std::vector<std::string> &filenames);

    void allocateResourceBuffers();

    void allocateImages();

    void uploadModels(std::string& filename);

    void allocateModelBuffers(std::string &name, const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices, uint32_t materialIDoffset);

    void createBuffer(
        vk::DeviceSize size, 
        vk::BufferUsageFlags usage, 
        vk::MemoryPropertyFlags properties, 
        vk::raii::Buffer& buffer, 
        vk::raii::DeviceMemory& bufferMemory);

    void createImage(
        uint32_t width, 
        uint32_t height, 
        vk::Format format, 
        vk::ImageTiling tiling, 
        vk::ImageUsageFlags usage, 
        vk::MemoryPropertyFlags properties, 
        vk::raii::Image& image, 
        vk::raii::DeviceMemory& imageMemory,
        vk::raii::ImageView& imageView);

    void createTLAS();

    void createBLASes();

    void createSceneObjects();

};