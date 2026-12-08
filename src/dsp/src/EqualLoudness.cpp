#include "undulate/dsp/EqualLoudness.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace undulate::dsp {

namespace {

struct Iso226Point {
    double freqHz;
    double alpha;
    double lu;
    double tf;
};

constexpr std::array<Iso226Point, 29> kIso226Table = {{
    {20.0,    0.532, -31.6, 78.5},
    {25.0,    0.506, -27.2, 68.7},
    {31.5,    0.480, -23.0, 59.5},
    {40.0,    0.455, -19.1, 51.1},
    {50.0,    0.432, -15.9, 44.0},
    {63.0,    0.409, -13.0, 37.5},
    {80.0,    0.387, -10.3, 31.5},
    {100.0,   0.367, -8.1,  26.5},
    {125.0,   0.349, -6.2,  22.1},
    {160.0,   0.330, -4.5,  17.9},
    {200.0,   0.315, -3.1,  14.4},
    {250.0,   0.301, -2.0,  11.4},
    {315.0,   0.288, -1.1,  8.6},
    {400.0,   0.276, -0.4,  6.2},
    {500.0,   0.267,  0.0,  4.4},
    {630.0,   0.259,  0.3,  3.0},
    {800.0,   0.253,  0.5,  2.2},
    {1000.0,  0.250,  0.0,  2.4},
    {1250.0,  0.246, -2.7,  3.5},
    {1600.0,  0.244, -4.1,  1.7},
    {2000.0,  0.243, -1.0, -1.3},
    {2500.0,  0.243,  1.7, -4.2},
    {3150.0,  0.243,  2.5, -6.0},
    {4000.0,  0.242,  1.2, -5.4},
    {5000.0,  0.242, -2.1, -1.5},
    {6300.0,  0.245, -7.1,  6.0},
    {8000.0,  0.254, -11.2, 12.6},
    {10000.0, 0.271, -10.7, 13.9},
    {12500.0, 0.301, -3.1,  12.3}
}};

double splAtPoint(const Iso226Point& pt, double phon) noexcept {
    const double term1 = 4.47e-3 * (std::pow(10.0, 0.025 * phon) - 1.15);
    const double term2 = std::pow(0.4 * std::pow(10.0, ((pt.tf + pt.lu) / 10.0) - 9.0), pt.alpha);
    const double af = std::max(term1 + term2, 1e-12);
    return (10.0 / pt.alpha) * std::log10(af) - pt.lu + 94.0;
}

} // namespace

double EqualLoudness::iso226SplDb(double freqHz, double phon) noexcept {
    const double f = std::clamp(freqHz, 20.0, 12500.0);
    if (f <= kIso226Table.front().freqHz) {
        return splAtPoint(kIso226Table.front(), phon);
    }
    if (f >= kIso226Table.back().freqHz) {
        return splAtPoint(kIso226Table.back(), phon);
    }

    auto it = std::lower_bound(
        kIso226Table.begin(), kIso226Table.end(), f,
        [](const Iso226Point& pt, double target) { return pt.freqHz < target; });
    const auto& p1 = *(it - 1);
    const auto& p2 = *it;
    const double t = (std::log(f) - std::log(p1.freqHz)) / (std::log(p2.freqHz) - std::log(p1.freqHz));
    const double s1 = splAtPoint(p1, phon);
    const double s2 = splAtPoint(p2, phon);
    return s1 + t * (s2 - s1);
}

void EqualLoudness::prepare(double sampleRate) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    trimGain_.prepare(sampleRate_, 0.020);
    trimGain_.reset(1.0f);
    wetMix_.prepare(sampleRate_, 0.020);
    wetMix_.reset(config_.enabled ? 1.0f : 0.0f);
    reset();
    updateFilters();
}

void EqualLoudness::reset() {
    for (auto& f : filtersLeft_) {
        f.reset();
    }
    for (auto& f : filtersRight_) {
        f.reset();
    }
}

void EqualLoudness::setConfig(const EqualLoudnessConfig& config) {
    config_ = config;
    config_.volumeThresholdDb = std::clamp(config_.volumeThresholdDb, -40.0f, 0.0f);
    config_.currentVolumeDb = std::clamp(config_.currentVolumeDb, -60.0f, 0.0f);
    config_.strength = std::clamp(config_.strength, 0.0f, 1.0f);
    wetMix_.setTarget(config_.enabled ? 1.0f : 0.0f);
    updateFilters();
}

double EqualLoudness::rawDeltaDb(double freqHz) const noexcept {
    // Map threshold (default -20 dB) to an 80 phon reference listening level.
    if (config_.currentVolumeDb >= config_.volumeThresholdDb) {
        return 0.0;
    }
    const double attenBelowThreshold = static_cast<double>(config_.volumeThresholdDb - config_.currentVolumeDb);
    const double refPhon = 80.0;
    const double curPhon = std::clamp(refPhon - attenBelowThreshold, 20.0, 80.0);

    const double f = std::clamp(freqHz, 20.0, 12500.0);
    const double curRel = iso226SplDb(f, curPhon) - iso226SplDb(1000.0, curPhon);
    const double refRel = iso226SplDb(f, refPhon) - iso226SplDb(1000.0, refPhon);
    return (curRel - refRel) * static_cast<double>(config_.strength);
}

double EqualLoudness::evaluateCurveDb(double freqHz) const noexcept {
    if (!config_.enabled || config_.currentVolumeDb >= config_.volumeThresholdDb) {
        return 0.0;
    }
    return rawDeltaDb(freqHz) - peakOffsetDb_;
}

void EqualLoudness::updateFilters() {
    // Compute peak of rawDeltaDb across 20..12500 Hz so curve never boosts above 0 dB.
    double maxRaw = 0.0;
    for (const auto& pt : kIso226Table) {
        maxRaw = std::max(maxRaw, rawDeltaDb(pt.freqHz));
    }
    peakOffsetDb_ = maxRaw;

    if (!config_.enabled || config_.currentVolumeDb >= config_.volumeThresholdDb || config_.strength <= 1e-4f) {
        for (size_t i = 0; i < kFilterBands; ++i) {
            coeffs_[i] = BiquadCoefficients::identity();
            filtersLeft_[i].setCoefficients(coeffs_[i]);
            filtersRight_[i].setCoefficients(coeffs_[i]);
        }
        trimGain_.setTarget(1.0f);
        return;
    }

    // Fit 5 smooth filters anchored to 1 kHz, then trim output by overall negative offset.
    // Band 0: LowShelf @ 95 Hz (relative to 1 kHz)
    // Band 1: Peaking  @ 320 Hz
    // Band 2: Peaking  @ 1350 Hz (captures 1-2 kHz sensitivity shelf)
    // Band 3: Peaking  @ 3600 Hz
    // Band 4: HighShelf @ 10500 Hz
    const double d0 = rawDeltaDb(45.0) - rawDeltaDb(1000.0);
    const double d1 = rawDeltaDb(320.0) - rawDeltaDb(1000.0) - 0.35 * d0;
    const double d2 = rawDeltaDb(1350.0) - rawDeltaDb(1000.0);
    const double d3 = rawDeltaDb(3600.0) - rawDeltaDb(1000.0);
    const double d4 = rawDeltaDb(11000.0) - rawDeltaDb(1000.0) - 0.3 * d3;

    coeffs_[0] = BiquadCoefficients::lowShelf(sampleRate_, 95.0, 0.65, std::clamp(d0, -24.0, 24.0));
    coeffs_[1] = BiquadCoefficients::peaking(sampleRate_, 320.0, 0.70, std::clamp(d1, -18.0, 18.0));
    coeffs_[2] = BiquadCoefficients::peaking(sampleRate_, 1350.0, 0.70, std::clamp(d2, -18.0, 18.0));
    coeffs_[3] = BiquadCoefficients::peaking(sampleRate_, 3600.0, 0.75, std::clamp(d3, -18.0, 18.0));
    coeffs_[4] = BiquadCoefficients::highShelf(sampleRate_, 10500.0, 0.65, std::clamp(d4, -24.0, 24.0));

    for (size_t i = 0; i < kFilterBands; ++i) {
        filtersLeft_[i].setCoefficients(coeffs_[i]);
        filtersRight_[i].setCoefficients(coeffs_[i]);
    }

    // Attenuate overall filter output so peak across audible spectrum sits at <= 0 dB.
    double maxFilterDb = -120.0;
    for (int i = 0; i <= 64; ++i) {
        const double f = 20.0 * std::pow(800.0, static_cast<double>(i) / 64.0);
        double sumDb = 0.0;
        for (const auto& c : coeffs_) {
            sumDb += c.magnitudeResponseDb(sampleRate_, f);
        }
        maxFilterDb = std::max(maxFilterDb, sumDb);
    }
    trimGain_.setTarget(dbToLinear(static_cast<float>(-std::max(0.0, maxFilterDb))));
}

void EqualLoudness::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !wetMix_.isSmoothing()) {
        return;
    }

    for (size_t i = 0; i < numFrames; ++i) {
        const float dryL = left[i];
        const float dryR = right[i];
        float wetL = dryL;
        float wetR = dryR;

        for (size_t b = 0; b < kFilterBands; ++b) {
            wetL = filtersLeft_[b].processSample(wetL);
            wetR = filtersRight_[b].processSample(wetR);
        }

        const float trim = trimGain_.next();
        wetL *= trim;
        wetR *= trim;

        const float mix = wetMix_.next();
        left[i] = dryL + mix * (wetL - dryL);
        right[i] = dryR + mix * (wetR - dryR);
    }
}

} // namespace undulate::dsp
