#include "undulate/dsp/Virtualizer.hpp"

#include <algorithm>
#include <cmath>

namespace undulate::dsp {

void Virtualizer::prepare(double sampleRate) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    // ~0.28 ms Haas cross-channel cue delay
    delaySamples_ = std::max<size_t>(2, static_cast<size_t>(std::round(0.00028 * sampleRate_)));
    delayLeft_.assign(delaySamples_ + 4, 0.0f);
    delayRight_.assign(delaySamples_ + 4, 0.0f);

    const auto hp = BiquadCoefficients::highPassButterworth(sampleRate_, 320.0);
    sideShelfLeft_.setCoefficients(hp);
    sideShelfRight_.setCoefficients(hp);

    strengthSmooth_.prepare(sampleRate_, 0.015);
    strengthSmooth_.reset(config_.strength);
    wetMix_.prepare(sampleRate_, 0.015);
    wetMix_.reset(config_.enabled ? 1.0f : 0.0f);

    reset();
}

void Virtualizer::reset() {
    std::fill(delayLeft_.begin(), delayLeft_.end(), 0.0f);
    std::fill(delayRight_.begin(), delayRight_.end(), 0.0f);
    writePos_ = 0;
    sideShelfLeft_.reset();
    sideShelfRight_.reset();
}

void Virtualizer::setConfig(const VirtualizerConfig& config) {
    config_ = config;
    config_.strength = std::clamp(config_.strength, 0.0f, 1.0f);
    strengthSmooth_.setTarget(config_.strength);
    wetMix_.setTarget(config_.enabled ? 1.0f : 0.0f);
}

void Virtualizer::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !wetMix_.isSmoothing()) {
        return;
    }

    const size_t bufLen = delayLeft_.size();
    for (size_t i = 0; i < numFrames; ++i) {
        const float dryL = left[i];
        const float dryR = right[i];

        const float s = strengthSmooth_.next();
        const float mid = 0.5f * (dryL + dryR);
        const float side = 0.5f * (dryL - dryR);

        // Keep bass focused while expanding stereo side image
        const float width = 1.0f + 0.75f * s;
        const float crossAmount = 0.14f * s;

        delayLeft_[writePos_] = sideShelfLeft_.processSample(dryL);
        delayRight_[writePos_] = sideShelfRight_.processSample(dryR);
        const size_t readPos = (writePos_ + bufLen - delaySamples_) % bufLen;
        const float delayedL = delayLeft_[readPos];
        const float delayedR = delayRight_[readPos];
        writePos_ = (writePos_ + 1) % bufLen;

        // Compensate gain slightly as width rises to preserve overall loudness
        const float norm = 1.0f / (1.0f + 0.15f * s);
        const float wetL = (mid + width * side - crossAmount * delayedR) * norm;
        const float wetR = (mid - width * side - crossAmount * delayedL) * norm;

        const float mix = wetMix_.next();
        left[i] = dryL + mix * (wetL - dryL);
        right[i] = dryR + mix * (wetR - dryR);
    }
}

} // namespace undulate::dsp
