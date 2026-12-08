#pragma once

#include "undulate/dsp/Biquad.hpp"
#include "undulate/dsp/Types.hpp"

#include <cstddef>

namespace undulate::dsp {

// Sub-bass frequency-band processor using a 4th-order Linkwitz-Riley crossover.
// Supports Natural gain, Transient compressor (controls initial punch), and
// Sustain compressor (shapes low-end rumble while preserving attack transients).
class BassTuner {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const BassTunerConfig& config);
    const BassTunerConfig& config() const noexcept { return config_; }

    double maxPositiveGainDb() const noexcept;

    void process(float* left, float* right, size_t numFrames);

private:
    void updateCrossover();

    double sampleRate_ = 48000.0;
    BassTunerConfig config_;

    // 4th-order Linkwitz-Riley (two cascaded 2nd-order Butterworth filters per band)
    BiquadFilter lpLeft1_, lpLeft2_;
    BiquadFilter lpRight1_, lpRight2_;
    BiquadFilter hpLeft1_, hpLeft2_;
    BiquadFilter hpRight1_, hpRight2_;

    // Dual envelope followers for transient vs sustain detection
    float fastEnv_ = 0.0f;
    float slowEnv_ = 0.0f;
    float fastAttackCoeff_ = 0.0f;
    float fastReleaseCoeff_ = 0.0f;
    float slowAttackCoeff_ = 0.0f;
    float slowReleaseCoeff_ = 0.0f;
    float compGainSmooth_ = 1.0f;

    SmoothedValue postGain_;
    SmoothedValue wetMix_;
};

} // namespace undulate::dsp
