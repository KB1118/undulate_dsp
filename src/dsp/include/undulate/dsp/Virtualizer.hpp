#pragma once

#include "undulate/dsp/Biquad.hpp"
#include "undulate/dsp/Types.hpp"

#include <cstddef>
#include <vector>

namespace undulate::dsp {

// Stereo spatializer using Mid/Side expansion + frequency-filtered crossfeed micro-delay.
class Virtualizer {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const VirtualizerConfig& config);
    const VirtualizerConfig& config() const noexcept { return config_; }

    void process(float* left, float* right, size_t numFrames);

private:
    double sampleRate_ = 48000.0;
    VirtualizerConfig config_;

    std::vector<float> delayLeft_;
    std::vector<float> delayRight_;
    size_t writePos_ = 0;
    size_t delaySamples_ = 12;

    BiquadFilter sideShelfLeft_;
    BiquadFilter sideShelfRight_;

    SmoothedValue strengthSmooth_;
    SmoothedValue wetMix_;
};

} // namespace undulate::dsp
