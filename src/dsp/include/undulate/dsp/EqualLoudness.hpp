#pragma once

#include "undulate/dsp/Biquad.hpp"
#include "undulate/dsp/Types.hpp"

#include <array>
#include <cstddef>

namespace undulate::dsp {

// ISO 226 equal-loudness contour compensation.
// Attenuates midrange relative to bass & treble when listening below VolumeThresholdDb,
// keeping perceived tonal balance consistent across volume levels without digital clipping.
class EqualLoudness {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const EqualLoudnessConfig& config);
    const EqualLoudnessConfig& config() const noexcept { return config_; }

    // Evaluates exact ISO 226:2003 threshold-normalized delta curve in dB at freqHz (for UI graph).
    double evaluateCurveDb(double freqHz) const noexcept;
    static double iso226SplDb(double freqHz, double phon) noexcept;

    void process(float* left, float* right, size_t numFrames);

private:
    void updateFilters();
    double rawDeltaDb(double freqHz) const noexcept;

    double sampleRate_ = 48000.0;
    EqualLoudnessConfig config_;
    double peakOffsetDb_ = 0.0;

    static constexpr size_t kFilterBands = 5;
    std::array<BiquadCoefficients, kFilterBands> coeffs_{};
    std::array<BiquadFilter, kFilterBands> filtersLeft_{};
    std::array<BiquadFilter, kFilterBands> filtersRight_{};

    SmoothedValue trimGain_;
    SmoothedValue wetMix_;
};

} // namespace undulate::dsp
