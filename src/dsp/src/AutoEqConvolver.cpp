#include "undulate/dsp/AutoEqConvolver.hpp"
#include "undulate/dsp/GraphicEqParser.hpp"

#include <algorithm>
#include <cmath>

namespace undulate::dsp {

void AutoEqConvolver::prepare(double sampleRate, size_t partitionSize) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    partitionSize_ = Fft::nextPowerOfTwo(std::clamp<size_t>(partitionSize, 256, 4096));
    fftSize_ = partitionSize_ * 2;
    impulseLength_ = std::max<size_t>(2048, partitionSize_ * 4);
    numPartitions_ = impulseLength_ / partitionSize_;

    fft_.init(fftSize_);
    cepstralFft_.init(std::max<size_t>(8192, impulseLength_ * 2));

    filterPartitions_.assign(numPartitions_, std::vector<Fft::Complex>(fftSize_, Fft::Complex(0.0, 0.0)));
    fdlLeft_.assign(numPartitions_, std::vector<Fft::Complex>(fftSize_, Fft::Complex(0.0, 0.0)));
    fdlRight_.assign(numPartitions_, std::vector<Fft::Complex>(fftSize_, Fft::Complex(0.0, 0.0)));

    inStageLeft_.assign(partitionSize_, 0.0f);
    inStageRight_.assign(partitionSize_, 0.0f);
    overlapLeft_.assign(partitionSize_, 0.0f);
    overlapRight_.assign(partitionSize_, 0.0f);

    // Ring size = 2 * partitionSize_ so writePos never collides with readPos.
    outRingLeft_.assign(partitionSize_ * 2, 0.0f);
    outRingRight_.assign(partitionSize_ * 2, 0.0f);

    fftWork_.assign(fftSize_, Fft::Complex(0.0, 0.0));
    accumLeft_.assign(fftSize_, Fft::Complex(0.0, 0.0));
    accumRight_.assign(fftSize_, Fft::Complex(0.0, 0.0));
    ifftOut_.assign(fftSize_, 0.0f);
    cepstralSpectrum_.assign(cepstralFft_.size(), Fft::Complex(0.0, 0.0));
    impulseScratch_.assign(impulseLength_, 0.0f);
    partitionPadded_.assign(fftSize_, 0.0f);
    config_.curve.reserve(256);

    reset();
    rebuildImpulseResponse();
}

void AutoEqConvolver::reset() {
    for (auto& slot : fdlLeft_) {
        std::fill(slot.begin(), slot.end(), Fft::Complex(0.0, 0.0));
    }
    for (auto& slot : fdlRight_) {
        std::fill(slot.begin(), slot.end(), Fft::Complex(0.0, 0.0));
    }
    fdlHead_ = 0;

    std::fill(inStageLeft_.begin(), inStageLeft_.end(), 0.0f);
    std::fill(inStageRight_.begin(), inStageRight_.end(), 0.0f);
    inCount_ = 0;

    std::fill(overlapLeft_.begin(), overlapLeft_.end(), 0.0f);
    std::fill(overlapRight_.begin(), overlapRight_.end(), 0.0f);

    std::fill(outRingLeft_.begin(), outRingLeft_.end(), 0.0f);
    std::fill(outRingRight_.begin(), outRingRight_.end(), 0.0f);
    outReadPos_ = 0;
    outWritePos_ = partitionSize_;
    outAvailable_ = partitionSize_;
}

void AutoEqConvolver::setConfig(const AutoEqConfig& config) {
    const float clampedStrength = std::clamp(config.strength, 0.0f, 1.0f);
    const bool curveSame =
        (config_.curve.size() == config.curve.size()) &&
        std::equal(config_.curve.begin(), config_.curve.end(), config.curve.begin(),
                   [](const FrequencyGainPoint& a, const FrequencyGainPoint& b) {
                       return a.frequencyHz == b.frequencyHz && a.gainDb == b.gainDb;
                   });
    const bool unchanged =
        (config_.enabled == config.enabled) &&
        (std::abs(config_.strength - clampedStrength) <= 1e-6f) &&
        curveSame;
    if (unchanged) {
        return;
    }

    config_.enabled = config.enabled;
    config_.strength = clampedStrength;
    config_.curve.assign(config.curve.begin(), config.curve.end());
    rebuildImpulseResponse();
}

double AutoEqConvolver::evaluateTargetDb(double freqHz) const noexcept {
    if (!config_.enabled || config_.curve.empty() || config_.strength <= 0.0f) {
        return 0.0;
    }
    return GraphicEqParser::evaluateInterpolatedDb(config_.curve, freqHz) *
           static_cast<double>(config_.strength);
}

void AutoEqConvolver::rebuildImpulseResponse() {
    if (!fft_.isValid() || !cepstralFft_.isValid()) {
        return;
    }

    active_ = config_.enabled && !config_.curve.empty() && config_.strength > 1e-4f;
    maxPositiveGainDb_ = 0.0;

    if (!active_) {
        for (auto& part : filterPartitions_) {
            std::fill(part.begin(), part.end(), Fft::Complex(0.0, 0.0));
        }
        return;
    }

    const size_t nCep = cepstralFft_.size();
    auto& spectrum = cepstralSpectrum_;
    std::fill(spectrum.begin(), spectrum.end(), Fft::Complex(0.0, 0.0));

    // Sample log-interpolated target magnitude response on cepstral grid.
    const double binHz = sampleRate_ / static_cast<double>(nCep);
    for (size_t k = 0; k <= nCep / 2; ++k) {
        const double freq = (k == 0) ? 1.0 : static_cast<double>(k) * binHz;
        const double db = evaluateTargetDb(freq);
        if (db > maxPositiveGainDb_) {
            maxPositiveGainDb_ = db;
        }
        const double logMag = std::log(std::max(dbToLinear(db), 1e-6));
        spectrum[k] = Fft::Complex(logMag, 0.0);
        if (k > 0 && k < nCep / 2) {
            spectrum[nCep - k] = spectrum[k];
        }
    }

    // Real cepstrum
    cepstralFft_.inverse(spectrum);

    // Minimum-phase cepstral lifter: double causal part, zero anti-causal part.
    for (size_t n = 1; n < nCep / 2; ++n) {
        spectrum[n] *= 2.0;
    }
    for (size_t n = nCep / 2 + 1; n < nCep; ++n) {
        spectrum[n] = Fft::Complex(0.0, 0.0);
    }

    // Back to frequency domain, exponentiate, and transform to minimum-phase impulse.
    cepstralFft_.forward(spectrum);
    for (size_t k = 0; k < nCep; ++k) {
        spectrum[k] = std::exp(spectrum[k]);
    }
    cepstralFft_.inverse(spectrum);

    // Truncate to impulseLength_ with a smooth half-Hann taper over the last 10% to prevent ripple.
    auto& impulse = impulseScratch_;
    std::fill(impulse.begin(), impulse.end(), 0.0f);
    const size_t taperLen = std::max<size_t>(32, impulseLength_ / 10);
    const size_t taperStart = impulseLength_ - taperLen;
    for (size_t n = 0; n < impulseLength_; ++n) {
        double sample = spectrum[n].real();
        if (n >= taperStart) {
            const double t = static_cast<double>(n - taperStart) / static_cast<double>(taperLen);
            const double win = 0.5 * (1.0 + std::cos(kPi * t));
            sample *= win;
        }
        impulse[n] = static_cast<float>(sample);
    }

    // Partition impulse into frequency-domain blocks of size fftSize_.
    auto& padded = partitionPadded_;
    for (size_t p = 0; p < numPartitions_; ++p) {
        std::fill(padded.begin(), padded.end(), 0.0f);
        const size_t offset = p * partitionSize_;
        for (size_t i = 0; i < partitionSize_; ++i) {
            padded[i] = impulse[offset + i];
        }
        fft_.forwardReal(padded.data(), filterPartitions_[p]);
    }
}

void AutoEqConvolver::processPartitionBlock() {
    // Prepare input block zero-padded to fftSize_ and store into FDL slot fdlHead_.
    for (size_t i = 0; i < partitionSize_; ++i) {
        fftWork_[i] = Fft::Complex(static_cast<double>(inStageLeft_[i]), 0.0);
        fftWork_[i + partitionSize_] = Fft::Complex(0.0, 0.0);
    }
    fft_.forward(fftWork_);
    fdlLeft_[fdlHead_] = fftWork_;

    for (size_t i = 0; i < partitionSize_; ++i) {
        fftWork_[i] = Fft::Complex(static_cast<double>(inStageRight_[i]), 0.0);
        fftWork_[i + partitionSize_] = Fft::Complex(0.0, 0.0);
    }
    fft_.forward(fftWork_);
    fdlRight_[fdlHead_] = fftWork_;

    std::fill(accumLeft_.begin(), accumLeft_.end(), Fft::Complex(0.0, 0.0));
    std::fill(accumRight_.begin(), accumRight_.end(), Fft::Complex(0.0, 0.0));

    for (size_t p = 0; p < numPartitions_; ++p) {
        const size_t fdlIdx = (fdlHead_ + numPartitions_ - p) % numPartitions_;
        const auto& H = filterPartitions_[p];
        const auto& XL = fdlLeft_[fdlIdx];
        const auto& XR = fdlRight_[fdlIdx];
        for (size_t k = 0; k < fftSize_; ++k) {
            accumLeft_[k] += XL[k] * H[k];
            accumRight_[k] += XR[k] * H[k];
        }
    }

    const size_t ringMask = outRingLeft_.size() - 1;

    fft_.inverseReal(accumLeft_, ifftOut_.data());
    for (size_t i = 0; i < partitionSize_; ++i) {
        const float sample = ifftOut_[i] + overlapLeft_[i];
        overlapLeft_[i] = ifftOut_[i + partitionSize_];
        outRingLeft_[(outWritePos_ + i) & ringMask] = sample;
    }

    fft_.inverseReal(accumRight_, ifftOut_.data());
    for (size_t i = 0; i < partitionSize_; ++i) {
        const float sample = ifftOut_[i] + overlapRight_[i];
        overlapRight_[i] = ifftOut_[i + partitionSize_];
        outRingRight_[(outWritePos_ + i) & ringMask] = sample;
    }

    outWritePos_ = (outWritePos_ + partitionSize_) & ringMask;
    outAvailable_ += partitionSize_;
    fdlHead_ = (fdlHead_ + 1) % numPartitions_;
}

void AutoEqConvolver::process(float* left, float* right, size_t numFrames) {
    if (!active_ || numFrames == 0) {
        return;
    }

    const size_t ringMask = outRingLeft_.size() - 1;
    for (size_t i = 0; i < numFrames; ++i) {
        inStageLeft_[inCount_] = left[i];
        inStageRight_[inCount_] = right[i];
        ++inCount_;

        left[i] = outRingLeft_[outReadPos_];
        right[i] = outRingRight_[outReadPos_];
        outReadPos_ = (outReadPos_ + 1) & ringMask;
        --outAvailable_;

        if (inCount_ == partitionSize_) {
            processPartitionBlock();
            inCount_ = 0;
        }
    }
}

} // namespace undulate::dsp
