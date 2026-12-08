#include "TestFramework.hpp"
#include "WavIo.hpp"
#include "undulate/dsp/DspEngine.hpp"
#include "undulate/dsp/GraphicEqParser.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

using namespace undulate::dsp;

UNDULATE_TEST(DspEngineFullChainInterleavedAndWavVerification) {
    std::ifstream file("squig link example.txt");
    EXPECT_TRUE(file.is_open());
    std::ostringstream ss;
    ss << file.rdbuf();
    const auto parsed = GraphicEqParser::parse(ss.str(), true);
    EXPECT_TRUE(parsed.success);

    DspEngine engine;
    engine.prepare(48000.0, 2048);

    DspConfig cfg;
    cfg.masterEnabled = true;
    cfg.bufferSize = 1024;
    cfg.autoEq = {true, 1.0f, parsed.normalizedPoints};
    cfg.graphicEq.enabled = true;
    cfg.graphicEq.preset = GraphicEqPreset::VShaped;
    cfg.equalLoudness = {true, -20.0f, -35.0f, 1.0f};
    cfg.bassTuner = {true, BassType::TransientCompressor, 60.0f, 2.0f};
    cfg.virtualizer = {true, 0.35f};
    cfg.reverberation = {true, ReverbPreset::SmallRoom};
    cfg.inputGain = {true, true, 0.0f};
    cfg.limiter = {true, 1.0f, 60.0f, 10.0f, -2.0f, 0.0f};
    cfg.channelBalance = {true, 0.0f, -1.0f};
    engine.setConfig(cfg);

    // Automatic input gain must be negative to compensate for combined AutoEq + VShaped + BassTuner boosts
    EXPECT_TRUE(engine.telemetry().computedAutoInputGainDb < -5.0f);

    // Generate 1 second logarithmic sine sweep (20 Hz -> 20 kHz) and process in 480-frame interleaved blocks
    constexpr uint32_t sampleRate = 48000;
    constexpr size_t totalFrames = 48000;
    std::vector<float> interleaved(totalFrames * 2);
    for (size_t i = 0; i < totalFrames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        const double phase = kTwoPi * 20.0 * (std::pow(1000.0, t) - 1.0) / std::log(1000.0);
        const float sample = 0.5f * static_cast<float>(std::sin(phase));
        interleaved[i * 2] = sample;
        interleaved[i * 2 + 1] = sample;
    }

    size_t offset = 0;
    while (offset < totalFrames) {
        const size_t chunk = std::min<size_t>(480, totalFrames - offset);
        engine.processInterleaved(interleaved.data() + offset * 2, chunk, 2);
        offset += chunk;
    }

    std::vector<float> left(totalFrames), right(totalFrames);
    for (size_t i = 0; i < totalFrames; ++i) {
        left[i] = interleaved[i * 2];
        right[i] = interleaved[i * 2 + 1];
        EXPECT_FALSE(std::isnan(left[i]));
        EXPECT_FALSE(std::isnan(right[i]));
        EXPECT_TRUE(std::abs(left[i]) <= 1.0f);
        EXPECT_TRUE(std::abs(right[i]) <= 1.0f);
    }

    std::filesystem::create_directories("tests/output");
    const std::string wavPath = "tests/output/sweep_processed.wav";
    undulate::test::writeFloatWavStereo(wavPath, sampleRate, left, right);
    const auto roundTrip = undulate::test::readFloatWavStereo(wavPath);
    EXPECT_TRUE(roundTrip.sampleRate == sampleRate);
    EXPECT_TRUE(roundTrip.left.size() == totalFrames);

    // Verify sample rate switching + master bypass
    cfg.masterEnabled = false;
    engine.prepare(96000.0, 2048);
    engine.setConfig(cfg);
    EXPECT_TRUE(engine.telemetry().sampleRate == 96000);
    EXPECT_FALSE(engine.telemetry().active);
}
