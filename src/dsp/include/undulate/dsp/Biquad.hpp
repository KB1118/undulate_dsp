#pragma once

#include <complex>
#include <cstddef>

namespace undulate::dsp {

struct BiquadCoefficients {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;

    static BiquadCoefficients identity() noexcept {
        return {};
    }

    static BiquadCoefficients peaking(double sampleRate, double freqHz, double q, double gainDb) noexcept;
    static BiquadCoefficients lowShelf(double sampleRate, double freqHz, double slopeOrQ, double gainDb) noexcept;
    static BiquadCoefficients highShelf(double sampleRate, double freqHz, double slopeOrQ, double gainDb) noexcept;
    static BiquadCoefficients lowPassButterworth(double sampleRate, double freqHz) noexcept;
    static BiquadCoefficients highPassButterworth(double sampleRate, double freqHz) noexcept;

    // Evaluates magnitude response in dB at freqHz for graphing & auto-attenuation estimation.
    double magnitudeResponseDb(double sampleRate, double freqHz) const noexcept;
    std::complex<double> frequencyResponse(double sampleRate, double freqHz) const noexcept;
};

// Direct Form II Transposed biquad in double precision for numerical stability at low frequencies.
class BiquadFilter {
public:
    void setCoefficients(const BiquadCoefficients& coeffs) noexcept {
        coeffs_ = coeffs;
    }

    const BiquadCoefficients& coefficients() const noexcept { return coeffs_; }

    void reset() noexcept {
        z1_ = 0.0;
        z2_ = 0.0;
    }

    float processSample(float input) noexcept {
        const double x = static_cast<double>(input);
        const double y = coeffs_.b0 * x + z1_;
        z1_ = coeffs_.b1 * x - coeffs_.a1 * y + z2_;
        z2_ = coeffs_.b2 * x - coeffs_.a2 * y;
        return static_cast<float>(y);
    }

    void processBlock(float* samples, size_t count) noexcept {
        for (size_t i = 0; i < count; ++i) {
            samples[i] = processSample(samples[i]);
        }
    }

private:
    BiquadCoefficients coeffs_;
    double z1_ = 0.0;
    double z2_ = 0.0;
};

} // namespace undulate::dsp
