#pragma once

#include "undulate/dsp/AutoEqConvolver.hpp"
#include "undulate/dsp/BassTuner.hpp"
#include "undulate/dsp/EqualLoudness.hpp"
#include "undulate/dsp/GainControls.hpp"
#include "undulate/dsp/GraphicEqualizer.hpp"
#include "undulate/dsp/Limiter.hpp"
#include "undulate/dsp/Reverberation.hpp"
#include "undulate/dsp/Types.hpp"
#include "undulate/dsp/Virtualizer.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace undulate::dsp {

// Complete Undulate stereo/multichannel real-time DSP pipeline.
// All heap memory is pre-allocated in prepare(); process() and processInterleaved() are allocation-free.
class DspEngine {
public:
    void prepare(double sampleRate, size_t maxBlockSize = 4096);
    void reset();

    void setConfig(const DspConfig& config);
    void updateEqualLoudnessVolume(float volumeDb);
    const DspConfig& config() const noexcept { return config_; }
    DspTelemetry telemetry() const noexcept { return telemetry_; }

    // Computes combined positive peak boost across active EQ/tone stages for auto input attenuation.
    double computeRequiredAutoAttenuationDb() const noexcept;

    void process(float* left, float* right, size_t numFrames);
    void processInterleaved(float* interleaved, size_t numFrames, uint32_t numChannels);

    // Expose individual stages for inspection/testing
    const AutoEqConvolver& autoEq() const noexcept { return autoEq_; }
    const GraphicEqualizer& graphicEq() const noexcept { return graphicEq_; }
    const EqualLoudness& equalLoudness() const noexcept { return equalLoudness_; }
    bool isMasterSmoothing() const noexcept { return masterMix_.isSmoothing(); }

private:
    double sampleRate_ = 48000.0;
    size_t maxBlockSize_ = 4096;
    DspConfig config_;
    DspTelemetry telemetry_;

    InputGain inputGain_;
    AutoEqConvolver autoEq_;
    GraphicEqualizer graphicEq_;
    EqualLoudness equalLoudness_;
    BassTuner bassTuner_;
    Virtualizer virtualizer_;
    Reverberation reverberation_;
    Limiter limiter_;
    ChannelBalance channelBalance_;

    SmoothedValue masterMix_;

    // Pre-allocated scratch buffers (never resized in process calls unless block > maxBlockSize)
    std::vector<float> dryLeft_;
    std::vector<float> dryRight_;
    std::vector<float> workLeft_;
    std::vector<float> workRight_;
};

} // namespace undulate::dsp
