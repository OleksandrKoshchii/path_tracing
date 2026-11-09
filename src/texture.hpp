#pragma once

#include <vulkan/vulkan_raii.hpp>

struct VulkanTexture 
{
    vk::Image         image;
    vk::DeviceMemory  memory;
    vk::ImageView     imageView;
    vk::Sampler       sampler;
};
