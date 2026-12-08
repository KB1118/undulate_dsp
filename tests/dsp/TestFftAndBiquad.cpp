#include "TestFramework.hpp"
#include "undulate/dsp/Biquad.hpp"
#include "undulate/dsp/Fft.hpp"
#include "undulate/dsp/Types.hpp"

#include <cmath>
#include <vector>

using namespace undulate::dsp;

UNDULATE_TEST(FftRoundTripAndParseval) {
    constexpr size_t N = 512;
    Fft fft(N);
    EXPECT_TRUE(fft.isValid());

    std::vector<float> input(N);
    double timeEnergy = 0.0;
    for (size_t i = 0; i < N; ++i) {
        input[i] = 0.6f * std::sin(static_cast<float>(kTwoPi * 17.0 * i / N)) +
                   0.3f * std::cos(static_cast<float>(kTwoPi * 53.0 * i / N));
        timeEnergy += static_cast<double>(input[i]) * input[i];
    }

    std::vector<Fft::Complex> spec(N);
    fft.forwardReal(input.data(), spec);

    double freqEnergy = 0.0;
    for (const auto& c : spec) {
        freqEnergy += std::norm(c);
    }
    EXPECT_NEAR(freqEnergy / static_cast<double>(N), timeEnergy, 1e-4);

    std::vector<float> output(N);
    fft.inverseReal(spec, output.data());
    for (size_t i = 0; i < N; ++i) {
        EXPECT_NEAR(output[i], input[i], 1e-5);
    }
}

UNDULATE_TEST(BiquadPeakingAndLinkwitzRileyCrossover) {
    constexpr double fs = 48000.0;
    const auto peak = BiquadCoefficients::peaking(fs, 1000.0, 1.414, 6.0);
    EXPECT_NEAR(peak.magnitudeResponseDb(fs, 1000.0), 6.0, 1e-4);
    EXPECT_NEAR(peak.magnitudeResponseDb(fs, 20.0), 0.0, 0.05);

    // 4th-order Linkwitz-Riley: (LP2)^2 + (HP2)^2 sums with flat unity magnitude everywhere
    const auto lp = BiquadCoefficients::lowPassButterworth(fs, 60.0);
    const auto hp = BiquadCoefficients::highPassButterworth(fs, 60.0);
    for (double f : {20.0, 40.0, 60.0, 120.0, 1000.0, 10000.0}) {
        const auto hLp = lp.frequencyResponse(fs, f);
        const auto hHp = hp.frequencyResponse(fs, f);
        const auto lr4Sum = (hLp * hLp) + (hHp * hHp);
        EXPECT_NEAR(std::abs(lr4Sum), 1.0, 1e-4);
    }
}
