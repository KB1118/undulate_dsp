#include "undulate/dsp/BassTuner.hpp"

#include <algorithm>
#include <cmath>

namespace undulate::dsp {

namespace {

float timeMsToCoeff(double sampleRate, double ms) noexcept {
    const double samples = std::max(1.0, (ms * 0.001) * sampleRate);
    return static_cast<float>(std::exp(-1.0 / samples));
}

} // namespace

void BassTuner::prepare(double sampleRate) {
    sampleRate_ = std::max(sampleRate, 8000.0);

    fastAttackCoeff_ = timeMsToCoeff(sampleRate_, 2.0);
    fastReleaseCoeff_ = timeMsToCoeff(sampleRate_, 35.0);
    slowAttackCoeff_ = timeMsToCoeff(sampleRate_, 28.0);
    slowReleaseCoeff_ = timeMsToCoeff(sampleRate_, 140.0);

    postGain_.prepare(sampleRate_, 0.012);
    postGain_.reset(dbToLinear(config_.postGainDb));
    wetMix_.prepare(sampleRate_, 0.012);
    wetMix_.reset(config_.enabled ? 1.0f : 0.0f);

    reset();
    updateCrossover();
}

void BassTuner::reset() {
    lpLeft1_.reset();
    lpLeft2_.reset();
    lpRight1_.reset();
    lpRight2_.reset();
    hpLeft1_.reset();
    hpLeft2_.reset();
    hpRight1_.reset();
    hpRight2_.reset();
    fastEnv_ = 0.0f;
    slowEnv_ = 0.0f;
    compGainSmooth_ = 1.0f;
}

void BassTuner::setConfig(const BassTunerConfig& config) {
    config_ = config;
    config_.cutoffHz = std::clamp(config_.cutoffHz, 20.0f, 200.0f);
    config_.postGainDb = std::clamp(config_.postGainDb, -15.0f, 15.0f);
    postGain_.setTarget(dbToLinear(config_.postGainDb));
    wetMix_.setTarget(config_.enabled ? 1.0f : 0.0f);
    updateCrossover();
}

void BassTuner::updateCrossover() {
    const auto lp = BiquadCoefficients::lowPassButterworth(sampleRate_, config_.cutoffHz);
    const auto hp = BiquadCoefficients::highPassButterworth(sampleRate_, config_.cutoffHz);
    lpLeft1_.setCoefficients(lp);
    lpLeft2_.setCoefficients(lp);
    lpRight1_.setCoefficients(lp);
    lpRight2_.setCoefficients(lp);
    hpLeft1_.setCoefficients(hp);
    hpLeft2_.setCoefficients(hp);
    hpRight1_.setCoefficients(hp);
    hpRight2_.setCoefficients(hp);
}

double BassTuner::maxPositiveGainDb() const noexcept {
    if (!config_.enabled) {
        return 0.0;
    }
    return std::max(0.0, static_cast<double>(config_.postGainDb));
}

void BassTuner::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !wetMix_.isSmoothing()) {
        return;
    }

    for (size_t i = 0; i < numFrames; ++i) {
        const float dryL = left[i];
        const float dryR = right[i];

        float lowL = lpLeft2_.processSample(lpLeft1_.processSample(dryL));
        float lowR = lpRight2_.processSample(lpRight1_.processSample(dryR));
        const float highL = hpLeft2_.processSample(hpLeft1_.processSample(dryL));
        const float highR = hpRight2_.processSample(hpRight1_.processSample(dryR));

        const float absPeak = std::max(std::abs(lowL), std::abs(lowR));

        if (absPeak > fastEnv_) {
            fastEnv_ = fastAttackCoeff_ * fastEnv_ + (1.0f - fastAttackCoeff_) * absPeak;
        } else {
            fastEnv_ = fastReleaseCoeff_ * fastEnv_ + (1.0f - fastReleaseCoeff_) * absPeak;
        }

        if (absPeak > slowEnv_) {
            slowEnv_ = slowAttackCoeff_ * slowEnv_ + (1.0f - slowAttackCoeff_) * absPeak;
        } else {
            slowEnv_ = slowReleaseCoeff_ * slowEnv_ + (1.0f - slowReleaseCoeff_) * absPeak;
        }

        float dynamicGain = 1.0f;
        if (config_.type == BassType::TransientCompressor) {
            // Controls transient punch (fast envelope excess over slow envelope).
            const float transientExcess = std::max(0.0f, fastEnv_ - slowEnv_);
            const float ratioFactor = 1.0f + 4.0f * transientExcess;
            dynamicGain = 1.0f / std::clamp(ratioFactor, 1.0f, 3.0f);
        } else if (config_.type == BassType::SustainCompressor) {
            // Compresses/evens out sustained sub-bass tail while preserving attack transients.
            const bool isTransient = fastEnv_ > (slowEnv_ * 1.35f + 1e-4f);
            if (!isTransient && slowEnv_ > 0.02f) {
                const float targetEnv = 0.02f + (slowEnv_ - 0.02f) * 0.45f;
                dynamicGain = std::clamp(targetEnv / slowEnv_, 0.35f, 1.25f);
            }
        }

        compGainSmooth_ += 0.01f * (dynamicGain - compGainSmooth_);

        const float gain = postGain_.next() * compGainSmooth_;
        lowL *= gain;
        lowR *= gain;

        // LR4 LP + HP sums flat with inverted phase on one band or matched polarity:
        // Two cascaded 2nd-order Butterworth HP+LP have 180 deg shift between LP and HP at fc
        // when summed directly vs subtracted; wait: standard LR4 sums LP - HP or LP + HP?
        // Let's check: Butterworth 2nd order LP + HP at w0 has s^2 + w0^2 in numerator (allpass if LP+HP? Wait:
        // LP2 = w0^2 / (s^2 + sqrt(2)w0 s + w0^2), HP2 = s^2 / (s^2 + sqrt(2)w0 s + w0^2).
        // LP2 + HP2 = (s^2 + w0^2)/(...): at s = j*w0, numerator = 0!!
        // So LP2 - HP2 = (w0^2 - s^2)/(...) has |H(jw)| = 1 everywhere!
        // And for LR4 = (LP2)^2 + (HP2)^2?
        // At s = j*w0: LP2 = -j/sqrt(2), HP2 = +j/sqrt(2).
        // (LP2)^2 = -1/2, (HP2)^2 = -1/2!
        // So LR4: (LP2)^2 + (HP2)^2 = -1/2 + (-1/2) = -1 (ALLPASS with |H|=1!!)!
        // Let's verify: (w0^4 + s^4) / (s^2 + sqrt(2)w0 s + w0^2)^2.
        // |(w0^4 + w^4) / (w0^2 - w^2 + j sqrt(2) w0 w)^2| = (w0^4+w^4) / ((w0^2-w^2)^2 + 2 w0^2 w^2) = 1.0 identically!
        // Wait: at DC (w=0), LP4 + HP4 = +1! At Nyquist, +1! At w=w0, -1 (allpass phase shift)!
        // That means `low + high` in LR4 has exact magnitude 1.0 at EVERY frequency!
        const float wetL = lowL + highL;
        const float wetR = lowR + highR;

        const float mix = wetMix_.next();
        left[i] = dryL + mix * (wetL - dryL);
        right[i] = dryR + mix * (wetR - dryR);
    }
}

} // namespace undulate::dsp
