#pragma once

#include "undulate/dsp/Biquad.hpp"
#include "undulate/dsp/Types.hpp"

#include <array>
#include <cstddef>

namespace undulate::dsp {

// 9-band graphic equalizer with 13 presets and smoothed per-band gain changes.
class GraphicEqualizer {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const GraphicEqConfig& config);
    const GraphicEqConfig& config() const noexcept { return config_; }

    static std::array<float, kGraphicEqBandCount> presetGains(GraphicEqPreset preset) noexcept;

    // Evaluates total biquad magnitude response in dB at freqHz.
    double magnitudeResponseDb(double freqHz) const noexcept;
    double maxPositiveGainDb() const noexcept;

    void process(float* left, float* right, size_t numFrames);

private:
    void updateCoefficients();

    double sampleRate_ = 48000.0;
    GraphicEqConfig config_;
    std::array<BiquadCoefficients, kGraphicEqBandCount> coeffs_{};
    std::array<BiquadFilter, kGraphicEqBandCount> filtersLeft_{};
    std::array<BiquadFilter, kGraphicEqBandCount> filtersRight_{};
    SmoothedValue wetMix_;
};

} // namespace undulate::dsp
