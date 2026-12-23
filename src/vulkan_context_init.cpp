#include "vulkan_context.hpp"

VulkanContext::VulkanContext(GLFWwindow* window, AssetManager &assetManager) : window_(window), assetManager_(assetManager)
{   
    createInstance();
    setupDebugMessenger();
    createSurface();
    pickPhysicalDevice();
    createLogicalDevice();
    createSwapChain();
    createPresentImageViews();
    createStorageImageViews();

    createPathTracingPipeline();
    createCommandPool();

    allocateImages();


    createCommandBuffers();
    std::vector<std::string> modelNames;

    modelNames.emplace_back("assets/base.glb");
    modelNames.emplace_back("assets/doom.glb");
    uploadAllModels(modelNames);
    

    pushData.height = HEIGHT;
    pushData.width  = WIDTH;

    pushData.sampleIndex = 0;


    createBLASes();
    createSceneObjects();
    createTLAS();
    createPostprocessingPipeline();
    createPathTracingDescriptorSets();
    createSyncObjects();

    nrdInitCtx = DenoiserInitContext{
    .instance         = *instance_,
    .physicalDevice   = *physicalDevice_,
    .device           = *logicalDevice_,
    .queue            = *graphicsAndComputeQueue_,
    .queueFamilyIndex = queueIndex_,
    .width            = WIDTH,
    .height           = HEIGHT,
    .framesInFlight   = MAX_FRAMES_IN_FLIGHT
};
//activeDenoiser_ = std::make_unique<NrdDenoiser>(NrdAlgorithm::Reblur);
//activeDenoiser_->initialize(nrdInitCtx);


}

vk::raii::CommandBuffer VulkanContext::beginSingleTimeCommands()
{
    vk::CommandBufferAllocateInfo allocInfo{
        .commandPool        = *commandPool_,
        .level              = vk::CommandBufferLevel::ePrimary,
        .commandBufferCount = 1
    };

    vk::raii::CommandBuffers commandBuffers(logicalDevice_, allocInfo);
    vk::raii::CommandBuffer commandBuffer = std::move(commandBuffers[0]);

    vk::CommandBufferBeginInfo beginInfo{
        .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit
    };
    commandBuffer.begin(beginInfo);

    return commandBuffer;
}

void VulkanContext::endSingleTimeCommands(vk::raii::CommandBuffer& commandBuffer)
{
    commandBuffer.end();

    vk::SubmitInfo submitInfo{
        .commandBufferCount = 1,
        .pCommandBuffers    = &*commandBuffer
    };

    graphicsAndComputeQueue_.submit(submitInfo, nullptr);
    graphicsAndComputeQueue_.waitIdle(); 
}

void VulkanContext::cleanup()
{
    logicalDevice_.waitIdle();
}

void VulkanContext::createInstance() 
{
    constexpr vk::ApplicationInfo appInfo
    {
        .pApplicationName   = "Path Tracer",
        .applicationVersion = VK_MAKE_VERSION( 1, 0, 0 ),
        .pEngineName        = "No Engine",
        .engineVersion      = VK_MAKE_VERSION( 1, 0, 0 ),
        .apiVersion         = vk::ApiVersion14              //Vulkan 1.4
    };

    // Get the required layers
    std::vector<char const*> requiredLayers;
    if (enableValidationLayers)
    {
        requiredLayers.assign(validationLayers.begin(), validationLayers.end());
    }

    // Check if the required layers are supported by the Vulkan implementation.
    auto layerProperties = context_.enumerateInstanceLayerProperties();

    /*auto unsupportedLayerIt = std::ranges::find_if(requiredLayers,
	                                               [&layerProperties](auto const &requiredLayer) 
                                                   {
		                                               return std::ranges::none_of(layerProperties,
                                                            [requiredLayer](auto const &layerProperty) 
                                                            { 
                                                                return strcmp(layerProperty.layerName, requiredLayer) == 0; 
                                                            });
	                                               });
    if (unsupportedLayerIt != requiredLayers.end())
    {
        throw std::runtime_error("Required layer not supported: " + std::string(*unsupportedLayerIt));
    }*/

    auto unsupportedLayers = requiredLayers | std::views::filter
    ([&layerProperties](const char* requiredLayer)
        {
		    return std::ranges::none_of(layerProperties,
                [requiredLayer](auto const &layerProperty) 
                { 
                    //return strcmp(layerProperty.layerName, requiredLayer) == 0; 
                    return (std::string_view(layerProperty.layerName) == requiredLayer);
                });
        }
    );

    if(!std::ranges::empty(unsupportedLayers))
    {
        std::string errorText = "Required layers are not supported:\n";
        for(auto const& unsupportedLayer : unsupportedLayers)
        {
            errorText += std::string(unsupportedLayer) + "\n";
        }

        throw std::runtime_error(errorText);
    }

    auto requiredExtensions = getRequiredInstanceExtensions();

    auto extensionProperties = context_.enumerateInstanceExtensionProperties();

    auto unsupportedExtensions = requiredExtensions | std::views::filter([&extensionProperties](auto requiredExtension)
        {
            return std::ranges::none_of(extensionProperties,
            [requiredExtension](auto const& extensionProperty)
                {
                    return (std::string_view(extensionProperty.extensionName) == requiredExtension);
                }
            );
        }
    );

    if(!std::ranges::empty(unsupportedExtensions))
    {
        std::string errorText = "Required extensions are not supported:\n";
        for(auto const& unsupportedExtension : unsupportedExtensions)
        {
            errorText += std::string(unsupportedExtension) + "\n";
        }

        throw std::runtime_error(errorText);
    }

    vk::InstanceCreateInfo createInfo
    {
        .pApplicationInfo        = &appInfo,
        .enabledLayerCount       = static_cast<uint32_t>(requiredLayers.size()),
        .ppEnabledLayerNames     = requiredLayers.data(),
        .enabledExtensionCount   = static_cast<uint32_t>(requiredExtensions.size()),
        .ppEnabledExtensionNames = requiredExtensions.data()
    };

    instance_ = vk::raii::Instance(context_, createInfo);
}

std::vector<const char*> VulkanContext::getRequiredInstanceExtensions()
{

    const char* errDescription = nullptr;
    if (glfwGetError(&errDescription) == GLFW_NOT_INITIALIZED) 
    {
        throw std::runtime_error("VulkanContext called before glfwInit()!");
    }

    if(!glfwVulkanSupported()) return {};

    uint32_t glfwExtensionCount = 0;
    auto glfwExtensions = glfwGetRequiredInstanceExtensions(&glfwExtensionCount);

    if(glfwExtensions == nullptr || glfwExtensionCount == 0) return {};

    auto extensions = std::vector<const char*>(glfwExtensions, glfwExtensions + glfwExtensionCount);
    
    if (enableValidationLayers)
    {
        extensions.push_back(vk::EXTDebugUtilsExtensionName);
    }
    return extensions;
}

VKAPI_ATTR vk::Bool32 VKAPI_CALL VulkanContext::debugCallback(vk::DebugUtilsMessageSeverityFlagBitsEXT       severity,
                                                  vk::DebugUtilsMessageTypeFlagsEXT              type,
                                                  const vk::DebugUtilsMessengerCallbackDataEXT * pCallbackData,
                                                  void *                                         pUserData)
{
    if (severity == vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning ||
        severity == vk::DebugUtilsMessageSeverityFlagBitsEXT::eError) 
    {
        std::cerr << "validation layer: type " << to_string(type) << " msg: " << pCallbackData->pMessage << std::endl;
    }

    return vk::False;
}   

void VulkanContext::setupDebugMessenger()
{
    if (!enableValidationLayers) return;
    
    vk::DebugUtilsMessageSeverityFlagsEXT severityFlags(vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning |
                                                    vk::DebugUtilsMessageSeverityFlagBitsEXT::eError);

    vk::DebugUtilsMessageTypeFlagsEXT     messageTypeFlags(
        vk::DebugUtilsMessageTypeFlagBitsEXT::eGeneral | vk::DebugUtilsMessageTypeFlagBitsEXT::ePerformance | vk::DebugUtilsMessageTypeFlagBitsEXT::eValidation);
    
    vk::DebugUtilsMessengerCreateInfoEXT debugUtilsMessengerCreateInfoEXT{.messageSeverity = severityFlags,
                                                                  .messageType     = messageTypeFlags,
                                                                          .pfnUserCallback = &debugCallback};

    debugMessenger_ = instance_.createDebugUtilsMessengerEXT( debugUtilsMessengerCreateInfoEXT );
}

void VulkanContext::createSurface()
{
    VkSurfaceKHR       _surface;
    if (glfwCreateWindowSurface(*instance_, window_, nullptr, &_surface) != 0) {
        throw std::runtime_error("failed to create window surface!");
    }
    surface_ = vk::raii::SurfaceKHR(instance_, _surface);
}

bool VulkanContext::isDeviceSuitable( vk::raii::PhysicalDevice const & physicalDevice )
{
    bool supportsVulkan1_3 = physicalDevice.getProperties().apiVersion >= VK_API_VERSION_1_3;

    auto queueFamilies = physicalDevice.getQueueFamilyProperties();
    uint32_t qfpIndex = 0;
    bool supportsGraphicsAndPresent = std::ranges::any_of(queueFamilies,
        [this, &physicalDevice, &qfpIndex](auto const &qfp) {
            bool const suitable = (qfp.queueFlags & vk::QueueFlagBits::eGraphics) && 
                                  physicalDevice.getSurfaceSupportKHR(qfpIndex, *surface_);
            qfpIndex++;
            return suitable;
        }
    );

    auto availableDeviceExtensions = physicalDevice.enumerateDeviceExtensionProperties();
    bool supportsAllRequiredExtensions = std::ranges::all_of(requiredDeviceExtensions_,
        [&availableDeviceExtensions](auto const &requiredExtension) 
        {
            return std::ranges::any_of(availableDeviceExtensions,
                [requiredExtension](auto const &availableDeviceExtension) 
                { 
                   return std::string_view(availableDeviceExtension.extensionName) == requiredExtension; 
                });
        });

    auto featureChain = physicalDevice.template getFeatures2<
        vk::PhysicalDeviceFeatures2,
        vk::PhysicalDeviceVulkan11Features,
        vk::PhysicalDeviceVulkan13Features,
        vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT,
        vk::PhysicalDeviceBufferDeviceAddressFeatures,
        vk::PhysicalDeviceAccelerationStructureFeaturesKHR,
        vk::PhysicalDeviceRayQueryFeaturesKHR,
        vk::PhysicalDeviceComputeShaderDerivativesFeaturesKHR
    >();


    bool supportsRequiredFeatures = featureChain.template get<vk::PhysicalDeviceVulkan11Features>().shaderDrawParameters &&
                                  featureChain.template get<vk::PhysicalDeviceVulkan13Features>().dynamicRendering &&
                                  featureChain.template get<vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT>().extendedDynamicState &&
                                  featureChain.template get<vk::PhysicalDeviceVulkan13Features>().synchronization2 &&
                                  featureChain.template get<vk::PhysicalDeviceComputeShaderDerivativesFeaturesKHR>().computeDerivativeGroupQuads;

    auto const& addressFeatures  = featureChain.template get<vk::PhysicalDeviceBufferDeviceAddressFeatures>();
    auto const& asFeatures       = featureChain.template get<vk::PhysicalDeviceAccelerationStructureFeaturesKHR>();
    auto const& rayQueryFeatures = featureChain.template get<vk::PhysicalDeviceRayQueryFeaturesKHR>();

    bool supportsRayTracing = addressFeatures.bufferDeviceAddress &&
                              asFeatures.accelerationStructure &&
                              rayQueryFeatures.rayQuery;


    return supportsVulkan1_3 && 
           supportsGraphicsAndPresent && 
           supportsAllRequiredExtensions && 
           supportsRequiredFeatures && 
           supportsRayTracing;
}

void VulkanContext::pickPhysicalDevice()
{
    std::vector<vk::raii::PhysicalDevice> physicalDevices = instance_.enumeratePhysicalDevices();
    auto const devIter = std::ranges::find_if( physicalDevices, [&]( auto const & physicalDevice ) { return isDeviceSuitable( physicalDevice ); } );
    if ( devIter == physicalDevices.end() )
    {
        throw std::runtime_error( "failed to find a suitable GPU!" );
    }
    physicalDevice_ = *devIter;
}

void VulkanContext::createLogicalDevice() 
{
    std::vector<vk::QueueFamilyProperties> queueFamilyProperties = physicalDevice_.getQueueFamilyProperties();

    for (uint32_t qfpIndex = 0; qfpIndex < queueFamilyProperties.size(); qfpIndex++)
    {
        if ((queueFamilyProperties[qfpIndex].queueFlags & vk::QueueFlagBits::eGraphics) && (queueFamilyProperties[qfpIndex].queueFlags & vk::QueueFlagBits::eCompute) &&
            physicalDevice_.getSurfaceSupportKHR(qfpIndex, *surface_))
        {
            // found a queue family that supports both graphics and present
            queueIndex_ = qfpIndex;
            break;
        }
    }
        
    if (queueIndex_ == ~0)
    {
        throw std::runtime_error("Could not find a queue for graphics and present -> terminating");    
    }

    float queuePriority = 0.5f;
    vk::DeviceQueueCreateInfo deviceQueueCreateInfo
    {
        .queueFamilyIndex = queueIndex_, 
        .queueCount = 1, 
        .pQueuePriorities = &queuePriority
    };

    // Create a chain of feature structures
    vk::StructureChain<
        vk::PhysicalDeviceFeatures2,
        vk::PhysicalDeviceVulkan11Features,
        vk::PhysicalDeviceVulkan12Features,
        vk::PhysicalDeviceVulkan13Features,
        vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT,
        vk::PhysicalDeviceAccelerationStructureFeaturesKHR,
        vk::PhysicalDeviceRayQueryFeaturesKHR,
        vk::PhysicalDeviceComputeShaderDerivativesFeaturesKHR   
    >featureChain = 
    {
        {.features = {
                        .samplerAnisotropy = true,
                        .shaderInt64 = true,
                    }},                                   // vk::PhysicalDeviceFeatures2 (empty for now)
        {.shaderDrawParameters = true},        // Enable shader draw parameters from Vulkan 1.1
        {
            .shaderSampledImageArrayNonUniformIndexing = true,
            .descriptorBindingSampledImageUpdateAfterBind = true,
            .descriptorBindingPartiallyBound = true,
            .descriptorBindingVariableDescriptorCount = true,
            .runtimeDescriptorArray = true, 
            .scalarBlockLayout = true, 
            .bufferDeviceAddress = true
        },
        {.synchronization2 = true, .dynamicRendering = true},            // Enable dynamic rendering from Vulkan 1.3
        {.extendedDynamicState = true},         // Enable extended dynamic state from the extension
        {.accelerationStructure = true},
        {.rayQuery = true},
        {.computeDerivativeGroupQuads = true}
    };

    vk::DeviceCreateInfo deviceCreateInfo
    {
        .pNext = &featureChain.get<vk::PhysicalDeviceFeatures2>(),
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &deviceQueueCreateInfo,
        .enabledExtensionCount = static_cast<uint32_t>(requiredDeviceExtensions_.size()),
        .ppEnabledExtensionNames = requiredDeviceExtensions_.data()
    };

    logicalDevice_ = vk::raii::Device(physicalDevice_, deviceCreateInfo);
    graphicsAndComputeQueue_ = vk::raii::Queue(logicalDevice_, queueIndex_, 0);
}

void VulkanContext::createSwapChain()
{
    auto surfaceCapabilities = physicalDevice_.getSurfaceCapabilitiesKHR( *surface_ );

    std::vector<vk::SurfaceFormatKHR> availableFormats = physicalDevice_.getSurfaceFormatsKHR( *surface_ );

    std::vector<vk::PresentModeKHR> availablePresentModes = physicalDevice_.getSurfacePresentModesKHR( *surface_ );

    uint32_t minImageCount = chooseSwapMinImageCount(surfaceCapabilities);

    swapChainSurfaceFormat_ = chooseSwapSurfaceFormat(availableFormats);

    swapPresentMode_ = chooseSwapPresentMode(availablePresentModes);

    swapChainExtent_ = chooseSwapExtent(surfaceCapabilities);

    vk::SwapchainCreateInfoKHR swapChainCreateInfo
    {                                       
        .surface          = *surface_,
        .minImageCount    = minImageCount,
        .imageFormat      = swapChainSurfaceFormat_.format,
        .imageColorSpace  = swapChainSurfaceFormat_.colorSpace,
        .imageExtent      = swapChainExtent_,
        .imageArrayLayers = 1,
        .imageUsage       = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eStorage,
        .imageSharingMode = vk::SharingMode::eExclusive,
        .preTransform     = surfaceCapabilities.currentTransform,
        .compositeAlpha   = vk::CompositeAlphaFlagBitsKHR::eOpaque,
        .presentMode      = swapPresentMode_,
        .clipped          = true
    };

    swapChain_       = vk::raii::SwapchainKHR( logicalDevice_, swapChainCreateInfo );
    swapChainImages_ = swapChain_.getImages();
}

uint32_t VulkanContext::chooseSwapMinImageCount(vk::SurfaceCapabilitiesKHR const &surfaceCapabilities)
{
    auto minImageCount = std::max(3u, surfaceCapabilities.minImageCount);
    if ((0 < surfaceCapabilities.maxImageCount) && (surfaceCapabilities.maxImageCount < minImageCount))
    {
        minImageCount = surfaceCapabilities.maxImageCount;
    }
    return minImageCount;
}

vk::SurfaceFormatKHR VulkanContext::chooseSwapSurfaceFormat(const std::vector<vk::SurfaceFormatKHR>& availableFormats) 
{
    const auto formatIt = std::ranges::find_if(
            availableFormats,
            [](const auto &format) { return format.format == vk::Format::eB8G8R8A8Unorm && format.colorSpace == vk::ColorSpaceKHR::eSrgbNonlinear; });
    return formatIt != availableFormats.end() ? *formatIt : availableFormats[0];
}

vk::PresentModeKHR VulkanContext::chooseSwapPresentMode(std::vector<vk::PresentModeKHR> const &availablePresentModes)
{
    assert(std::ranges::any_of(availablePresentModes, [](auto presentMode) { return presentMode == vk::PresentModeKHR::eFifo; }));
    return std::ranges::any_of(availablePresentModes,
                               [](const vk::PresentModeKHR value) { return vk::PresentModeKHR::eMailbox == value; }) ?
                vk::PresentModeKHR::eMailbox :
                vk::PresentModeKHR::eFifo;
}

vk::Extent2D VulkanContext::chooseSwapExtent(vk::SurfaceCapabilitiesKHR const &capabilities)
{
    // currentExtent is only set to the special "undefined" value described above
    // when the window manager lets us choose the extent ourselves; any other value
    // means the surface already dictates a fixed extent that we must use as-is.
    if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max())
    {
        return capabilities.currentExtent;
    }
    int width, height;
    glfwGetFramebufferSize(window_, &width, &height);

    return 
    {
        std::clamp<uint32_t>(width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width),
        std::clamp<uint32_t>(height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height)
    };
}

void VulkanContext::createPresentImageViews()
{
    assert(swapChainImageViews_.empty());

    vk::ImageViewCreateInfo imageViewCreateInfo
    { 
        .viewType         = vk::ImageViewType::e2D,
        .format           = swapChainSurfaceFormat_.format,
        .subresourceRange = {.aspectMask = vk::ImageAspectFlagBits::eColor, .levelCount = 1, .layerCount = 1}
    };
    for (auto &image : swapChainImages_)
    {
        imageViewCreateInfo.image = image;
        swapChainImageViews_.emplace_back( logicalDevice_, imageViewCreateInfo );
    }
}

void VulkanContext::createStorageImageViews()
{
    assert(storageImageViews_.empty());

    vk::ImageViewCreateInfo storageViewCreateInfo
    { 
        .viewType         = vk::ImageViewType::e2D,
        .format           = swapChainSurfaceFormat_.format,
        .subresourceRange = 
        {
            .aspectMask     = vk::ImageAspectFlagBits::eColor,
            .baseMipLevel   = 0,
            .levelCount     = 1,
            .baseArrayLayer = 0,
            .layerCount     = 1
        }
    };
    for (auto &image : swapChainImages_)
    {
        storageViewCreateInfo.image = image;
        storageImageViews_.emplace_back( logicalDevice_, storageViewCreateInfo );
    }
}

/*void VulkanContext::createGraphicsPipeline() 
{
    auto shaderModule = createShaderModule(readFile("shader.spv"));

    vk::PipelineShaderStageCreateInfo vertShaderStageInfo
    {
        .stage = vk::ShaderStageFlagBits::eVertex, 
        .module = shaderModule,  
        .pName = "vertMain" 
    };

        //pSpecializationInfo, which we won’t be using here, but is worth discussing. 
        //It allows you to specify values for shader constants. 
        //You can use a single shader module where its behavior can be configured in pipeline creation by specifying different values for the constants used in it. 
        //This is more efficient than configuring the shader using variables at render time, because the compiler can do optimizations like eliminating if statements that depend on these values.

    vk::PipelineShaderStageCreateInfo fragShaderStageInfo
    { 
        .stage = vk::ShaderStageFlagBits::eFragment, 
        .module = shaderModule,  
        .pName = "fragMain" 
    };

    vk::PipelineShaderStageCreateInfo shaderStages[] = 
    {
        vertShaderStageInfo, 
        fragShaderStageInfo
    };

    std::vector<vk::DynamicState> dynamicStates = 
    {
        vk::DynamicState::eViewport, 
        vk::DynamicState::eScissor
    };

    vk::PipelineDynamicStateCreateInfo dynamicState
    {
        .dynamicStateCount = static_cast<uint32_t>(dynamicStates.size()), 
        .pDynamicStates = dynamicStates.data()
    };

    vk::PipelineVertexInputStateCreateInfo vertexInputInfo;

    vk::PipelineInputAssemblyStateCreateInfo inputAssembly
    {
        .topology = vk::PrimitiveTopology::eTriangleList
    };

    vk::Viewport viewport
    {
        0.0f, 
        0.0f, 
        static_cast<float>(swapChainExtent_.width), 
        static_cast<float>(swapChainExtent_.height), 
        0.0f, 
        1.0f
    };

    vk::Rect2D scissor
    {
        vk::Offset2D{ 0, 0 }, 
        swapChainExtent_
    };

    vk::PipelineViewportStateCreateInfo viewportState
    {
        .viewportCount = 1,
        .pViewports = &viewport, 
        .scissorCount = 1,
        .pScissors = &scissor
    };

    vk::PipelineRasterizationStateCreateInfo rasterizer
    {
        .depthClampEnable        = vk::False,
        .rasterizerDiscardEnable = vk::False,
        .polygonMode             = vk::PolygonMode::eFill,
        .cullMode                = vk::CullModeFlagBits::eBack,
        .frontFace               = vk::FrontFace::eClockwise,
        .depthBiasEnable         = vk::False,
        .lineWidth               = 1.0f
    };

    vk::PipelineMultisampleStateCreateInfo multisampling
    {
        .rasterizationSamples = vk::SampleCountFlagBits::e1,
        .sampleShadingEnable = vk::False
    };

    vk::PipelineColorBlendAttachmentState colorBlendAttachment
    {
        .blendEnable    = vk::False,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA
    };

    vk::PipelineColorBlendStateCreateInfo colorBlending
    { 
        .logicOpEnable = vk::False, 
        .logicOp = vk::LogicOp::eCopy, 
        .attachmentCount = 1, 
        .pAttachments = &colorBlendAttachment
    };

    vk::PipelineLayoutCreateInfo pipelineLayoutInfo
    {
        .setLayoutCount = 0, 
        .pushConstantRangeCount = 0
    };

    graphicsPipelineLayout_ = vk::raii::PipelineLayout(logicalDevice_, pipelineLayoutInfo);

    vk::PipelineRenderingCreateInfo pipelineRenderingCreateInfo
    {
        .colorAttachmentCount = 1,
        .pColorAttachmentFormats = &swapChainSurfaceFormat_.format
    };

    vk::StructureChain<vk::GraphicsPipelineCreateInfo, vk::PipelineRenderingCreateInfo> pipelineCreateInfoChain = 
    {
        {
            .stageCount          = 2,
            .pStages             = shaderStages,
            .pVertexInputState   = &vertexInputInfo,
            .pInputAssemblyState = &inputAssembly,
            .pViewportState      = &viewportState,
            .pRasterizationState = &rasterizer,
            .pMultisampleState   = &multisampling,
            .pColorBlendState    = &colorBlending,
            .pDynamicState       = &dynamicState,
            .layout              = graphicsPipelineLayout_,
            .renderPass          = nullptr
        },
        {
            .colorAttachmentCount = 1, .pColorAttachmentFormats = &swapChainSurfaceFormat_.format
        }
    };

    graphicsPipeline_ = vk::raii::Pipeline
    (
        logicalDevice_,
        nullptr, 
        pipelineCreateInfoChain.get<vk::GraphicsPipelineCreateInfo>()
    );
}*/

void VulkanContext::createPathTracingPipeline()
{
    vk::raii::ShaderModule shaderModule = createShaderModule(readFile(std::string(SHADERS_PATH) + "path_tracing_main.spv")); 

    vk::PipelineShaderStageCreateInfo computeShaderStageInfo
    {
        .stage = vk::ShaderStageFlagBits::eCompute, 
        .module = shaderModule,  
        .pName = "main" 
    };

    std::vector<vk::DescriptorSetLayoutBinding> staticBindings;
    staticBindings.reserve(14);
    
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 0,
        .descriptorType     = vk::DescriptorType::eAccelerationStructureKHR,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 1,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 2,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });   staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 3,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 4,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });   
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 5,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });   
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 6,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });   
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 7,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });  
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 8,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 9,
        .descriptorType     = vk::DescriptorType::eStorageBuffer,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 10,
        .descriptorType     = vk::DescriptorType::eStorageBuffer,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 11,
        .descriptorType     = vk::DescriptorType::eStorageBuffer,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });
    
    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 12,
        .descriptorType     = vk::DescriptorType::eSampler,
        .descriptorCount    = 64,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });

    staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 13,
        .descriptorType     = vk::DescriptorType::eSampledImage,
        .descriptorCount    = 1024,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });   

    std::vector<vk::DescriptorSetLayoutBinding> dynamicBindings;

    dynamicBindings.reserve(1);

    dynamicBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 0,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });

    std::vector<vk::DescriptorBindingFlags> staticBindingFlags = 
    {
        {}, // binding 0 (TLAS)
        {}, // binding 1
        {}, // binding 2
        {}, // binding 3
        {}, // binding 4
        {}, // binding 5
        {}, // binding 6
        {}, // binding 7
        {}, // binding 8
        {}, // binding 9
        {}, // binding 10
        {},
        vk::DescriptorBindingFlagBits::ePartiallyBound, // binding 12 (Samplers)
        vk::DescriptorBindingFlagBits::ePartiallyBound | vk::DescriptorBindingFlagBits::eVariableDescriptorCount, // binding 13 (Images)
    };

    vk::DescriptorSetLayoutBindingFlagsCreateInfo staticBindingFlagsInfo
    {
        .bindingCount = static_cast<uint32_t>(staticBindingFlags.size()),
        .pBindingFlags = staticBindingFlags.data()
    };

    vk::DescriptorSetLayoutCreateInfo staticLayoutInfo
    {
        .pNext        = &staticBindingFlagsInfo,
        .bindingCount = static_cast<uint32_t>(staticBindings.size()),
        .pBindings    = staticBindings.data()
    };

    vk::DescriptorSetLayoutCreateInfo dynamicLayoutInfo
    {
        .bindingCount = static_cast<uint32_t>(dynamicBindings.size()),
        .pBindings    = dynamicBindings.data()
    };

    pathTracingDescriptorSetLayoutsRAII_.clear(); 
    pathTracingDescriptorSetLayoutsRAII_.reserve(2);

    pathTracingDescriptorSetLayoutsRAII_.emplace_back(vk::raii::DescriptorSetLayout(logicalDevice_, staticLayoutInfo));
    pathTracingDescriptorSetLayoutsRAII_.emplace_back(vk::raii::DescriptorSetLayout(logicalDevice_, dynamicLayoutInfo));

    pathTracingDescriptorSetLayouts_.clear();
    pathTracingDescriptorSetLayouts_.reserve(pathTracingDescriptorSetLayoutsRAII_.size());

    for (auto const& layoutRAII : pathTracingDescriptorSetLayoutsRAII_)
    {
        pathTracingDescriptorSetLayouts_.push_back(*layoutRAII);
    }

    vk::PushConstantRange pushConstantsRange
    {
        .stageFlags = vk::ShaderStageFlagBits::eCompute,
        .offset     = 0,
        .size       = sizeof(PushData) 
    };

    vk::PipelineLayoutCreateInfo pathTracingPipelineLayoutInfo
    {
        .setLayoutCount         = 2,
        .pSetLayouts            = pathTracingDescriptorSetLayouts_.data(), 
        .pushConstantRangeCount = 1,
        .pPushConstantRanges    = &pushConstantsRange
    };

    pathTracingPipelineLayout_ = vk::raii::PipelineLayout(logicalDevice_, pathTracingPipelineLayoutInfo); 

    vk::ComputePipelineCreateInfo computePipelineCreateInfo = 
    {
        .flags               = {},
        .stage               = computeShaderStageInfo,
        .layout              = *pathTracingPipelineLayout_,
    };

    pathTracingPipeline_ = vk::raii::Pipeline
    (
        logicalDevice_,
        nullptr, 
        computePipelineCreateInfo
    );
}

void VulkanContext::createPostprocessingPipeline()
{
    vk::raii::ShaderModule shaderModule = createShaderModule(readFile(std::string(SHADERS_PATH) + "path_tracing_postprocessing.spv")); 

    vk::PipelineShaderStageCreateInfo computeShaderStageInfo
    {
        .stage = vk::ShaderStageFlagBits::eCompute, 
        .module = shaderModule,  
        .pName = "main" 
    };

    std::vector<vk::DescriptorSetLayoutBinding> staticBindings;

    uint32_t staticBindingsQuantity = 10;

    staticBindings.reserve(staticBindingsQuantity);

    for (uint32_t i = 0; i < staticBindingsQuantity; ++i)
    {
        staticBindings.emplace_back(vk::DescriptorSetLayoutBinding{
            .binding            = i,
            .descriptorType     = vk::DescriptorType::eStorageImage,
            .descriptorCount    = 1,
            .stageFlags         = vk::ShaderStageFlagBits::eCompute
        });
    }    

    std::vector<vk::DescriptorSetLayoutBinding> dynamicBindings;
    dynamicBindings.emplace_back(vk::DescriptorSetLayoutBinding{
        .binding            = 0,
        .descriptorType     = vk::DescriptorType::eStorageImage,
        .descriptorCount    = 1,
        .stageFlags         = vk::ShaderStageFlagBits::eCompute
    });

    std::vector<vk::DescriptorBindingFlags> staticBindingFlags(staticBindingsQuantity, vk::DescriptorBindingFlags{});

    vk::DescriptorSetLayoutBindingFlagsCreateInfo staticBindingFlagsInfo
    {
        .bindingCount = static_cast<uint32_t>(staticBindingFlags.size()),
        .pBindingFlags = staticBindingFlags.data()
    };

    vk::DescriptorSetLayoutCreateInfo staticLayoutInfo
    {
        .pNext        = &staticBindingFlagsInfo,
        .bindingCount = static_cast<uint32_t>(staticBindings.size()),
        .pBindings    = staticBindings.data()
    };

    vk::DescriptorSetLayoutCreateInfo dynamicLayoutInfo
    {
        .bindingCount = static_cast<uint32_t>(dynamicBindings.size()),
        .pBindings    = dynamicBindings.data()
    };

    postprocessingDescriptorSetLayoutsRAII_.clear(); 
    postprocessingDescriptorSetLayoutsRAII_.reserve(2);

    postprocessingDescriptorSetLayoutsRAII_.emplace_back(vk::raii::DescriptorSetLayout(logicalDevice_, staticLayoutInfo));
    postprocessingDescriptorSetLayoutsRAII_.emplace_back(vk::raii::DescriptorSetLayout(logicalDevice_, dynamicLayoutInfo));

    postprocessingDescriptorSetLayouts_.clear();
    postprocessingDescriptorSetLayouts_.reserve(postprocessingDescriptorSetLayoutsRAII_.size());

    for (auto const& layoutRAII : postprocessingDescriptorSetLayoutsRAII_)
    {
        postprocessingDescriptorSetLayouts_.push_back(*layoutRAII);
    }

    vk::PushConstantRange pushConstantsRange
    {
        .stageFlags = vk::ShaderStageFlagBits::eCompute,
        .offset     = 0,
        .size       = sizeof(PostProcessPushData) 
    };

    vk::PipelineLayoutCreateInfo postprocessingPipelineLayoutInfo
    {
        .setLayoutCount         = 2,
        .pSetLayouts            = postprocessingDescriptorSetLayouts_.data(), 
        .pushConstantRangeCount = 1,
        .pPushConstantRanges    = &pushConstantsRange
    };

    postprocessingPipelineLayout_ = vk::raii::PipelineLayout(logicalDevice_, postprocessingPipelineLayoutInfo); 

    vk::ComputePipelineCreateInfo postprocessingPipelineCreateInfo = 
    {
        .flags               = {},
        .stage               = computeShaderStageInfo,
        .layout              = *postprocessingPipelineLayout_,
    };

    postprocessingPipeline_ = vk::raii::Pipeline
    (
        logicalDevice_,
        nullptr, 
        postprocessingPipelineCreateInfo
    );
}

[[nodiscard]] vk::raii::ShaderModule VulkanContext::createShaderModule(const std::vector<char>& code) const
{
    vk::ShaderModuleCreateInfo createInfo
    {
        .codeSize = code.size() * sizeof(char), 
        .pCode = reinterpret_cast<const uint32_t*>(code.data())
    };

    vk::raii::ShaderModule shaderModule{ logicalDevice_, createInfo };

    return shaderModule;
}

void VulkanContext::createPathTracingDescriptorSets()
{
    uint32_t maxBindlessTextures = 1024;
    uint32_t maxBindlessSamplers = 64;
    uint32_t currentTextureCount = static_cast<uint32_t>(imageViews_.size());
    uint32_t currentSamplerCount = static_cast<uint32_t>(samplers_.size());
    if (currentTextureCount == 0) currentTextureCount = maxBindlessTextures;
    if (currentSamplerCount == 0) currentSamplerCount = maxBindlessSamplers;

    std::vector<vk::DescriptorPoolSize> poolSizes;

    poolSizes.emplace_back(vk::DescriptorPoolSize{
        .type            = vk::DescriptorType::eStorageImage,
        .descriptorCount = 24 // 8 (PT static) + 8 (PP static) + 3 (PT swapchain) + 3 (PP swapchain) = 22
    });

    poolSizes.emplace_back(vk::DescriptorPoolSize{
        .type            = vk::DescriptorType::eStorageBuffer,
        .descriptorCount = 3
    });

    poolSizes.emplace_back(vk::DescriptorPoolSize{
        .type            = vk::DescriptorType::eAccelerationStructureKHR,
        .descriptorCount = 1
    });

    poolSizes.emplace_back(vk::DescriptorPoolSize{
        .type            = vk::DescriptorType::eSampledImage,
        .descriptorCount = maxBindlessTextures
    });

    poolSizes.emplace_back(vk::DescriptorPoolSize{
        .type            = vk::DescriptorType::eSampler, 
        .descriptorCount = maxBindlessSamplers
    });

    vk::DescriptorPoolCreateInfo poolInfo{
        .flags         = vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,
        .maxSets       = 8, // 4 path tracing, 4 postprocessing
        .poolSizeCount = static_cast<uint32_t>(poolSizes.size()),
        .pPoolSizes    = poolSizes.data()
    };
    descriptorPool_ = vk::raii::DescriptorPool(logicalDevice_, poolInfo);

    uint32_t variableCounts[] = { currentTextureCount }; 
    vk::DescriptorSetVariableDescriptorCountAllocateInfo variableCountAllocInfo{
        .descriptorSetCount = 1,
        .pDescriptorCounts  = variableCounts
    };

    std::vector<vk::DescriptorSetLayout> pathTracingStaticLayouts(1, *pathTracingDescriptorSetLayoutsRAII_[0]);
    vk::DescriptorSetAllocateInfo pathTracingAllocInfoStatic{
        .pNext              = &variableCountAllocInfo,
        .descriptorPool     = *descriptorPool_,
        .descriptorSetCount = 1,
        .pSetLayouts        = pathTracingStaticLayouts.data()
    };

    std::vector<vk::DescriptorSetLayout> pathTracingDynamicLayouts(3, *pathTracingDescriptorSetLayoutsRAII_[1]);
    vk::DescriptorSetAllocateInfo pathTracingAllocInfoDynamic{
        .descriptorPool     = *descriptorPool_,
        .descriptorSetCount = 3,
        .pSetLayouts        = pathTracingDynamicLayouts.data()
    };

    std::vector<vk::DescriptorSetLayout> postprocessingStaticLayouts(1, *postprocessingDescriptorSetLayoutsRAII_[0]);
    vk::DescriptorSetAllocateInfo postprocessingAllocInfoStatic{
        .pNext              = nullptr,
        .descriptorPool     = *descriptorPool_,
        .descriptorSetCount = 1,
        .pSetLayouts        = postprocessingStaticLayouts.data()
    };

    std::vector<vk::DescriptorSetLayout> postprocessingDynamicLayouts(3, *postprocessingDescriptorSetLayoutsRAII_[1]);
    vk::DescriptorSetAllocateInfo postprocessingAllocInfoDynamic{
        .pNext              = nullptr,
        .descriptorPool     = *descriptorPool_,
        .descriptorSetCount = 3,
        .pSetLayouts        = postprocessingDynamicLayouts.data()
    };

    pathTracingDescriptorSets_.emplace_back(vk::raii::DescriptorSets(logicalDevice_, pathTracingAllocInfoStatic));
    pathTracingDescriptorSets_.emplace_back(vk::raii::DescriptorSets(logicalDevice_, pathTracingAllocInfoDynamic));
    postprocessingDescriptorSets_.emplace_back(vk::raii::DescriptorSets(logicalDevice_, postprocessingAllocInfoStatic));
    postprocessingDescriptorSets_.emplace_back(vk::raii::DescriptorSets(logicalDevice_, postprocessingAllocInfoDynamic));

    std::vector<vk::WriteDescriptorSet> writes;

    // 1. TLAS (PT binding 0)
    vk::WriteDescriptorSetAccelerationStructureKHR asInfo{
        .accelerationStructureCount = 1,
        .pAccelerationStructures    = &*tlasHandle_
    };
    writes.emplace_back(vk::WriteDescriptorSet{
        .pNext           = &asInfo,
        .dstSet          = *pathTracingDescriptorSets_[0][0],
        .dstBinding      = 0,
        .dstArrayElement = 0,
        .descriptorCount = 1,
        .descriptorType  = vk::DescriptorType::eAccelerationStructureKHR
    });

    std::array<vk::ImageView, 10> outputViews = {
        *outAccumulation_.view,
        *outDiffuseRadianceHitT_.view,
        *outSpecularRadianceHitT_.view,
        *outBeautyColor_.view,
        *outAlbedo_.view,
        *outNormalRoughness_.view,
        *outViewZ_.view,
        *outMotionVectors_.view,
        *outDenoisedDiffuse_.view,
        *outDenoisedSpecular_.view
    };

    std::vector<vk::DescriptorImageInfo> outputImageInfos;
    outputImageInfos.reserve(10);

    for (uint32_t i = 0; i < 10; ++i)
    {
        outputImageInfos.emplace_back(vk::DescriptorImageInfo{
            .sampler     = nullptr,
            .imageView   = outputViews[i],
            .imageLayout = vk::ImageLayout::eGeneral
        });

        if (i < 8)
        {
            writes.emplace_back(vk::WriteDescriptorSet{
                .dstSet          = *pathTracingDescriptorSets_[0][0],
                .dstBinding      = i + 1,
                .dstArrayElement = 0,
                .descriptorCount = 1,
                .descriptorType  = vk::DescriptorType::eStorageImage,
                .pImageInfo      = &outputImageInfos.back()
            });
        }

        writes.emplace_back(vk::WriteDescriptorSet{
            .dstSet          = *postprocessingDescriptorSets_[0][0],
            .dstBinding      = i,
            .dstArrayElement = 0,
            .descriptorCount = 1,
            .descriptorType  = vk::DescriptorType::eStorageImage,
            .pImageInfo      = &outputImageInfos.back()
        });
    }

    vk::DescriptorBufferInfo meshPassportsBufferInfo{ .buffer = *meshPassportsBuffer_, .offset = 0, .range = VK_WHOLE_SIZE };
    writes.emplace_back(vk::WriteDescriptorSet{
        .dstSet = *pathTracingDescriptorSets_[0][0], .dstBinding = 9, .descriptorCount = 1,
        .descriptorType = vk::DescriptorType::eStorageBuffer, .pBufferInfo = &meshPassportsBufferInfo
    });

    vk::DescriptorBufferInfo materialIDsBufferInfo{ .buffer = *mtlIDsBuffer_, .offset = 0, .range = VK_WHOLE_SIZE };
    writes.emplace_back(vk::WriteDescriptorSet{
        .dstSet = *pathTracingDescriptorSets_[0][0], .dstBinding = 10, .descriptorCount = 1,
        .descriptorType = vk::DescriptorType::eStorageBuffer, .pBufferInfo = &materialIDsBufferInfo
    });

    vk::DescriptorBufferInfo materialsBufferInfo{ .buffer = *mtlsBuffer_, .offset = 0, .range = VK_WHOLE_SIZE };
    writes.emplace_back(vk::WriteDescriptorSet{
        .dstSet = *pathTracingDescriptorSets_[0][0], .dstBinding = 11, .descriptorCount = 1,
        .descriptorType = vk::DescriptorType::eStorageBuffer, .pBufferInfo = &materialsBufferInfo
    });

    std::vector<vk::DescriptorImageInfo> bindlessSamplerInfos;
    bindlessSamplerInfos.reserve(samplers_.size());
    for (const auto& sampler : samplers_) 
    {
        bindlessSamplerInfos.emplace_back(vk::DescriptorImageInfo{ .sampler = *sampler, .imageView = nullptr });
    }
    if (!bindlessSamplerInfos.empty()) 
    {
        writes.emplace_back(vk::WriteDescriptorSet{
            .dstSet = *pathTracingDescriptorSets_[0][0], .dstBinding = 12,
            .descriptorCount = static_cast<uint32_t>(bindlessSamplerInfos.size()),
            .descriptorType = vk::DescriptorType::eSampler, .pImageInfo = bindlessSamplerInfos.data()
        });
    }

    std::vector<vk::DescriptorImageInfo> bindlessImageInfos;
    bindlessImageInfos.reserve(imageViews_.size());
    for (const auto& view : imageViews_) 
    {
        bindlessImageInfos.emplace_back(vk::DescriptorImageInfo{
            .sampler = nullptr, .imageView = *view, .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal
        });
    }
    if (!bindlessImageInfos.empty()) 
    {
        writes.emplace_back(vk::WriteDescriptorSet{
            .dstSet = *pathTracingDescriptorSets_[0][0], .dstBinding = 13,
            .descriptorCount = static_cast<uint32_t>(bindlessImageInfos.size()),
            .descriptorType = vk::DescriptorType::eSampledImage, .pImageInfo = bindlessImageInfos.data()
        });
    }

    std::vector<vk::DescriptorImageInfo> swapchainImageInfos;
    swapchainImageInfos.reserve(3);
    for (uint32_t i = 0; i < 3; ++i) 
    {
        swapchainImageInfos.emplace_back(vk::DescriptorImageInfo{
            .sampler = nullptr, .imageView = *storageImageViews_[i], .imageLayout = vk::ImageLayout::eGeneral
        });

        writes.emplace_back(vk::WriteDescriptorSet{
            .dstSet = *pathTracingDescriptorSets_[1][i], .dstBinding = 0, .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eStorageImage, .pImageInfo = &swapchainImageInfos.back()
        });

        writes.emplace_back(vk::WriteDescriptorSet{
            .dstSet = *postprocessingDescriptorSets_[1][i], .dstBinding = 0, .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eStorageImage, .pImageInfo = &swapchainImageInfos.back()
        });
    }

    logicalDevice_.updateDescriptorSets(writes, nullptr);
    std::cout << "DescriptorSetsCreated!!!\n";
}

void VulkanContext::createCommandPool()
{
    vk::CommandPoolCreateInfo poolInfo
    {   
        .flags            = vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
        .queueFamilyIndex = queueIndex_
    };

    commandPool_ = vk::raii::CommandPool(logicalDevice_, poolInfo);
}

void VulkanContext::createCommandBuffers()
{
    vk::CommandBufferAllocateInfo allocInfo
    { 
        .commandPool = commandPool_, 
        .level = vk::CommandBufferLevel::ePrimary, 
        .commandBufferCount = MAX_FRAMES_IN_FLIGHT 
    };
    /*
    vk::CommandBufferLevel::ePrimary: Can be submitted to a queue for execution, but cannot be called from other command buffers.

    vk::CommandBufferLevel::eSecondary: Cannot be submitted directly, but can be called from primary command buffers.
    */

    commandBuffers_ = vk::raii::CommandBuffers(logicalDevice_, allocInfo);
    /*
    The vk::raii::CommandBuffers constructor generates a std::vector<vk::raii::CommandBuffer>, 
    but we just want a single one here, so we move it out of that vector into a singular variable.
    */
}

void VulkanContext::createSyncObjects()
{
    assert(presentCompleteSemaphores_.empty() && renderFinishedSemaphores_.empty() && inFlightFences_.empty());

	for (size_t i = 0; i < swapChainImages_.size(); i++)
	{
		renderFinishedSemaphores_.emplace_back(logicalDevice_, vk::SemaphoreCreateInfo());
	}

	for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++)
	{
		presentCompleteSemaphores_.emplace_back(logicalDevice_, vk::SemaphoreCreateInfo());
		inFlightFences_.emplace_back(logicalDevice_, vk::FenceCreateInfo{.flags = vk::FenceCreateFlagBits::eSignaled});
	}
}

void VulkanContext::allocateImages()
{
    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR32G32B32A32Sfloat, 
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outAccumulation_.image,
        outAccumulation_.memory,
        outAccumulation_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR16G16B16A16Sfloat, 
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outDiffuseRadianceHitT_.image,
        outDiffuseRadianceHitT_.memory,
        outDiffuseRadianceHitT_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR16G16B16A16Sfloat, 
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outSpecularRadianceHitT_.image,
        outSpecularRadianceHitT_.memory,
        outSpecularRadianceHitT_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR32G32B32A32Sfloat, 
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outBeautyColor_.image,
        outBeautyColor_.memory,
        outBeautyColor_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR16G16B16A16Sfloat, 
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outAlbedo_.image,
        outAlbedo_.memory,
        outAlbedo_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR16G16B16A16Sfloat, 
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outNormalRoughness_.image,
        outNormalRoughness_.memory,
        outNormalRoughness_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR32Sfloat,
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outViewZ_.image,
        outViewZ_.memory,
        outViewZ_.view);
    
    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR16G16B16A16Sfloat, 
        vk::ImageTiling::eOptimal, 
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eDeviceLocal,
        outMotionVectors_.image,
        outMotionVectors_.memory,
        outMotionVectors_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR16G16B16A16Sfloat, 
        vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
        vk::MemoryPropertyFlagBits::eDeviceLocal, 
        outDenoisedDiffuse_.image, 
        outDenoisedDiffuse_.memory, 
        outDenoisedDiffuse_.view);

    createImage(
        WIDTH, 
        HEIGHT, 
        vk::Format::eR16G16B16A16Sfloat, 
        vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
        vk::MemoryPropertyFlagBits::eDeviceLocal, 
        outDenoisedSpecular_.image, 
        outDenoisedSpecular_.memory, 
        outDenoisedSpecular_.view);


    auto cmd = beginSingleTimeCommands();

    std::vector<vk::ImageMemoryBarrier2> barriers;

    uint32_t barriersQuantity = 10;

    barriers.reserve(barriersQuantity);

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outAccumulation_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outDiffuseRadianceHitT_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outSpecularRadianceHitT_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outBeautyColor_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outAlbedo_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outNormalRoughness_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
    ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outViewZ_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outMotionVectors_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outDenoisedDiffuse_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));

    barriers.emplace_back(
        vk::ImageMemoryBarrier2
        (
        {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outDenoisedSpecular_.image,
	    .subresourceRange    = 
            {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1
            }
        }       
        ));
    /*vk::ImageMemoryBarrier2 barrier = 
    {
	    .srcStageMask        = vk::PipelineStageFlagBits2::eTopOfPipe,
	    .srcAccessMask       = vk::AccessFlagBits2::eNone,
	    .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
	    .dstAccessMask       = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
	    .oldLayout           = vk::ImageLayout::eUndefined,
        .newLayout           = vk::ImageLayout::eGeneral,
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = outAccumulation_.image,
	    .subresourceRange    = 
        {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1}
    };*/
	vk::DependencyInfo dependency_info = 
    {
	    .dependencyFlags         = {},
	    .imageMemoryBarrierCount = barriersQuantity,
	    .pImageMemoryBarriers    = barriers.data()
    };
    cmd.pipelineBarrier2(dependency_info);

    endSingleTimeCommands(cmd);
}
