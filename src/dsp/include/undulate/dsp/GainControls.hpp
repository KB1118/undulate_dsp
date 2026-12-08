#pragma once

#include "undulate/dsp/Types.hpp"

#include <cstddef>

namespace undulate::dsp {

class ChannelBalance {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const ChannelBalanceConfig& config);
    const ChannelBalanceConfig& config() const noexcept { return config_; }

    void process(float* left, float* right, size_t numFrames);

private:
    ChannelBalanceConfig config_;
    SmoothedValue leftGain_;
    SmoothedValue rightGain_;
};

class InputGain {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const InputGainConfig& config, double autoAttenuationDb);
    const InputGainConfig& config() const noexcept { return config_; }
    float activeGainDb() const noexcept { return activeGainDb_; }

    void process(float* left, float* right, size_t numFrames);

private:
    InputGainConfig config_;
    float activeGainDb_ = 0.0f;
    SmoothedValue gain_;
};

} // namespace undulate::dsp
