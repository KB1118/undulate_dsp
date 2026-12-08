#pragma once

#include "undulate/dsp/Types.hpp"

#include <cstddef>

namespace undulate::dsp {

// Stereo-linked peak limiter with attack, release, ratio, threshold, and post-gain.
class Limiter {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const LimiterConfig& config);
    const LimiterConfig& config() const noexcept { return config_; }

    float lastGainReductionDb() const noexcept { return lastGainReductionDb_; }

    void process(float* left, float* right, size_t numFrames);

private:
    void updateTimeConstants();

    double sampleRate_ = 48000.0;
    LimiterConfig config_;

    float envelope_ = 0.0f;
    float attackCoeff_ = 0.0f;
    float releaseCoeff_ = 0.0f;
    float lastGainReductionDb_ = 0.0f;

    SmoothedValue postGain_;
    SmoothedValue wetMix_;
};

} // namespace undulate::dsp
