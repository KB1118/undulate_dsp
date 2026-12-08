#pragma once

#include "undulate/dsp/Types.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace undulate::dsp {

// Stereo Freeverb-style Schroeder/FDN reverb with 6 room/hall/plate presets.
class Reverberation {
public:
    void prepare(double sampleRate);
    void reset();

    void setConfig(const ReverberationConfig& config);
    const ReverberationConfig& config() const noexcept { return config_; }

    void process(float* left, float* right, size_t numFrames);

private:
    struct CombFilter {
        std::vector<float> buffer;
        size_t idx = 0;
        float filterStore = 0.0f;

        void init(size_t size) {
            buffer.assign(size, 0.0f);
            idx = 0;
            filterStore = 0.0f;
        }
        void clear() {
            std::fill(buffer.begin(), buffer.end(), 0.0f);
            idx = 0;
            filterStore = 0.0f;
        }
        float process(float input, float feedback, float damp1, float damp2) noexcept {
            const float output = buffer[idx];
            filterStore = output * damp2 + filterStore * damp1;
            buffer[idx] = input + filterStore * feedback;
            if (++idx >= buffer.size()) {
                idx = 0;
            }
            return output;
        }
    };

    struct AllpassFilter {
        std::vector<float> buffer;
        size_t idx = 0;

        void init(size_t size) {
            buffer.assign(size, 0.0f);
            idx = 0;
        }
        void clear() {
            std::fill(buffer.begin(), buffer.end(), 0.0f);
            idx = 0;
        }
        float process(float input) noexcept {
            const float bufout = buffer[idx];
            const float output = -input + bufout;
            buffer[idx] = input + bufout * 0.5f;
            if (++idx >= buffer.size()) {
                idx = 0;
            }
            return output;
        }
    };

    void updatePresetParameters();

    double sampleRate_ = 48000.0;
    ReverberationConfig config_;

    static constexpr size_t kNumCombs = 8;
    static constexpr size_t kNumAllpasses = 4;

    std::array<CombFilter, kNumCombs> combsL_;
    std::array<CombFilter, kNumCombs> combsR_;
    std::array<AllpassFilter, kNumAllpasses> allpassL_;
    std::array<AllpassFilter, kNumAllpasses> allpassR_;

    float roomFeedback_ = 0.72f;
    float damp1_ = 0.35f;
    float damp2_ = 0.65f;
    float wetLevel_ = 0.14f;
    float dryLevel_ = 0.92f;
    float stereoWidth_ = 0.85f;

    SmoothedValue wetMix_;
};

} // namespace undulate::dsp
