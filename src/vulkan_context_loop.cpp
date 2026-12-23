#include "vulkan_context.hpp"

void VulkanContext::executePathTracing()
{
    auto fenceResult = logicalDevice_.waitForFences(*inFlightFences_[0], vk::True, UINT64_MAX);
	if (fenceResult != vk::Result::eSuccess)
	{
		throw std::runtime_error("failed to wait for fence!");
	}
	logicalDevice_.resetFences(*inFlightFences_[0]);

    auto [result, imageIndex] = swapChain_.acquireNextImage(UINT64_MAX, *presentCompleteSemaphores_[0], nullptr);

    commandBuffers_[0].reset();

    vk::PipelineStageFlags waitDestinationStageMask;

    recordPathTracingAndPostprocessingPipelineCommandBuffer(imageIndex);
    waitDestinationStageMask = ( vk::PipelineStageFlagBits::eComputeShader );

    const vk::SubmitInfo   submitInfo
    {
        .waitSemaphoreCount   = 1,
        .pWaitSemaphores      = &*presentCompleteSemaphores_[0],
        .pWaitDstStageMask    = &waitDestinationStageMask,
        .commandBufferCount   = 1,
        .pCommandBuffers      = &*commandBuffers_[0],
        .signalSemaphoreCount = 1,
        .pSignalSemaphores    = &*renderFinishedSemaphores_[imageIndex]
    };

    graphicsAndComputeQueue_.submit(submitInfo, *inFlightFences_[0]);

    const vk::PresentInfoKHR presentInfoKHR{.waitSemaphoreCount = 1, .pWaitSemaphores = &*renderFinishedSemaphores_[imageIndex], .swapchainCount = 1, .pSwapchains = &*swapChain_, .pImageIndices = &imageIndex};
	result = graphicsAndComputeQueue_.presentKHR(presentInfoKHR);
	switch (result)
	{
		case vk::Result::eSuccess:
			break;
		case vk::Result::eSuboptimalKHR:
			std::cout << "vk::Queue::presentKHR returned vk::Result::eSuboptimalKHR !\n";
			break;
		default:
			break;        // an unexpected result is returned!
	}

    if(currentSample % 100 == 0)
    {
        std::cout << "sample: " << currentSample << std::endl;
    }

    if(currentSample < 4096){
    currentSample++;
    pushData.sampleIndex++;
    }
}

void VulkanContext::recordPathTracingAndPostprocessingPipelineCommandBuffer(uint32_t imageIndex)
{
    auto &commandBuffer = commandBuffers_[0];
    commandBuffer.begin({});

    transition_image_layout(
        imageIndex,
        vk::ImageLayout::eUndefined,
        vk::ImageLayout::eGeneral,
        {},
        vk::AccessFlagBits2::eShaderStorageWrite,
        vk::PipelineStageFlagBits2::eTopOfPipe,
        vk::PipelineStageFlagBits2::eComputeShader
    );

    uint32_t groupX = static_cast<uint32_t>(std::ceil(static_cast<float>(WIDTH) / 16.f));
    uint32_t groupY = static_cast<uint32_t>(std::ceil(static_cast<float>(HEIGHT) / 16.f));

    // 1. PATH TRACING
    if(currentSample < 4096){
    commandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, *pathTracingPipeline_);

    commandBuffer.bindDescriptorSets(
        vk::PipelineBindPoint::eCompute, 
        *pathTracingPipelineLayout_,
        0,                               
        *pathTracingDescriptorSets_[0][0], // Set 0: TLAS, accumulationImage_ ...
        nullptr
    );

    commandBuffer.bindDescriptorSets(
        vk::PipelineBindPoint::eCompute, 
        *pathTracingPipelineLayout_,
        1,                               
        *pathTracingDescriptorSets_[1][imageIndex], // Set 1: storageImage
        nullptr
    );

    commandBuffer.pushConstants<PushData>(
        *pathTracingPipelineLayout_,
        vk::ShaderStageFlagBits::eCompute,
        0,
        pushData
    );

    commandBuffer.dispatch(groupX, groupY, 1);

    }    
    // 2. MEMORY SYNC
    vk::MemoryBarrier2 computeSyncBarrier{
        .srcStageMask  = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask  = vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead
    };

    vk::DependencyInfo depInfo{
        .memoryBarrierCount = 1,
        .pMemoryBarriers    = &computeSyncBarrier
    };
    commandBuffer.pipelineBarrier2(depInfo);

    if (useDenoiser_ && activeDenoiser_)
    {
        DenoiserFrameInputs inputs{
        .cmd                  = *commandBuffer,
        .frameIndex           = frameIndex,
        .resetHistory         = resetDenoiserHistory_,
        .view                 = currentView_,
        .prevView             = prevView_,
        .proj                 = currentProj_,
        .prevProj             = prevProj_,
        .beautyColor          = *outBeautyColor_.image,
        .diffuseRadianceHitT  = *outDiffuseRadianceHitT_.image,
        .specularRadianceHitT = *outSpecularRadianceHitT_.image,
        .albedo               = *outAlbedo_.image,
        .normalRoughness      = *outNormalRoughness_.image,
        .viewZ                = *outViewZ_.image,
        .motionVectors        = *outMotionVectors_.image,
        .outDenoisedDiffuse   = *outDenoisedDiffuse_.image,
        .outDenoisedSpecular  = *outDenoisedSpecular_.image,
        .outDenoisedBeauty    = *outBeautyColor_.image
    };

        activeDenoiser_->denoise(inputs);
        resetDenoiserHistory_ = false;

        commandBuffer.pipelineBarrier2(depInfo);
    }


    // 4. POSTPROCESSING
    commandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, *postprocessingPipeline_);

    commandBuffer.bindDescriptorSets(
        vk::PipelineBindPoint::eCompute, 
        *postprocessingPipelineLayout_,
        0,                               
        *postprocessingDescriptorSets_[0][0],
        nullptr
    );

    commandBuffer.bindDescriptorSets(
        vk::PipelineBindPoint::eCompute, 
        *postprocessingPipelineLayout_,
        1,                               
        *postprocessingDescriptorSets_[1][imageIndex],
        nullptr
    );

    PostProcessPushData ppData{
        .samplesQuantity = currentSample + 1,
        .debugMode       = debugBufferMode_
    };

    commandBuffer.pushConstants<PostProcessPushData>(
        *postprocessingPipelineLayout_,
        vk::ShaderStageFlagBits::eCompute,
        0,
        ppData
    );

    commandBuffer.dispatch(groupX, groupY, 1);

    // 5. SWAPCHAIN TO PRESENT
    transition_image_layout(
        imageIndex,
        vk::ImageLayout::eGeneral,
        vk::ImageLayout::ePresentSrcKHR,
        vk::AccessFlagBits2::eShaderStorageWrite,
        {},
        vk::PipelineStageFlagBits2::eComputeShader,
        vk::PipelineStageFlagBits2::eBottomOfPipe
    );

    commandBuffer.end();
}

void VulkanContext::drawFrame(PipelineType type)
{

    /*switch(type)
    {
        case PipelineType::PATH_TRACING:

    }*/


    auto fenceResult = logicalDevice_.waitForFences(*inFlightFences_[frameIndex], vk::True, UINT64_MAX);
	if (fenceResult != vk::Result::eSuccess)
	{
		throw std::runtime_error("failed to wait for fence!");
	}
	logicalDevice_.resetFences(*inFlightFences_[frameIndex]);

    auto [result, imageIndex] = swapChain_.acquireNextImage(UINT64_MAX, *presentCompleteSemaphores_[frameIndex], nullptr);

    commandBuffers_[frameIndex].reset();

    vk::PipelineStageFlags waitDestinationStageMask;

    switch(type)
    {
        /*case PipelineType::Graphics:
            recordGraphicsPipelineCommandBuffer(imageIndex);
            waitDestinationStageMask = ( vk::PipelineStageFlagBits::eColorAttachmentOutput );
            break;*/
        case PipelineType::Compute:
            recordComputePipelineCommandBuffer(imageIndex);
            waitDestinationStageMask = ( vk::PipelineStageFlagBits::eComputeShader );
            break;
    }

    const vk::SubmitInfo   submitInfo
    {
        .waitSemaphoreCount   = 1,
        .pWaitSemaphores      = &*presentCompleteSemaphores_[frameIndex],
        .pWaitDstStageMask    = &waitDestinationStageMask,
        .commandBufferCount   = 1,
        .pCommandBuffers      = &*commandBuffers_[frameIndex],
        .signalSemaphoreCount = 1,
        .pSignalSemaphores    = &*renderFinishedSemaphores_[imageIndex]
    };

    graphicsAndComputeQueue_.submit(submitInfo, *inFlightFences_[frameIndex]);

    const vk::PresentInfoKHR presentInfoKHR{.waitSemaphoreCount = 1, .pWaitSemaphores = &*renderFinishedSemaphores_[imageIndex], .swapchainCount = 1, .pSwapchains = &*swapChain_, .pImageIndices = &imageIndex};
	result = graphicsAndComputeQueue_.presentKHR(presentInfoKHR);
	switch (result)
	{
		case vk::Result::eSuccess:
			break;
		case vk::Result::eSuboptimalKHR:
			std::cout << "vk::Queue::presentKHR returned vk::Result::eSuboptimalKHR !\n";
			break;
		default:
			break;        // an unexpected result is returned!
	}

    frameIndex = (frameIndex + 1) % MAX_FRAMES_IN_FLIGHT;
    
}

/*void VulkanContext::recordGraphicsPipelineCommandBuffer(uint32_t imageIndex)
{
    auto &commandBuffer = commandBuffers_[frameIndex];

	commandBuffer.begin({});

	// Before starting rendering, transition the swapchain image to vk::ImageLayout::eColorAttachmentOptimal
	transition_image_layout(
	    imageIndex,
	    vk::ImageLayout::eUndefined,
	    vk::ImageLayout::eColorAttachmentOptimal,
	    {},                                                        // srcAccessMask (no need to wait for previous operations)
	    vk::AccessFlagBits2::eColorAttachmentWrite,                // dstAccessMask
	    vk::PipelineStageFlagBits2::eColorAttachmentOutput,        // srcStage
	    vk::PipelineStageFlagBits2::eColorAttachmentOutput         // dstStage
	);
	vk::ClearValue              clearColor     = vk::ClearColorValue(0.0f, 0.0f, 0.0f, 1.0f);
	vk::RenderingAttachmentInfo attachmentInfo = {
	    .imageView   = swapChainImageViews_[imageIndex],
	    .imageLayout = vk::ImageLayout::eColorAttachmentOptimal,
	    .loadOp      = vk::AttachmentLoadOp::eClear,
	    .storeOp     = vk::AttachmentStoreOp::eStore,
	    .clearValue  = clearColor};
	vk::RenderingInfo renderingInfo = {
	    .renderArea           = {.offset = {0, 0}, .extent = swapChainExtent_},
	    .layerCount           = 1,
	    .colorAttachmentCount = 1,
	    .pColorAttachments    = &attachmentInfo};

	commandBuffer.beginRendering(renderingInfo);
	commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics, *graphicsPipeline_);
	commandBuffer.setViewport(0, vk::Viewport(0.0f, 0.0f, static_cast<float>(swapChainExtent_.width), static_cast<float>(swapChainExtent_.height), 0.0f, 1.0f));
	commandBuffer.setScissor(0, vk::Rect2D(vk::Offset2D(0, 0), swapChainExtent_));
	commandBuffer.draw(3, 1, 0, 0);
	commandBuffer.endRendering();

	// After rendering, transition the swapchain image to vk::ImageLayout::ePresentSrcKHR
	transition_image_layout(
	    imageIndex,
	    vk::ImageLayout::eColorAttachmentOptimal,
	    vk::ImageLayout::ePresentSrcKHR,
	    vk::AccessFlagBits2::eColorAttachmentWrite,                // srcAccessMask
	    {},                                                        // dstAccessMask
	    vk::PipelineStageFlagBits2::eColorAttachmentOutput,        // srcStage
	    vk::PipelineStageFlagBits2::eBottomOfPipe                  // dstStage
	);
	commandBuffer.end();
}*/

void VulkanContext::recordComputePipelineCommandBuffer(uint32_t imageIndex)
{
    auto &commandBuffer = commandBuffers_[frameIndex];

    commandBuffer.begin({});
    transition_image_layout(
        imageIndex,
        vk::ImageLayout::eUndefined,                               // we don't care about previous result
        vk::ImageLayout::eGeneral,                                 // to RWTexture2D
        {},                                                        // wait nothing
        vk::AccessFlagBits2::eShaderStorageWrite,                  // want to write in a compute shader
        vk::PipelineStageFlagBits2::eComputeShader,                // srcStage
        vk::PipelineStageFlagBits2::eComputeShader                 // dstStage
    );

    commandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, *pathTracingPipeline_);

    commandBuffer.bindDescriptorSets(
        vk::PipelineBindPoint::eCompute, 
        *pathTracingPipelineLayout_,
        0,                               
        *pathTracingDescriptorSets_[0][0],
        nullptr
    );

    commandBuffer.bindDescriptorSets(
        vk::PipelineBindPoint::eCompute, 
        *pathTracingPipelineLayout_,
        1,                               
        *pathTracingDescriptorSets_[1][imageIndex],
        nullptr
    );

    commandBuffer.pushConstants<PushData>(
        *pathTracingPipelineLayout_,
        vk::ShaderStageFlagBits::eCompute,
        0,
        pushData
    );

    commandBuffer.dispatch(
        static_cast<uint32_t>(ceil(static_cast<float>(WIDTH) / 16.f)),
        static_cast<uint32_t>(ceil(static_cast<float>(HEIGHT) / 16.f)),\
        1); //TODO : RAPLACE BY A CONSTANT VAL

    // to ePresentSrcKHR
    transition_image_layout(
        imageIndex,
        vk::ImageLayout::eGeneral,                                 // from RWTexture2D
        vk::ImageLayout::ePresentSrcKHR,                           // to present mode
        vk::AccessFlagBits2::eShaderStorageWrite,                  // cache flushes to VRAM
        {},                                                        
        vk::PipelineStageFlagBits2::eComputeShader,                // gpu wait until Compute shader finish it's work
        vk::PipelineStageFlagBits2::eBottomOfPipe
    );

    commandBuffer.end();
}

void VulkanContext::transition_image_layout(
    uint32_t                imageIndex,
    vk::ImageLayout         old_layout,
    vk::ImageLayout         new_layout,
    vk::AccessFlags2        src_access_mask,
    vk::AccessFlags2        dst_access_mask,
    vk::PipelineStageFlags2 src_stage_mask,
    vk::PipelineStageFlags2 dst_stage_mask)
{
	vk::ImageMemoryBarrier2 barrier = 
    {
	    .srcStageMask        = src_stage_mask,  //what stage did work with our resource last time
	    .srcAccessMask       = src_access_mask, //what kind of work was that
	    .dstStageMask        = dst_stage_mask,  //what stage requires our resource
	    .dstAccessMask       = dst_access_mask, //what kind of work does it require to do
	    .oldLayout           = old_layout,      //transforms the strcture of an image(from) (eUndefined if we do not care)
	    .newLayout           = new_layout,      //(to)
	    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
	    .image               = swapChainImages_[imageIndex],
	    .subresourceRange    = 
        {
	        .aspectMask     = vk::ImageAspectFlagBits::eColor,
	        .baseMipLevel   = 0,
	        .levelCount     = 1,
	        .baseArrayLayer = 0,
	        .layerCount     = 1}
    };
	vk::DependencyInfo dependency_info = 
    {
	    .dependencyFlags         = {},
	    .imageMemoryBarrierCount = 1,
	    .pImageMemoryBarriers    = &barrier
    };

    auto &commandBuffer = commandBuffers_[frameIndex];

    commandBuffer.pipelineBarrier2(dependency_info);
}

void VulkanContext::update(Scene& scene)
{
    prevView_ = currentView_;
    prevProj_ = currentProj_;

    auto camInfo = scene.getCameraInfo();

    glm::mat4 view = glm::lookAt(camInfo.position, camInfo.position + camInfo.dirForward, camInfo.dirUp);
    glm::mat4 proj = glm::perspective(camInfo.fovy, ASPECT, 0.1f, 100.f);

    currentView_ = view;
    currentProj_ = proj;

    glm::mat4 currentProjView = proj * view;

    pushData.prevProjView = pushData.projView;

    if (pushData.projView != currentProjView)
    {
        pushData.sampleIndex = 0;
        currentSample = 0;
    }

    pushData.projView    = currentProjView;
    pushData.invProjView = glm::inverse(currentProjView);
    pushData.position    = camInfo.position;
}

void VulkanContext::switchDenoiserAlgorithm(NrdAlgorithm algo)
{
    if (currentAlgorithm_ != algo || !activeDenoiser_)
    {
        logicalDevice_.waitIdle();
        currentAlgorithm_ = algo;

        DenoiserInitContext nrdInitCtx{
            .instance         = *instance_,
            .physicalDevice   = *physicalDevice_,
            .device           = *logicalDevice_,
            .queue            = *graphicsAndComputeQueue_,
            .queueFamilyIndex = queueIndex_,
            .width            = WIDTH,
            .height           = HEIGHT,
            .framesInFlight   = MAX_FRAMES_IN_FLIGHT
        };

        activeDenoiser_ = std::make_unique<NrdDenoiser>(algo);
        activeDenoiser_->initialize(nrdInitCtx);
    }

    if (!useDenoiser_ || resetDenoiserHistory_)
    {
        useDenoiser_ = true;
        resetDenoiserHistory_ = true;
        debugBufferMode_ = 10;
    }
}
