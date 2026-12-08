#include "TestFramework.hpp"
#include "undulate/dsp/BassTuner.hpp"
#include "undulate/dsp/EqualLoudness.hpp"
#include "undulate/dsp/GainControls.hpp"
#include "undulate/dsp/Limiter.hpp"
#include "undulate/dsp/Reverberation.hpp"
#include "undulate/dsp/Types.hpp"
#include "undulate/dsp/Virtualizer.hpp"

#include <cmath>
#include <vector>

using namespace undulate::dsp;

UNDULATE_TEST(EqualLoudnessIso226Behavior) {
    // At 1 kHz, ISO 226 SPL equals phon level identically.
    EXPECT_NEAR(EqualLoudness::iso226SplDb(1000.0, 40.0), 40.0, 0.05);
    EXPECT_NEAR(EqualLoudness::iso226SplDb(1000.0, 80.0), 80.0, 0.05);

    EqualLoudness eq;
    eq.prepare(48000.0);

    EqualLoudnessConfig cfg;
    cfg.enabled = true;
    cfg.volumeThresholdDb = -20.0f;
    cfg.currentVolumeDb = -20.0f;
    eq.setConfig(cfg);
    EXPECT_NEAR(eq.evaluateCurveDb(1000.0), 0.0, 1e-6);

    // Dropping volume below threshold should keep sub-bass near 0 dB and dip midrange (~1-3 kHz)
    cfg.currentVolumeDb = -45.0f;
    eq.setConfig(cfg);
    EXPECT_TRUE(eq.evaluateCurveDb(1500.0) < -5.0);
    EXPECT_TRUE(eq.evaluateCurveDb(50.0) > eq.evaluateCurveDb(1500.0));
}

UNDULATE_TEST(BassTunerModesProcessSubBass) {
    BassTuner tuner;
    tuner.prepare(48000.0);

    BassTunerConfig cfg;
    cfg.enabled = true;
    cfg.type = BassType::Natural;
    cfg.cutoffHz = 60.0f;
    cfg.postGainDb = 6.0f;
    tuner.setConfig(cfg);

    // 25 Hz sub-bass should be boosted ~+6 dB, while 1000 Hz stays at 0 dB
    std::vector<float> l(16000), r(16000);
    for (size_t i = 0; i < l.size(); ++i) {
        const float s = 0.2f * static_cast<float>(std::sin(kTwoPi * 25.0 * i / 48000.0));
        l[i] = s;
        r[i] = s;
    }
    tuner.process(l.data(), r.data(), l.size());
    float peak25 = 0.0f;
    for (size_t i = 8000; i < l.size(); ++i) peak25 = std::max(peak25, std::abs(l[i]));
    EXPECT_NEAR(peak25 / 0.2f, dbToLinear(6.0f), 0.1);

    tuner.reset();
    for (size_t i = 0; i < l.size(); ++i) {
        const float s = 0.2f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / 48000.0));
        l[i] = s;
        r[i] = s;
    }
    tuner.process(l.data(), r.data(), l.size());
    float peak1k = 0.0f;
    for (size_t i = 8000; i < l.size(); ++i) peak1k = std::max(peak1k, std::abs(l[i]));
    EXPECT_NEAR(peak1k / 0.2f, 1.0, 0.02);

    // Transient & sustain modes must remain finite and bounded
    for (auto mode : {BassType::TransientCompressor, BassType::SustainCompressor}) {
        cfg.type = mode;
        tuner.setConfig(cfg);
        tuner.reset();
        for (size_t i = 0; i < l.size(); ++i) {
            l[i] = (i < 500) ? 0.5f * static_cast<float>(std::sin(kTwoPi * 45.0 * i / 48000.0)) : 0.15f;
            r[i] = l[i];
        }
        tuner.process(l.data(), r.data(), l.size());
        for (float v : l) {
            EXPECT_FALSE(std::isnan(v));
            EXPECT_TRUE(std::abs(v) < 2.0f);
        }
    }
}

UNDULATE_TEST(VirtualizerReverbLimiterAndBalance) {
    Virtualizer virt;
    virt.prepare(48000.0);
    virt.setConfig({true, 0.8f});
    std::vector<float> l(2048, 0.0f), r(2048, 0.0f);
    for (size_t i = 0; i < l.size(); ++i) {
        l[i] = 0.4f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / 48000.0));
        r[i] = 0.1f * static_cast<float>(std::sin(kTwoPi * 1000.0 * i / 48000.0));
    }
    virt.process(l.data(), r.data(), l.size());
    EXPECT_FALSE(std::isnan(l.back()));

    // Reverb: LargeHall tail energy after impulse > SmallRoom tail energy
    auto measureReverbTail = [](ReverbPreset preset) {
        Reverberation rev;
        rev.prepare(48000.0);
        rev.setConfig({true, preset});
        std::vector<float> rl(24000, 0.0f), rr(24000, 0.0f);
        rl[0] = 1.0f;
        rr[0] = 1.0f;
        rev.process(rl.data(), rr.data(), rl.size());
        double energy = 0.0;
        for (size_t i = 12000; i < rl.size(); ++i) {
            energy += rl[i] * rl[i];
        }
        return energy;
    };
    EXPECT_TRUE(measureReverbTail(ReverbPreset::LargeHall) > measureReverbTail(ReverbPreset::SmallRoom));

    // Limiter
    Limiter lim;
    lim.prepare(48000.0);
    lim.setConfig({true, 0.5f, 50.0f, 10.0f, -6.0f, 0.0f});
    std::vector<float> ll(4800, 0.9f), lr(4800, 0.9f);
    lim.process(ll.data(), lr.data(), ll.size());
    EXPECT_TRUE(std::abs(ll.back()) < 0.65f);
    EXPECT_TRUE(lim.lastGainReductionDb() > 2.0f);

    // Channel balance
    ChannelBalance bal;
    bal.prepare(48000.0);
    bal.setConfig({true, -6.0f, 0.0f});
    std::vector<float> bl(4096, 1.0f), br(4096, 1.0f);
    bal.process(bl.data(), br.data(), bl.size());
    EXPECT_NEAR(bl.back(), dbToLinear(-6.0f), 0.01);
    EXPECT_NEAR(br.back(), 1.0f, 0.01);
}
