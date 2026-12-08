#include "undulate/dsp/Biquad.hpp"
#include "undulate/dsp/Types.hpp"

#include <algorithm>
#include <cmath>

namespace undulate::dsp {

namespace {

double clampFreq(double sampleRate, double freqHz) noexcept {
    const double nyquist = std::max(100.0, sampleRate * 0.495);
    return std::clamp(freqHz, 1.0, nyquist);
}

} // namespace

BiquadCoefficients BiquadCoefficients::peaking(double sampleRate, double freqHz, double q, double gainDb) noexcept {
    if (std::abs(gainDb) < 1e-4) {
        return identity();
    }
    const double f = clampFreq(sampleRate, freqHz);
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = kTwoPi * f / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double alpha = sinW0 / (2.0 * std::max(q, 0.05));

    const double b0 = 1.0 + alpha * A;
    const double b1 = -2.0 * cosW0;
    const double b2 = 1.0 - alpha * A;
    const double a0 = 1.0 + alpha / A;
    const double a1 = -2.0 * cosW0;
    const double a2 = 1.0 - alpha / A;

    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

BiquadCoefficients BiquadCoefficients::lowShelf(double sampleRate, double freqHz, double q, double gainDb) noexcept {
    if (std::abs(gainDb) < 1e-4) {
        return identity();
    }
    const double f = clampFreq(sampleRate, freqHz);
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = kTwoPi * f / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double alpha = sinW0 / (2.0 * std::max(q, 0.05));
    const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;

    const double b0 = A * ((A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha);
    const double b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW0);
    const double b2 = A * ((A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha);
    const double a0 = (A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha;
    const double a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW0);
    const double a2 = (A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha;

    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

BiquadCoefficients BiquadCoefficients::highShelf(double sampleRate, double freqHz, double q, double gainDb) noexcept {
    if (std::abs(gainDb) < 1e-4) {
        return identity();
    }
    const double f = clampFreq(sampleRate, freqHz);
    const double A = std::pow(10.0, gainDb / 40.0);
    const double w0 = kTwoPi * f / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double alpha = sinW0 / (2.0 * std::max(q, 0.05));
    const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;

    const double b0 = A * ((A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha);
    const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW0);
    const double b2 = A * ((A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha);
    const double a0 = (A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha;
    const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW0);
    const double a2 = (A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha;

    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

BiquadCoefficients BiquadCoefficients::lowPassButterworth(double sampleRate, double freqHz) noexcept {
    const double f = clampFreq(sampleRate, freqHz);
    const double w0 = kTwoPi * f / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    constexpr double kInvSqrt2 = 0.70710678118654752440;
    const double alpha = sinW0 / (2.0 * kInvSqrt2);

    const double b0 = (1.0 - cosW0) * 0.5;
    const double b1 = 1.0 - cosW0;
    const double b2 = (1.0 - cosW0) * 0.5;
    const double a0 = 1.0 + alpha;
    const double a1 = -2.0 * cosW0;
    const double a2 = 1.0 - alpha;

    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

BiquadCoefficients BiquadCoefficients::highPassButterworth(double sampleRate, double freqHz) noexcept {
    const double f = clampFreq(sampleRate, freqHz);
    const double w0 = kTwoPi * f / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    constexpr double kInvSqrt2 = 0.70710678118654752440;
    const double alpha = sinW0 / (2.0 * kInvSqrt2);

    const double b0 = (1.0 + cosW0) * 0.5;
    const double b1 = -(1.0 + cosW0);
    const double b2 = (1.0 + cosW0) * 0.5;
    const double a0 = 1.0 + alpha;
    const double a1 = -2.0 * cosW0;
    const double a2 = 1.0 - alpha;

    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}

std::complex<double> BiquadCoefficients::frequencyResponse(double sampleRate, double freqHz) const noexcept {
    const double w = kTwoPi * freqHz / sampleRate;
    const std::complex<double> zInv1(std::cos(-w), std::sin(-w));
    const std::complex<double> zInv2 = zInv1 * zInv1;
    const std::complex<double> num = b0 + b1 * zInv1 + b2 * zInv2;
    const std::complex<double> den = 1.0 + a1 * zInv1 + a2 * zInv2;
    return num / den;
}

double BiquadCoefficients::magnitudeResponseDb(double sampleRate, double freqHz) const noexcept {
    const double mag = std::abs(frequencyResponse(sampleRate, freqHz));
    return 20.0 * std::log10(std::max(mag, 1e-12));
}

} // namespace undulate::dsp
