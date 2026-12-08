#include "undulate/dsp/GraphicEqualizer.hpp"

#include <algorithm>
#include <cmath>

namespace undulate::dsp {

std::array<float, kGraphicEqBandCount> GraphicEqualizer::presetGains(GraphicEqPreset preset) noexcept {
    switch (preset) {
    case GraphicEqPreset::Flat:
        return {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    case GraphicEqPreset::Dark:
        return {2.5f, 2.0f, 1.0f, 0.0f, -1.0f, -2.0f, -3.5f, -4.5f, -5.5f};
    case GraphicEqPreset::Bright:
        return {-3.5f, -2.5f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    case GraphicEqPreset::BassBoost:
        return {5.5f, 4.5f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    case GraphicEqPreset::BassReduction:
        return {-5.5f, -4.5f, -3.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    case GraphicEqPreset::TrebleBoost:
        return {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.5f, 3.0f, 4.5f, 5.5f};
    case GraphicEqPreset::TrebleReduction:
        return {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.5f, -3.0f, -4.5f, -5.5f};
    case GraphicEqPreset::VocalBoost:
        return {-2.0f, -1.5f, 0.0f, 2.5f, 4.0f, 3.5f, 1.5f, -1.0f, -2.0f};
    case GraphicEqPreset::MShaped:
        return {-2.5f, 2.5f, 3.0f, -1.0f, -3.0f, -1.0f, 3.0f, 2.5f, -2.5f};
    case GraphicEqPreset::UShaped:
        return {4.5f, 3.0f, 1.0f, -1.5f, -2.5f, -1.5f, 1.0f, 3.0f, 4.5f};
    case GraphicEqPreset::VShaped:
        return {5.0f, 3.5f, 1.0f, -2.0f, -3.5f, -2.0f, 1.5f, 4.0f, 5.5f};
    case GraphicEqPreset::WShaped:
        return {4.0f, 2.0f, -1.5f, 1.5f, 3.0f, 1.0f, -1.5f, 2.5f, 4.5f};
    case GraphicEqPreset::Custom:
    default:
        return {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    }
}

void GraphicEqualizer::prepare(double sampleRate) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    wetMix_.prepare(sampleRate_, 0.012);
    wetMix_.reset(config_.enabled ? 1.0f : 0.0f);
    reset();
    updateCoefficients();
}

void GraphicEqualizer::reset() {
    for (auto& f : filtersLeft_) {
        f.reset();
    }
    for (auto& f : filtersRight_) {
        f.reset();
    }
}

void GraphicEqualizer::setConfig(const GraphicEqConfig& config) {
    config_ = config;
    if (config_.preset != GraphicEqPreset::Custom) {
        config_.bandGainsDb = presetGains(config_.preset);
    }
    for (float& g : config_.bandGainsDb) {
        g = std::clamp(g, -12.0f, 12.0f);
    }
    wetMix_.setTarget(config_.enabled ? 1.0f : 0.0f);
    updateCoefficients();
}

void GraphicEqualizer::updateCoefficients() {
    // 1-octave Q ≈ 1.414 for smooth overlap across the 9 octave bands.
    constexpr double kOctaveQ = 1.414213562373095;
    for (size_t b = 0; b < kGraphicEqBandCount; ++b) {
        const double freq = kGraphicEqCenterFrequencies[b];
        const double gain = static_cast<double>(config_.bandGainsDb[b]);
        coeffs_[b] = BiquadCoefficients::peaking(sampleRate_, freq, kOctaveQ, gain);
        filtersLeft_[b].setCoefficients(coeffs_[b]);
        filtersRight_[b].setCoefficients(coeffs_[b]);
    }
}

double GraphicEqualizer::magnitudeResponseDb(double freqHz) const noexcept {
    if (!config_.enabled) {
        return 0.0;
    }
    double totalDb = 0.0;
    for (const auto& c : coeffs_) {
        totalDb += c.magnitudeResponseDb(sampleRate_, freqHz);
    }
    return totalDb;
}

double GraphicEqualizer::maxPositiveGainDb() const noexcept {
    if (!config_.enabled) {
        return 0.0;
    }
    double maxDb = 0.0;
    // Sample 128 log-spaced points across 20..20000 Hz to catch overlapping band peaks.
    for (int i = 0; i <= 128; ++i) {
        const double f = 20.0 * std::pow(1000.0, static_cast<double>(i) / 128.0);
        maxDb = std::max(maxDb, magnitudeResponseDb(f));
    }
    return maxDb;
}

void GraphicEqualizer::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !wetMix_.isSmoothing()) {
        return;
    }

    for (size_t i = 0; i < numFrames; ++i) {
        const float dryL = left[i];
        const float dryR = right[i];
        float wetL = dryL;
        float wetR = dryR;

        for (size_t b = 0; b < kGraphicEqBandCount; ++b) {
            wetL = filtersLeft_[b].processSample(wetL);
            wetR = filtersRight_[b].processSample(wetR);
        }

        const float mix = wetMix_.next();
        left[i] = dryL + mix * (wetL - dryL);
        right[i] = dryR + mix * (wetR - dryR);
    }
}

} // namespace undulate::dsp
