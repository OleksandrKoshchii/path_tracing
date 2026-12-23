#pragma once

#include "IDenoiser.hpp"
#include <memory>

enum class NrdAlgorithm 
{
    Reblur,
    Relax
};

class NrdDenoiser final : public IDenoiser 
{
public:
    explicit NrdDenoiser(NrdAlgorithm algo = NrdAlgorithm::Reblur);
    ~NrdDenoiser() override;

    void initialize(const DenoiserInitContext& ctx) override;
    void denoise(const DenoiserFrameInputs& inputs) override;
    void destroy() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
