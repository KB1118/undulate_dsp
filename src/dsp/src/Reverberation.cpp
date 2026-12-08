#include "undulate/dsp/Reverberation.hpp"

#include <algorithm>
#include <cmath>

namespace undulate::dsp {

void Reverberation::prepare(double sampleRate) {
    sampleRate_ = std::max(sampleRate, 8000.0);
    const double scale = sampleRate_ / 44100.0;

    static constexpr std::array<size_t, kNumCombs> kCombTunings = {
        1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617
    };
    static constexpr std::array<size_t, kNumAllpasses> kAllpassTunings = {
        556, 441, 341, 225
    };
    const size_t stereoSpread = static_cast<size_t>(std::round(23.0 * scale));

    for (size_t i = 0; i < kNumCombs; ++i) {
        const size_t lenL = std::max<size_t>(16, static_cast<size_t>(std::round(kCombTunings[i] * scale)));
        combsL_[i].init(lenL);
        combsR_[i].init(lenL + stereoSpread);
    }
    for (size_t i = 0; i < kNumAllpasses; ++i) {
        const size_t lenL = std::max<size_t>(8, static_cast<size_t>(std::round(kAllpassTunings[i] * scale)));
        allpassL_[i].init(lenL);
        allpassR_[i].init(lenL + stereoSpread);
    }

    wetMix_.prepare(sampleRate_, 0.020);
    wetMix_.reset(config_.enabled ? 1.0f : 0.0f);
    updatePresetParameters();
}

void Reverberation::reset() {
    for (auto& c : combsL_) c.clear();
    for (auto& c : combsR_) c.clear();
    for (auto& a : allpassL_) a.clear();
    for (auto& a : allpassR_) a.clear();
}

void Reverberation::setConfig(const ReverberationConfig& config) {
    config_ = config;
    wetMix_.setTarget(config_.enabled ? 1.0f : 0.0f);
    updatePresetParameters();
}

void Reverberation::updatePresetParameters() {
    switch (config_.preset) {
    case ReverbPreset::SmallRoom:
        roomFeedback_ = 0.62f;
        damp1_ = 0.48f;
        wetLevel_ = 0.12f;
        dryLevel_ = 0.94f;
        stereoWidth_ = 0.70f;
        break;
    case ReverbPreset::MediumRoom:
        roomFeedback_ = 0.72f;
        damp1_ = 0.38f;
        wetLevel_ = 0.16f;
        dryLevel_ = 0.92f;
        stereoWidth_ = 0.80f;
        break;
    case ReverbPreset::LargeRoom:
        roomFeedback_ = 0.80f;
        damp1_ = 0.32f;
        wetLevel_ = 0.20f;
        dryLevel_ = 0.90f;
        stereoWidth_ = 0.90f;
        break;
    case ReverbPreset::MediumHall:
        roomFeedback_ = 0.85f;
        damp1_ = 0.28f;
        wetLevel_ = 0.22f;
        dryLevel_ = 0.88f;
        stereoWidth_ = 0.95f;
        break;
    case ReverbPreset::LargeHall:
        roomFeedback_ = 0.90f;
        damp1_ = 0.22f;
        wetLevel_ = 0.26f;
        dryLevel_ = 0.86f;
        stereoWidth_ = 1.00f;
        break;
    case ReverbPreset::Plate:
        roomFeedback_ = 0.83f;
        damp1_ = 0.12f; // Brighter reflective plate
        wetLevel_ = 0.20f;
        dryLevel_ = 0.90f;
        stereoWidth_ = 0.95f;
        break;
    }
    damp2_ = 1.0f - damp1_;
}

void Reverberation::process(float* left, float* right, size_t numFrames) {
    if (!config_.enabled && !wetMix_.isSmoothing()) {
        return;
    }

    const float wet1 = wetLevel_ * (stereoWidth_ * 0.5f + 0.5f) * 0.015f;
    const float wet2 = wetLevel_ * ((1.0f - stereoWidth_) * 0.5f) * 0.015f;

    for (size_t i = 0; i < numFrames; ++i) {
        const float dryL = left[i];
        const float dryR = right[i];
        const float monoIn = (dryL + dryR) * 0.5f;

        float outL = 0.0f;
        float outR = 0.0f;
        for (size_t c = 0; c < kNumCombs; ++c) {
            outL += combsL_[c].process(monoIn, roomFeedback_, damp1_, damp2_);
            outR += combsR_[c].process(monoIn, roomFeedback_, damp1_, damp2_);
        }

        for (size_t a = 0; a < kNumAllpasses; ++a) {
            outL = allpassL_[a].process(outL);
            outR = allpassR_[a].process(outR);
        }

        const float wetL = outL * wet1 + outR * wet2 + dryL * dryLevel_;
        const float wetR = outR * wet1 + outL * wet2 + dryR * dryLevel_;

        const float mix = wetMix_.next();
        left[i] = dryL + mix * (wetL - dryL);
        right[i] = dryR + mix * (wetR - dryR);
    }
}

} // namespace undulate::dsp
