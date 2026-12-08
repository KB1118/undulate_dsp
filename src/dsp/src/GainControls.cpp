#include "undulate/dsp/GainControls.hpp"

#include <algorithm>

namespace undulate::dsp {

void ChannelBalance::prepare(double sampleRate) {
    leftGain_.prepare(sampleRate, 0.012);
    rightGain_.prepare(sampleRate, 0.012);
    reset();
}

void ChannelBalance::reset() {
    leftGain_.reset(config_.enabled ? dbToLinear(config_.leftGainDb) : 1.0f);
    rightGain_.reset(config_.enabled ? dbToLinear(config_.rightGainDb) : 1.0f);
}

void ChannelBalance::setConfig(const ChannelBalanceConfig& config) {
    config_ = config;
    config_.leftGainDb = std::clamp(config_.leftGainDb, -24.0f, 0.0f);
    config_.rightGainDb = std::clamp(config_.rightGainDb, -24.0f, 0.0f);

    leftGain_.setTarget(config_.enabled ? dbToLinear(config_.leftGainDb) : 1.0f);
    rightGain_.setTarget(config_.enabled ? dbToLinear(config_.rightGainDb) : 1.0f);
}

void ChannelBalance::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !leftGain_.isSmoothing() && !rightGain_.isSmoothing()) {
        return;
    }

    for (size_t i = 0; i < numFrames; ++i) {
        left[i] *= leftGain_.next();
        right[i] *= rightGain_.next();
    }
}

void InputGain::prepare(double sampleRate) {
    gain_.prepare(sampleRate, 0.015);
    reset();
}

void InputGain::reset() {
    gain_.reset(dbToLinear(activeGainDb_));
}

void InputGain::setConfig(const InputGainConfig& config, double autoAttenuationDb) {
    config_ = config;
    config_.manualGainDb = std::clamp(config_.manualGainDb, -30.0f, 0.0f);

    if (!config_.enabled) {
        activeGainDb_ = 0.0f;
    } else if (config_.automatic) {
        activeGainDb_ = std::clamp(static_cast<float>(autoAttenuationDb), -30.0f, 0.0f);
    } else {
        activeGainDb_ = config_.manualGainDb;
    }

    gain_.setTarget(dbToLinear(activeGainDb_));
}

void InputGain::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !gain_.isSmoothing()) {
        return;
    }

    for (size_t i = 0; i < numFrames; ++i) {
        const float g = gain_.next();
        left[i] *= g;
        right[i] *= g;
    }
}

} // namespace undulate::dsp
