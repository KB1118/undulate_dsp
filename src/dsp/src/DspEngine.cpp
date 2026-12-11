#include "undulate/dsp/DspEngine.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace undulate::dsp {

void DspEngine::prepare(double sampleRate, size_t maxBlockSize) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    maxBlockSize_ = std::max<size_t>(maxBlockSize, 256);

    const size_t partSize = std::clamp<size_t>(config_.bufferSize, 256, 4096);
    autoEq_.prepare(sampleRate_, partSize);
    graphicEq_.prepare(sampleRate_);
    equalLoudness_.prepare(sampleRate_);
    bassTuner_.prepare(sampleRate_);
    virtualizer_.prepare(sampleRate_);
    reverberation_.prepare(sampleRate_);
    limiter_.prepare(sampleRate_);
    channelBalance_.prepare(sampleRate_);
    inputGain_.prepare(sampleRate_);

    masterMix_.prepare(sampleRate_, 0.015);
    masterMix_.reset(config_.masterEnabled ? 1.0f : 0.0f);

    dryLeft_.assign(maxBlockSize_, 0.0f);
    dryRight_.assign(maxBlockSize_, 0.0f);
    workLeft_.assign(maxBlockSize_, 0.0f);
    workRight_.assign(maxBlockSize_, 0.0f);

    telemetry_.sampleRate = static_cast<uint32_t>(std::round(sampleRate_));
    telemetry_.bufferSize = static_cast<uint32_t>(partSize);
    telemetry_.active = config_.masterEnabled;

    setConfig(config_);
}

void DspEngine::reset() {
    inputGain_.reset();
    autoEq_.reset();
    graphicEq_.reset();
    equalLoudness_.reset();
    bassTuner_.reset();
    virtualizer_.reset();
    reverberation_.reset();
    limiter_.reset();
    channelBalance_.reset();
}

double DspEngine::computeRequiredAutoAttenuationDb() const noexcept {
    // Evaluate combined AutoEq + GraphicEQ + EqualLoudness across 128 log-spaced points,
    // plus BassTuner post-gain and Limiter post-gain if positive.
    double maxCombinedEqDb = 0.0;
    for (int i = 0; i <= 128; ++i) {
        const double f = 20.0 * std::pow(1000.0, static_cast<double>(i) / 128.0);
        const double db = autoEq_.evaluateTargetDb(f) +
                          graphicEq_.magnitudeResponseDb(f) +
                          equalLoudness_.evaluateCurveDb(f);
        maxCombinedEqDb = std::max(maxCombinedEqDb, db);
    }

    const double totalBoostDb = maxCombinedEqDb +
                                bassTuner_.maxPositiveGainDb() +
                                (config_.limiter.enabled ? std::max(0.0, static_cast<double>(config_.limiter.postGainDb)) : 0.0);
    return -totalBoostDb;
}

void DspEngine::setConfig(const DspConfig& config) {
    const uint32_t prevBufferSize = config_.bufferSize;
    config_ = config;
    config_.bufferSize = static_cast<uint32_t>(
        Fft::nextPowerOfTwo(std::clamp<size_t>(config_.bufferSize, 256, 4096)));

    if (config_.bufferSize != prevBufferSize && sampleRate_ > 0.0) {
        autoEq_.prepare(sampleRate_, config_.bufferSize);
    }

    autoEq_.setConfig(config_.autoEq);
    graphicEq_.setConfig(config_.graphicEq);
    equalLoudness_.setConfig(config_.equalLoudness);
    bassTuner_.setConfig(config_.bassTuner);
    virtualizer_.setConfig(config_.virtualizer);
    reverberation_.setConfig(config_.reverberation);
    limiter_.setConfig(config_.limiter);
    channelBalance_.setConfig(config_.channelBalance);

    const double autoGainDb = computeRequiredAutoAttenuationDb();
    inputGain_.setConfig(config_.inputGain, autoGainDb);

    masterMix_.setTarget(config_.masterEnabled ? 1.0f : 0.0f);

    telemetry_.computedAutoInputGainDb = inputGain_.activeGainDb();
    telemetry_.bufferSize = config_.bufferSize;
    telemetry_.active = config_.masterEnabled;
}

void DspEngine::updateEqualLoudnessVolume(float volumeDb) {
    config_.equalLoudness.currentVolumeDb = volumeDb;
    equalLoudness_.setConfig(config_.equalLoudness);
    if (config_.inputGain.enabled && config_.inputGain.automatic) {
        const double autoGainDb = computeRequiredAutoAttenuationDb();
        inputGain_.setConfig(config_.inputGain, autoGainDb);
        telemetry_.computedAutoInputGainDb = inputGain_.activeGainDb();
    }
}

void DspEngine::process(float* left, float* right, size_t numFrames) {
    if (numFrames == 0 || left == nullptr || right == nullptr) {
        return;
    }

    // Process in chunks of at most maxBlockSize_ to keep scratch buffers strictly fixed-size.
    size_t offset = 0;
    float inPeak = 0.0f;
    float outPeak = 0.0f;

    while (offset < numFrames) {
        const size_t chunk = std::min(numFrames - offset, maxBlockSize_);
        float* l = left + offset;
        float* r = right + offset;

        for (size_t i = 0; i < chunk; ++i) {
            inPeak = std::max(inPeak, std::max(std::abs(l[i]), std::abs(r[i])));
        }

        if (!config_.masterEnabled && !masterMix_.isSmoothing()) {
            outPeak = std::max(outPeak, inPeak);
            offset += chunk;
            continue;
        }

        std::memcpy(dryLeft_.data(), l, chunk * sizeof(float));
        std::memcpy(dryRight_.data(), r, chunk * sizeof(float));

        inputGain_.process(l, r, chunk);
        autoEq_.process(l, r, chunk);
        graphicEq_.process(l, r, chunk);
        equalLoudness_.process(l, r, chunk);
        bassTuner_.process(l, r, chunk);
        virtualizer_.process(l, r, chunk);
        reverberation_.process(l, r, chunk);
        limiter_.process(l, r, chunk);
        channelBalance_.process(l, r, chunk);

        for (size_t i = 0; i < chunk; ++i) {
            const float mix = masterMix_.next();
            l[i] = dryLeft_[i] + mix * (l[i] - dryLeft_[i]);
            r[i] = dryRight_[i] + mix * (r[i] - dryRight_[i]);
            outPeak = std::max(outPeak, std::max(std::abs(l[i]), std::abs(r[i])));
        }

        offset += chunk;
    }

    telemetry_.inputPeakDb = linearToDb(inPeak);
    telemetry_.outputPeakDb = linearToDb(outPeak);
    telemetry_.limiterGainReductionDb = limiter_.lastGainReductionDb();
    telemetry_.computedAutoInputGainDb = inputGain_.activeGainDb();
    telemetry_.active = config_.masterEnabled;
}

void DspEngine::processInterleaved(float* interleaved, size_t numFrames, uint32_t numChannels) {
    if (interleaved == nullptr || numFrames == 0 || numChannels == 0) {
        return;
    }

    if (numChannels == 1) {
        size_t offset = 0;
        while (offset < numFrames) {
            const size_t chunk = std::min(numFrames - offset, maxBlockSize_);
            for (size_t i = 0; i < chunk; ++i) {
                const float s = interleaved[offset + i];
                workLeft_[i] = s;
                workRight_[i] = s;
            }
            process(workLeft_.data(), workRight_.data(), chunk);
            for (size_t i = 0; i < chunk; ++i) {
                interleaved[offset + i] = 0.5f * (workLeft_[i] + workRight_[i]);
            }
            offset += chunk;
        }
        return;
    }

    // For 2+ channels (stereo or surround), process front L/R channels (0 and 1).
    size_t offset = 0;
    while (offset < numFrames) {
        const size_t chunk = std::min(numFrames - offset, maxBlockSize_);
        for (size_t i = 0; i < chunk; ++i) {
            const size_t idx = (offset + i) * numChannels;
            workLeft_[i] = interleaved[idx];
            workRight_[i] = interleaved[idx + 1];
        }
        process(workLeft_.data(), workRight_.data(), chunk);
        for (size_t i = 0; i < chunk; ++i) {
            const size_t idx = (offset + i) * numChannels;
            interleaved[idx] = workLeft_[i];
            interleaved[idx + 1] = workRight_[i];
        }
        offset += chunk;
    }
}

} // namespace undulate::dsp
