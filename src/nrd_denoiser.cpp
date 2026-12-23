#include "nrd_denoiser.hpp"

#include "NRI.h"
#include "Extensions/NRIHelper.h"
#include "Extensions/NRIWrapperVK.h"
#include "NRD.h"
#include "NRDIntegration.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>

struct NrdDenoiser::Impl {
    nrd::Integration integration;
    NrdAlgorithm algorithm = NrdAlgorithm::Reblur;
    nrd::Identifier denoiserId = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t frameCounter = 0;
};

NrdDenoiser::NrdDenoiser(NrdAlgorithm algo) : impl_(std::make_unique<Impl>()) {
    impl_->algorithm = algo;
}

NrdDenoiser::~NrdDenoiser() {
    destroy();
}

void NrdDenoiser::initialize(const DenoiserInitContext& ctx) {
    impl_->width = ctx.width;
    impl_->height = ctx.height;

    nri::QueueFamilyVKDesc queueFamilyDesc = {};
    queueFamilyDesc.queueNum    = 1;
    queueFamilyDesc.queueType   = nri::QueueType::GRAPHICS;
    queueFamilyDesc.familyIndex = ctx.queueFamilyIndex;

    nri::DeviceCreationVKDesc deviceDesc = {};
    deviceDesc.vkInstance          = VkInstance(ctx.instance);
    deviceDesc.vkDevice            = VkDevice(ctx.device);
    deviceDesc.vkPhysicalDevice    = VkPhysicalDevice(ctx.physicalDevice);
    deviceDesc.queueFamilies       = &queueFamilyDesc;
    deviceDesc.queueFamilyNum      = 1;
    deviceDesc.minorVersion        = 3;


    nrd::Denoiser nrdType = (impl_->algorithm == NrdAlgorithm::Reblur)
        ? nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR
        : nrd::Denoiser::RELAX_DIFFUSE_SPECULAR;

    const nrd::DenoiserDesc denoiserDescs[] = {
        { impl_->denoiserId, nrdType }
    };

    nrd::InstanceCreationDesc instanceDesc = {};
    instanceDesc.denoisers    = denoiserDescs;
    instanceDesc.denoisersNum = 1;

    nrd::IntegrationCreationDesc integrationDesc = {};
    std::snprintf(integrationDesc.name, sizeof(integrationDesc.name), "NRD_Denoiser");
    integrationDesc.resourceWidth  = ctx.width;
    integrationDesc.resourceHeight = ctx.height;
    integrationDesc.queuedFrameNum = ctx.framesInFlight;
    integrationDesc.autoWaitForIdle = true;

    if (impl_->integration.RecreateVK(integrationDesc, instanceDesc, deviceDesc) != nrd::Result::SUCCESS) {
        throw std::runtime_error("Failed to initialize NRD Integration!");
    }
}

void NrdDenoiser::denoise(const DenoiserFrameInputs& in) {
    impl_->integration.NewFrame();

    nrd::CommonSettings common = {};
    std::memcpy(common.viewToClipMatrix,      &in.proj[0][0],     sizeof(float) * 16);
    std::memcpy(common.viewToClipMatrixPrev,  &in.prevProj[0][0], sizeof(float) * 16);
    std::memcpy(common.worldToViewMatrix,     &in.view[0][0],     sizeof(float) * 16);
    std::memcpy(common.worldToViewMatrixPrev, &in.prevView[0][0], sizeof(float) * 16);

    common.resourceSize[0] = static_cast<uint16_t>(impl_->width);
    common.resourceSize[1] = static_cast<uint16_t>(impl_->height);
    common.resourceSizePrev[0] = static_cast<uint16_t>(impl_->width);
    common.resourceSizePrev[1] = static_cast<uint16_t>(impl_->height);
    common.rectSize[0]     = static_cast<uint16_t>(impl_->width);
    common.rectSize[1]     = static_cast<uint16_t>(impl_->height);
    common.rectSizePrev[0]     = static_cast<uint16_t>(impl_->width);
    common.rectSizePrev[1]     = static_cast<uint16_t>(impl_->height);
    common.frameIndex      = impl_->frameCounter++;

    common.accumulationMode = in.resetHistory
        ? nrd::AccumulationMode::CLEAR_AND_RESTART
        : nrd::AccumulationMode::CONTINUE;

    // 2D Motion Vectors
    common.motionVectorScale[0] = 1.0f;
    common.motionVectorScale[1] = 1.0f;
    common.motionVectorScale[2] = 0.0f;
    common.isMotionVectorInWorldSpace = false;

    impl_->integration.SetCommonSettings(common);

    if (impl_->algorithm == NrdAlgorithm::Reblur) {
        nrd::ReblurSettings reblurSettings = {};
        reblurSettings.hitDistanceReconstructionMode = nrd::HitDistanceReconstructionMode::AREA_3X3;
        impl_->integration.SetDenoiserSettings(impl_->denoiserId, &reblurSettings);
    } else {
        nrd::RelaxSettings relaxSettings = {};
        relaxSettings.hitDistanceReconstructionMode = nrd::HitDistanceReconstructionMode::AREA_3X3;
        impl_->integration.SetDenoiserSettings(impl_->denoiserId, &relaxSettings);
    }

    auto wrapImage = [](vk::Image img, vk::Format fmt) {
        nrd::Resource res = {};
        res.vk.image  = reinterpret_cast<VKNonDispatchableHandle>(img.operator VkImage());
        res.vk.format = static_cast<VKEnum>(fmt);
        res.state     = { nri::AccessBits::SHADER_RESOURCE_STORAGE, nri::Layout::GENERAL };
        return res;
    };


    nrd::ResourceSnapshot snapshot = {};
    snapshot.restoreInitialState = true;

    snapshot.SetResource(nrd::ResourceType::IN_MV,                    wrapImage(in.motionVectors,        vk::Format::eR16G16B16A16Sfloat));
    snapshot.SetResource(nrd::ResourceType::IN_NORMAL_ROUGHNESS,      wrapImage(in.normalRoughness,      vk::Format::eR16G16B16A16Sfloat));
    snapshot.SetResource(nrd::ResourceType::IN_VIEWZ,                 wrapImage(in.viewZ,                vk::Format::eR32Sfloat));
    snapshot.SetResource(nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST, wrapImage(in.diffuseRadianceHitT,  vk::Format::eR16G16B16A16Sfloat));
    snapshot.SetResource(nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST, wrapImage(in.specularRadianceHitT, vk::Format::eR16G16B16A16Sfloat));

    snapshot.SetResource(nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST, wrapImage(in.outDenoisedDiffuse,  vk::Format::eR16G16B16A16Sfloat));
    snapshot.SetResource(nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST, wrapImage(in.outDenoisedSpecular, vk::Format::eR16G16B16A16Sfloat));

    nri::CommandBufferVKDesc cmdDesc = {};
    cmdDesc.vkCommandBuffer = VkCommandBuffer(in.cmd);

    impl_->integration.DenoiseVK(&impl_->denoiserId, 1, cmdDesc, snapshot);
}

void NrdDenoiser::destroy() {
    if (impl_) {
        impl_->integration.Destroy();
    }
}
