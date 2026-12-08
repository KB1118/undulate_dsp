#include "undulate/dsp/Limiter.hpp"

#include <algorithm>
#include <cmath>

namespace undulate::dsp {

void Limiter::prepare(double sampleRate) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    postGain_.prepare(sampleRate_, 0.010);
    postGain_.reset(dbToLinear(config_.postGainDb));
    wetMix_.prepare(sampleRate_, 0.010);
    wetMix_.reset(config_.enabled ? 1.0f : 0.0f);
    reset();
    updateTimeConstants();
}

void Limiter::reset() {
    envelope_ = 0.0f;
    lastGainReductionDb_ = 0.0f;
}

void Limiter::setConfig(const LimiterConfig& config) {
    config_ = config;
    config_.attackMs = std::clamp(config_.attackMs, 0.1f, 50.0f);
    config_.releaseMs = std::clamp(config_.releaseMs, 5.0f, 500.0f);
    config_.ratio = std::clamp(config_.ratio, 1.0f, 20.0f);
    config_.thresholdDb = std::clamp(config_.thresholdDb, -30.0f, 0.0f);
    config_.postGainDb = std::clamp(config_.postGainDb, -12.0f, 12.0f);

    postGain_.setTarget(dbToLinear(config_.postGainDb));
    wetMix_.setTarget(config_.enabled ? 1.0f : 0.0f);
    updateTimeConstants();
}

void Limiter::updateTimeConstants() {
    const double attackSamples = std::max(1.0, (static_cast<double>(config_.attackMs) * 0.001) * sampleRate_);
    const double releaseSamples = std::max(1.0, (static_cast<double>(config_.releaseMs) * 0.001) * sampleRate_);
    attackCoeff_ = static_cast<float>(std::exp(-1.0 / attackSamples));
    releaseCoeff_ = static_cast<float>(std::exp(-1.0 / releaseSamples));
}

void Limiter::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !wetMix_.isSmoothing()) {
        lastGainReductionDb_ = 0.0f;
        return;
    }

    float maxReductionDb = 0.0f;
    const float slope = 1.0f - (1.0f / config_.ratio);

    for (size_t i = 0; i < numFrames; ++i) {
        const float dryL = left[i];
        const float dryR = right[i];

        const float peak = std::max(std::abs(dryL), std::abs(dryR));
        if (peak > envelope_) {
            envelope_ = attackCoeff_ * envelope_ + (1.0f - attackCoeff_) * peak;
        } else {
            envelope_ = releaseCoeff_ * envelope_ + (1.0f - releaseCoeff_) * peak;
        }

        const float envDb = linearToDb(envelope_);
        float gainReductionDb = 0.0f;
        if (envDb > config_.thresholdDb) {
            gainReductionDb = slope * (envDb - config_.thresholdDb);
        }
        maxReductionDb = std::max(maxReductionDb, gainReductionDb);

        const float gain = dbToLinear(-gainReductionDb) * postGain_.next();
        const float wetL = dryL * gain;
        const float wetR = dryR * gain;

        const float mix = wetMix_.next();
        left[i] = dryL + mix * (wetL - dryL);
        right[i] = dryR + mix * (wetR - dryR);
    }

    lastGainReductionDb_ = maxReductionDb;
}

} // namespace undulate::dsp
