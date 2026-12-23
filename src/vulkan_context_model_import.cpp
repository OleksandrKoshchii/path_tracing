#include "external/cgltf.h"
#include "vulkan_context.hpp"
#include <iostream>

void VulkanContext::uploadAllModels(std::vector<std::string> &filenames)
{
    for(std::string & filename : filenames)
    {
        uploadModels(filename);
    }

    allocateResourceBuffers();
}

void VulkanContext::allocateResourceBuffers()
{
    {
        vk::raii::Buffer stagingBuffer = nullptr;
        vk::raii::DeviceMemory stagingBufferMemory = nullptr;

        size_t size = sizeof(MeshPassportGPU) * meshPassports_.size();

        createBuffer
        (
            size,
            vk::BufferUsageFlagBits::eTransferSrc,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent,
            stagingBuffer,
            stagingBufferMemory
        );

        createBuffer
        (
            size,
            vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst,
            vk::MemoryPropertyFlagBits::eDeviceLocal,
            meshPassportsBuffer_,
            meshPassportsMemory_
        );

        void* data = stagingBufferMemory.mapMemory(0, size, {});
        std::memcpy(data, meshPassports_.data(), size); 
        stagingBufferMemory.unmapMemory();

        vk::raii::CommandBuffer cmd = beginSingleTimeCommands(); 

        vk::BufferCopy copyRegion
        { 
            .srcOffset = 0, 
            .dstOffset = 0, 
            .size      = size 
        };
        cmd.copyBuffer(*stagingBuffer, *meshPassportsBuffer_, copyRegion);

        endSingleTimeCommands(cmd); 
        std::cout << "[Vulkan VRAM] Mesh passports successfully pushed to DeviceLocal storage." << std::endl;
    }

    {
        vk::raii::Buffer stagingBuffer = nullptr;
        vk::raii::DeviceMemory stagingBufferMemory = nullptr;

        size_t size = sizeof(uint32_t) * mtlByTriangleIndexArray_.size();

        createBuffer
        (
            size,
            vk::BufferUsageFlagBits::eTransferSrc,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent,
            stagingBuffer,
            stagingBufferMemory
        );

        createBuffer
        (
            size,
            vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst,
            vk::MemoryPropertyFlagBits::eDeviceLocal,
            mtlIDsBuffer_,
            mtlIDsMemory_
        );

        void* data = stagingBufferMemory.mapMemory(0, size, {});
        std::memcpy(data, mtlByTriangleIndexArray_.data(), size); 
        stagingBufferMemory.unmapMemory();

        vk::raii::CommandBuffer cmd = beginSingleTimeCommands(); 

        vk::BufferCopy copyRegion
        { 
            .srcOffset = 0, 
            .dstOffset = 0, 
            .size      = size 
        };
        cmd.copyBuffer(*stagingBuffer, *mtlIDsBuffer_, copyRegion);

        endSingleTimeCommands(cmd); 
        std::cout << "[Vulkan VRAM] Material IDs array successfully pushed to DeviceLocal storage." << std::endl;       
    }

    {
        vk::raii::Buffer stagingBuffer = nullptr;
        vk::raii::DeviceMemory stagingBufferMemory = nullptr;

        const std::vector<MaterialPBR> mtls = assetManager_.getMtls();

        size_t size = sizeof(MaterialPBR) * mtls.size();
        std::cout << "mtls SIZE: " << size << std::endl;

        createBuffer
        (
            size,
            vk::BufferUsageFlagBits::eTransferSrc,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent,
            stagingBuffer,
            stagingBufferMemory
        );

        createBuffer
        (
            size,
            vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst,
            vk::MemoryPropertyFlagBits::eDeviceLocal,
            mtlsBuffer_,
            mtlsMemory_
        );

        void* data = stagingBufferMemory.mapMemory(0, size, {});
        std::memcpy(data, mtls.data(), size); 
        stagingBufferMemory.unmapMemory();

        vk::raii::CommandBuffer cmd = beginSingleTimeCommands(); 

        vk::BufferCopy copyRegion
        { 
            .srcOffset = 0, 
            .dstOffset = 0, 
            .size      = size 
        };
        cmd.copyBuffer(*stagingBuffer, *mtlsBuffer_, copyRegion);

        endSingleTimeCommands(cmd); 
        std::cout << "[Vulkan VRAM] Materials array successfully pushed to DeviceLocal storage." << std::endl;       
    }
}

vk::Filter getVkFilter(int gltfFilter) {
    switch (gltfFilter) {
        case 9728: return vk::Filter::eNearest;
        case 9729: return vk::Filter::eLinear;
        case 9984: case 9985: return vk::Filter::eNearest;
        case 9986: case 9987: return vk::Filter::eLinear;
        default: return vk::Filter::eLinear;
    }
}

vk::SamplerMipmapMode getVkMipmapMode(int gltfFilter) {
    switch (gltfFilter) {
        case 9984: case 9986: return vk::SamplerMipmapMode::eNearest;
        case 9985: case 9987: return vk::SamplerMipmapMode::eLinear;
        default: return vk::SamplerMipmapMode::eLinear;
    }
}

vk::SamplerAddressMode getVkAddressMode(int gltfWrap) {
    switch (gltfWrap) {
        case 10497: return vk::SamplerAddressMode::eRepeat;               // REPEAT
        case 33071: return vk::SamplerAddressMode::eClampToEdge;          // CLAMP_TO_EDGE
        case 33648: return vk::SamplerAddressMode::eMirroredRepeat;      // MIRRORED_REPEAT
        default: return vk::SamplerAddressMode::eRepeat;
    }
}

void VulkanContext::uploadModels(std::string& filename)
{
    std::cout << "[cgltf] Parsing multi-mesh file: " << filename << std::endl;

    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result result = cgltf_parse_file(&options, filename.c_str(), &data);
    
    if (result != cgltf_result_success) {
        throw std::runtime_error("failed to parse glTF file: " + filename);
    }

    result = cgltf_load_buffers(&options, data, filename.c_str());
    if (result != cgltf_result_success) {
        cgltf_free(data);
        throw std::runtime_error("failed to load glTF buffers for: " + filename);
    }

    uint32_t imageVectorOffset = static_cast<uint32_t>(imageViews_.size());


    std::vector<vk::Format> imageFormats(data->images_count, vk::Format::eR8G8B8A8Unorm);

    for (cgltf_size m = 0; m < data->materials_count; ++m)
    {
        const cgltf_material& mat = data->materials[m];

        if (mat.has_pbr_metallic_roughness && mat.pbr_metallic_roughness.base_color_texture.texture)
        {
            if (cgltf_image* img = mat.pbr_metallic_roughness.base_color_texture.texture->image)
                imageFormats[img - data->images] = vk::Format::eR8G8B8A8Srgb;
        }

        if (mat.emissive_texture.texture)
        {
            if (cgltf_image* img = mat.emissive_texture.texture->image)
                imageFormats[img - data->images] = vk::Format::eR8G8B8A8Srgb;
        }
    }
    

    for(int i = 0; i < data->images_count; i++)
    {
        auto& image = data->images[i];

        vk::Format imageFormat = imageFormats[i];

        int width = 0;
        int height = 0;
        int channels = 0;
        unsigned char* pixels = nullptr;

        

        if(image.buffer_view != nullptr)
        {
            const uint8_t* baseBufferData = (const uint8_t*)image.buffer_view->buffer->data;
    
            const uint8_t* fileBytesInMemory = baseBufferData + image.buffer_view->offset;
    
            size_t fileSize = image.buffer_view->size;

            pixels = stbi_load_from_memory(
                fileBytesInMemory, 
                static_cast<int>(fileSize), 
                &width, 
                &height, 
                &channels, 
                4
            );
        }
        else if (image.uri != nullptr)
        {
            pixels = stbi_load(
                image.uri, 
                &width, 
                &height, 
                &channels, 
                4
            );
        }

        if(!pixels)
        {
            throw std::runtime_error("Can not upload texture!\n");
        }

        size_t size = static_cast<size_t>(width * height * 4);

        vk::raii::Buffer stagingBuffer = nullptr;
        vk::raii::DeviceMemory stagingBufferMemory = nullptr;

        createBuffer
        (
            size,
            vk::BufferUsageFlagBits::eTransferSrc,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent,
            stagingBuffer,
            stagingBufferMemory
        );

        void* mappedMemory = stagingBufferMemory.mapMemory(0, size, {});
        std::memcpy(mappedMemory, pixels, size);
        stagingBufferMemory.unmapMemory();

        vk::raii::Image textureImage = nullptr;
        vk::raii::DeviceMemory textureImageMemory = nullptr;

        vk::ImageCreateInfo imageInfo
        {
            .flags = {},
            .imageType = vk::ImageType::e2D,
            .format = imageFormat,
            .extent = vk::Extent3D(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1),
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = vk::SampleCountFlagBits::e1,
            .tiling = vk::ImageTiling::eOptimal,
            .usage = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
            .sharingMode = vk::SharingMode::eExclusive
        };

        textureImage = vk::raii::Image(logicalDevice_, imageInfo);

        vk::MemoryRequirements memRequirements = textureImage.getMemoryRequirements();

        vk::MemoryAllocateInfo allocInfo{
            .allocationSize = memRequirements.size,
            .memoryTypeIndex = findMemoryType(memRequirements.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal)
        };

        textureImageMemory = vk::raii::DeviceMemory(logicalDevice_, allocInfo);

        textureImage.bindMemory(*textureImageMemory, 0);

        auto cmd = beginSingleTimeCommands();

	    vk::ImageMemoryBarrier2 preBarrier = 
        {
	        .srcStageMask        = vk::PipelineStageFlagBits2::eNone,
	        .srcAccessMask       = vk::AccessFlagBits2::eNone,
	        .dstStageMask        = vk::PipelineStageFlagBits2::eTransfer,
    	    .dstAccessMask       = vk::AccessFlagBits2::eTransferWrite,
	        .oldLayout           = vk::ImageLayout::eUndefined,
            .newLayout           = vk::ImageLayout::eTransferDstOptimal,
    	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    	    .image               = *textureImage,
	        .subresourceRange    = 
            {
	            .aspectMask     = vk::ImageAspectFlagBits::eColor,
	            .baseMipLevel   = 0,
	            .levelCount     = 1,
	            .baseArrayLayer = 0,
	            .layerCount     = 1
            }
        };

	    vk::DependencyInfo preDependencyInfo = 
        {
	        .dependencyFlags         = {},
	        .imageMemoryBarrierCount = 1,
	        .pImageMemoryBarriers    = &preBarrier
        };

        cmd.pipelineBarrier2(preDependencyInfo);

        vk::BufferImageCopy region
        {
            .bufferOffset = 0,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
    
            .imageSubresource = vk::ImageSubresourceLayers
            {
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = 0,
                .baseArrayLayer = 0,
                .layerCount = 1
            },
    
            .imageOffset = vk::Offset3D(0, 0, 0),
    
            .imageExtent = vk::Extent3D(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1) 
        };

        cmd.copyBufferToImage(*stagingBuffer, *textureImage, vk::ImageLayout::eTransferDstOptimal, region);

	    vk::ImageMemoryBarrier2 postBarrier = 
        {
	        .srcStageMask        = vk::PipelineStageFlagBits2::eTransfer,
	        .srcAccessMask       = vk::AccessFlagBits2::eTransferWrite,
	        .dstStageMask        = vk::PipelineStageFlagBits2::eComputeShader,
    	    .dstAccessMask       = vk::AccessFlagBits2::eShaderRead,
	        .oldLayout           = vk::ImageLayout::eTransferDstOptimal,
            .newLayout           = vk::ImageLayout::eShaderReadOnlyOptimal,
    	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
    	    .image               = *textureImage,
	        .subresourceRange    = 
            {
	            .aspectMask     = vk::ImageAspectFlagBits::eColor,
	            .baseMipLevel   = 0,
	            .levelCount     = 1,
	            .baseArrayLayer = 0,
	            .layerCount     = 1
            }
        };

	    vk::DependencyInfo postDependencyInfo = 
        {
	        .dependencyFlags         = {},
	        .imageMemoryBarrierCount = 1,
	        .pImageMemoryBarriers    = &postBarrier
        };

        cmd.pipelineBarrier2(postDependencyInfo);

        endSingleTimeCommands(cmd);

        vk::ImageViewCreateInfo imageViewCreateInfo
        {
            .image = *textureImage,
            .viewType         = vk::ImageViewType::e2D,
            .format           = imageFormat,
            .subresourceRange = 
            {
                .aspectMask = vk::ImageAspectFlagBits::eColor, 
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1
            }
        };

        imageViews_.emplace_back(vk::raii::ImageView(logicalDevice_, imageViewCreateInfo));
        imageBuffers_.push_back(std::move(textureImage));
        imageMemories_.push_back(std::move(textureImageMemory));

        stbi_image_free(pixels);
    }

    uint32_t samplerVectorOffset = static_cast<uint32_t>(samplers_.size());

    for (size_t i = 0; i < data->samplers_count; i++) 
    {
        const cgltf_sampler& gltfSampler = data->samplers[i];

        vk::SamplerCreateInfo samplerInfo
        {
            .flags        = {},
            .magFilter    = getVkFilter(gltfSampler.mag_filter),
            .minFilter    = getVkFilter(gltfSampler.min_filter),
            .mipmapMode   = getVkMipmapMode(gltfSampler.min_filter),
            .addressModeU = getVkAddressMode(gltfSampler.wrap_s),
            .addressModeV = getVkAddressMode(gltfSampler.wrap_t),
            .addressModeW = vk::SamplerAddressMode::eRepeat,
        
            .mipLodBias   = 0.0f,
            .anisotropyEnable = true,
            .maxAnisotropy    = 16.0f,
        
            .compareEnable    = false,
            .compareOp        = vk::CompareOp::eAlways,
        
            .minLod           = 0.0f,
            .maxLod           = 1.0f,
        
            .borderColor      = vk::BorderColor::eIntOpaqueBlack,
            .unnormalizedCoordinates = false
        };

        samplers_.emplace_back(vk::raii::Sampler(logicalDevice_, samplerInfo));
    }

    //data->images->uri

    for (cgltf_size m = 0; m < data->meshes_count; ++m)
    {
        cgltf_mesh& mesh = data->meshes[m];
        
        std::string meshName = mesh.name ? mesh.name : "mesh_" + std::to_string(m);
        
        std::vector<Vertex>   meshVertices;
        std::vector<uint32_t> meshIndices;
        
        std::vector<uint32_t> triangleMaterialIDs;

        std::cout << "\n--------------------------------------------------" << std::endl;
        std::cout << "👉 [Processing Discrete Mesh] Name: '" << meshName << "'" << std::endl;
        std::cout << "--------------------------------------------------" << std::endl;

        for (cgltf_size p = 0; p < mesh.primitives_count; ++p)
        {
            cgltf_primitive& primitive = mesh.primitives[p];
            
            uint32_t currentSubmeshMaterialID = 0; // 0 - default ID

            if (primitive.material) 
            {
                std::string matName = primitive.material->name ? primitive.material->name 
                                      : meshName + "_material_" + std::to_string(p);
                
                uint32_t resultID;                

                if(assetManager_.materialExists(matName, resultID))
                {
                    currentSubmeshMaterialID = resultID;
                    std::cout << "  [Existing Material Reused] Name: '" << matName << "' -> ID: " << currentSubmeshMaterialID << std::endl;
                }
                else
                {
                    MaterialPBR newMaterial{};

                    newMaterial.emissive.x = primitive.material->emissive_factor[0];
                    newMaterial.emissive.y = primitive.material->emissive_factor[1];
                    newMaterial.emissive.z = primitive.material->emissive_factor[2];
                    newMaterial.emissive.w = primitive.material->emissive_strength.emissive_strength;
                    
                    if(primitive.material->emissive_texture.texture)
                    {
                            cgltf_texture* texture = primitive.material->emissive_texture.texture;
        
                            if (texture->image != nullptr) 
                            {
                                uint32_t imageIndex = imageVectorOffset + static_cast<uint32_t>(texture->image - data->images);
            
                                newMaterial.emissiveTexID = imageIndex;

                                uint32_t samplerIndex = samplerVectorOffset + static_cast<uint32_t>(texture->sampler - data->samplers);

                                newMaterial.emissiveSamplerID = samplerIndex;
                            }
                            else 
                            {
                                newMaterial.emissiveTexID = 0xFFFFFFFF;
                            }
                    }
                    else
                    {
                        newMaterial.emissiveTexID = 0xFFFFFFFF;
                    }

                    if (primitive.material->has_pbr_metallic_roughness) 
                    {
                        auto& pbr = primitive.material->pbr_metallic_roughness;
                        newMaterial.albedo = glm::vec3(pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2]);
                        newMaterial.roughness = pbr.roughness_factor;
                        newMaterial.metallic  = pbr.metallic_factor;
                        if (pbr.base_color_texture.texture != nullptr) 
                        {
                            cgltf_texture* texture = pbr.base_color_texture.texture;
        
                            if (texture->image != nullptr) 
                            {
                                uint32_t imageIndex = imageVectorOffset + static_cast<uint32_t>(texture->image - data->images);
            
                                newMaterial.albedoTexID = imageIndex;

                                uint32_t samplerIndex = samplerVectorOffset + static_cast<uint32_t>(texture->sampler - data->samplers);

                                newMaterial.albedoSamplerID = samplerIndex;
                            }
                            else 
                            {
                                newMaterial.albedoTexID = 0xFFFFFFFF;
                            }
                        } 
                        else 
                        {
                            newMaterial.albedoTexID = 0xFFFFFFFF;
                        }

                        if (pbr.metallic_roughness_texture.texture != nullptr) 
                        {
                            cgltf_texture* texture = pbr.metallic_roughness_texture.texture;
        
                            if (texture->image != nullptr) 
                            {
                                uint32_t imageIndex = imageVectorOffset + static_cast<uint32_t>(texture->image - data->images);
            
                                newMaterial.metallicRoughnessTexID = imageIndex;

                                uint32_t samplerIndex = samplerVectorOffset + static_cast<uint32_t>(texture->sampler - data->samplers);

                                newMaterial.metallicRoughnessSamplerID = samplerIndex;
                            }
                            else 
                            {
                                newMaterial.metallicRoughnessTexID = 0xFFFFFFFF;
                            }
                        } 
                        else 
                        {
                            newMaterial.metallicRoughnessTexID = 0xFFFFFFFF;
                        }
                    }

                    if(primitive.material->normal_texture.texture != nullptr)
                    {
                        cgltf_texture* texture = primitive.material->normal_texture.texture;
        
                        if (texture->image != nullptr) 
                            {
                                uint32_t imageIndex = imageVectorOffset + static_cast<uint32_t>(texture->image - data->images);
            
                                newMaterial.normalTexID = imageIndex;

                                uint32_t samplerIndex = samplerVectorOffset + static_cast<uint32_t>(texture->sampler - data->samplers);

                                newMaterial.normalSamplerID = samplerIndex;
                            }
                            else 
                            {
                                newMaterial.normalTexID = 0xFFFFFFFF;
                            }                       
                    }
                    else
                    {
                        newMaterial.normalTexID = 0xFFFFFFFF;
                    }
                    
                    assetManager_.addMaterialPBR(newMaterial, matName, resultID);
                    
                    std::cout << "  [New Material Created] Name: '" << matName << "' -> Registered ID: " << result << " .Albedo: (" << newMaterial.albedo.x <<", " << newMaterial.albedo.y << ", " << newMaterial.albedo.z << ")\n";

                    currentSubmeshMaterialID = resultID;
                }
            }

            uint32_t submeshVertexOffset = static_cast<uint32_t>(meshVertices.size());

            cgltf_accessor* posAccessor = nullptr;
            cgltf_accessor* normAccessor = nullptr;
            cgltf_accessor* uvAccessor = nullptr;


            for (cgltf_size a = 0; a < primitive.attributes_count; ++a) {
                if (primitive.attributes[a].type == cgltf_attribute_type_position) posAccessor = primitive.attributes[a].data;
                if (primitive.attributes[a].type == cgltf_attribute_type_normal) normAccessor = primitive.attributes[a].data;
                if (primitive.attributes[a].type == cgltf_attribute_type_texcoord && primitive.attributes[a].index == 0) uvAccessor = primitive.attributes[a].data;
            }

            if (!posAccessor) continue;

            size_t vertexCount = posAccessor->count;
            for (size_t i = 0; i < vertexCount; ++i)
            {
                Vertex vertex{};
                float pos[3];
                cgltf_accessor_read_float(posAccessor, i, pos, 3);
                vertex.pos = glm::vec3(pos[0], pos[1], pos[2]);

                if (normAccessor) {
                    float norm[3];
                    cgltf_accessor_read_float(normAccessor, i, norm, 3);
                    vertex.n = glm::vec3(norm[0], norm[1], norm[2]);
                } else {
                    vertex.n = glm::vec3(0.0f, 1.0f, 0.0f);
                }

                if (uvAccessor) 
                {
                    float uv[2];
                    cgltf_accessor_read_float(uvAccessor, i, uv, 2);
                    vertex.uv = glm::vec2(uv[0], uv[1]); 
                } 
                else 
                {
                    vertex.uv = glm::vec2(0.0f, 0.0f);
                }

                meshVertices.push_back(vertex);
            }

            if (primitive.indices)
            {
                size_t indexCount = primitive.indices->count;
                for (size_t i = 0; i < indexCount; ++i)
                {
                    uint32_t rawIndex = static_cast<uint32_t>(cgltf_accessor_read_index(primitive.indices, i));
                    meshIndices.push_back(rawIndex + submeshVertexOffset);
                }

                size_t triangleCount = indexCount / 3;
                for (size_t t = 0; t < triangleCount; ++t)
                {
                    triangleMaterialIDs.push_back(currentSubmeshMaterialID);
                }
            }
        }

        std::cout << "  [Result] Mesh '" << meshName << "' compilation details:" << std::endl;
        std::cout << "    Vertices count        : " << meshVertices.size() << std::endl;
        std::cout << "    Indices count         : " << meshIndices.size() << std::endl;
        std::cout << "    Triangle Material IDs : " << triangleMaterialIDs.size() << " entries." << std::endl;

        if(meshName == "Cube.001")
        {
            for(int i = 0; i <triangleMaterialIDs.size(); i++ )
            {
                std::cout << triangleMaterialIDs[i] << " ";
            }
            std::cout << std::endl;
        }

        allocateModelBuffers(meshName, meshVertices, meshIndices, static_cast<uint32_t>(mtlByTriangleIndexArray_.size()));

        mtlByTriangleIndexArray_.insert(mtlByTriangleIndexArray_.end(), triangleMaterialIDs.begin(), triangleMaterialIDs.end());     
    }

    cgltf_free(data);
    std::cout << "\n[cgltf] Parsing file " << filename << " completed successfully!" << std::endl;
}
