#include "TestFramework.hpp"
#include "undulate/dsp/AutoEqConvolver.hpp"
#include "undulate/dsp/GraphicEqParser.hpp"
#include "undulate/dsp/GraphicEqualizer.hpp"
#include "undulate/dsp/Types.hpp"

#include <cmath>
#include <fstream>
#include <sstream>
#include <vector>

using namespace undulate::dsp;

namespace {

double measureSineGainDb(double sampleRate, double freqHz,
                         const std::function<void(float*, float*, size_t)>& fn) {
    constexpr size_t totalFrames = 24000;
    constexpr size_t measureStart = 12000;
    std::vector<float> left(totalFrames);
    std::vector<float> right(totalFrames);

    for (size_t i = 0; i < totalFrames; ++i) {
        const float s = 0.25f * static_cast<float>(std::sin(kTwoPi * freqHz * static_cast<double>(i) / sampleRate));
        left[i] = s;
        right[i] = s;
    }

    fn(left.data(), right.data(), totalFrames);

    double sumSq = 0.0;
    for (size_t i = measureStart; i < totalFrames; ++i) {
        sumSq += static_cast<double>(left[i]) * left[i];
    }
    const double rmsOut = std::sqrt(sumSq / static_cast<double>(totalFrames - measureStart));
    const double rmsIn = 0.25 / std::sqrt(2.0);
    return 20.0 * std::log10(rmsOut / rmsIn);
}

} // namespace

UNDULATE_TEST(AutoEqConvolverMatchesSquigCurve) {
    std::ifstream file("squig link example.txt");
    EXPECT_TRUE(file.is_open());
    std::ostringstream ss;
    ss << file.rdbuf();
    const auto parsed = GraphicEqParser::parse(ss.str(), true);
    EXPECT_TRUE(parsed.success);

    AutoEqConvolver convolver;
    convolver.prepare(48000.0, 1024);
    AutoEqConfig cfg;
    cfg.enabled = true;
    cfg.strength = 1.0f;
    cfg.curve = parsed.normalizedPoints;
    convolver.setConfig(cfg);

    for (double f : {100.0, 500.0, 1000.0, 2618.0, 12821.0}) {
        convolver.reset();
        const double measuredDb = measureSineGainDb(48000.0, f, [&](float* l, float* r, size_t n) {
            // Process in realistic non-power-of-two WASAPI chunks (480 samples)
            size_t off = 0;
            while (off < n) {
                const size_t chunk = std::min<size_t>(480, n - off);
                convolver.process(l + off, r + off, chunk);
                off += chunk;
            }
        });
        const double expectedDb = convolver.evaluateTargetDb(f);
        EXPECT_NEAR(measuredDb, expectedDb, 0.5);
    }
}

UNDULATE_TEST(GraphicEqualizerAppliesPresetsAndCustomBands) {
    GraphicEqualizer geq;
    geq.prepare(48000.0);

    GraphicEqConfig cfg;
    cfg.enabled = true;
    cfg.preset = GraphicEqPreset::Custom;
    cfg.bandGainsDb = {0.0f, 0.0f, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f}; // +5 dB at 1 kHz
    geq.setConfig(cfg);

    const double gain1k = measureSineGainDb(48000.0, 1000.0, [&](float* l, float* r, size_t n) {
        geq.process(l, r, n);
    });
    EXPECT_NEAR(gain1k, 5.0, 0.25);

    // Preset verification
    cfg.preset = GraphicEqPreset::BassBoost;
    geq.setConfig(cfg);
    EXPECT_TRUE(geq.magnitudeResponseDb(63.0) > 4.5);
    EXPECT_NEAR(geq.magnitudeResponseDb(8000.0), 0.0, 0.2);
}
