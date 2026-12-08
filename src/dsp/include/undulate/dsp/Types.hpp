#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace undulate::dsp {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;
inline constexpr size_t kGraphicEqBandCount = 9;
inline constexpr size_t kAutoEqStandardBandCount = 127;

inline constexpr std::array<double, kGraphicEqBandCount> kGraphicEqCenterFrequencies = {
    63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0
};

inline float dbToLinear(float db) noexcept {
    if (db <= -120.0f) {
        return 0.0f;
    }
    return std::pow(10.0f, db / 20.0f);
}

inline double dbToLinear(double db) noexcept {
    if (db <= -120.0) {
        return 0.0;
    }
    return std::pow(10.0, db / 20.0);
}

inline float linearToDb(float linear) noexcept {
    constexpr float kFloor = 1e-6f;
    return 20.0f * std::log10(std::max(std::abs(linear), kFloor));
}

class SmoothedValue {
public:
    void prepare(double sampleRate, double rampSeconds = 0.015) noexcept {
        sampleRate_ = std::max(sampleRate, 1.0);
        const double totalSamples = std::max(1.0, rampSeconds * sampleRate_);
        coeff_ = 1.0f - static_cast<float>(std::exp(-1.0 / totalSamples));
    }

    void reset(float value) noexcept {
        current_ = value;
        target_ = value;
    }

    void setTarget(float target) noexcept {
        target_ = target;
    }

    float next() noexcept {
        current_ += coeff_ * (target_ - current_);
        if (std::abs(target_ - current_) < 1e-7f) {
            current_ = target_;
        }
        return current_;
    }

    float current() const noexcept { return current_; }
    float target() const noexcept { return target_; }
    bool isSmoothing() const noexcept { return current_ != target_; }

private:
    double sampleRate_ = 48000.0;
    float coeff_ = 0.01f;
    float current_ = 0.0f;
    float target_ = 0.0f;
};

struct FrequencyGainPoint {
    double frequencyHz = 0.0;
    double gainDb = 0.0;
};

enum class GraphicEqPreset : uint8_t {
    Flat = 0,
    Dark,
    Bright,
    BassBoost,
    BassReduction,
    TrebleBoost,
    TrebleReduction,
    VocalBoost,
    MShaped,
    UShaped,
    VShaped,
    WShaped,
    Custom
};

enum class BassType : uint8_t {
    Natural = 0,
    TransientCompressor,
    SustainCompressor
};

enum class ReverbPreset : uint8_t {
    SmallRoom = 0,
    MediumRoom,
    LargeRoom,
    MediumHall,
    LargeHall,
    Plate
};

struct AutoEqConfig {
    bool enabled = false;
    float strength = 1.0f; // 0.0 .. 1.0
    std::vector<FrequencyGainPoint> curve;
};

struct GraphicEqConfig {
    bool enabled = false;
    GraphicEqPreset preset = GraphicEqPreset::Flat;
    std::array<float, kGraphicEqBandCount> bandGainsDb{}; // -12 .. +12 dB (UI default +/-7.5 dB)
};

struct EqualLoudnessConfig {
    bool enabled = false;
    float volumeThresholdDb = -20.0f; // -40 .. 0 dB
    float currentVolumeDb = -20.0f;   // -60 .. 0 dB (linked to Windows volume)
    float strength = 1.0f;            // 0.0 .. 1.0
};

struct BassTunerConfig {
    bool enabled = false;
    BassType type = BassType::Natural;
    float cutoffHz = 60.0f;   // 20 .. 200 Hz
    float postGainDb = 0.0f;  // -15 .. +15 dB
};

struct VirtualizerConfig {
    bool enabled = false;
    float strength = 0.0f; // 0.0 .. 1.0
};

struct ReverberationConfig {
    bool enabled = false;
    ReverbPreset preset = ReverbPreset::SmallRoom;
};

struct InputGainConfig {
    bool enabled = false;
    bool automatic = true;
    float manualGainDb = 0.0f; // -30 .. 0 dB
};

struct LimiterConfig {
    bool enabled = false;
    float attackMs = 1.0f;     // 0.1 .. 50 ms
    float releaseMs = 60.0f;   // 10 .. 500 ms
    float ratio = 10.0f;       // 1.0 .. 20.0
    float thresholdDb = -2.0f; // -30 .. 0 dB
    float postGainDb = 0.0f;   // -12 .. +12 dB
};

struct ChannelBalanceConfig {
    bool enabled = false;
    float leftGainDb = 0.0f;  // -24 .. 0 dB
    float rightGainDb = 0.0f; // -24 .. 0 dB
};

struct DspConfig {
    bool masterEnabled = true;
    uint32_t bufferSize = 1024; // 512, 1024, 2048, 4096
    AutoEqConfig autoEq;
    GraphicEqConfig graphicEq;
    EqualLoudnessConfig equalLoudness;
    BassTunerConfig bassTuner;
    VirtualizerConfig virtualizer;
    ReverberationConfig reverberation;
    InputGainConfig inputGain;
    LimiterConfig limiter;
    ChannelBalanceConfig channelBalance;
};

struct DspTelemetry {
    float inputPeakDb = -120.0f;
    float outputPeakDb = -120.0f;
    float limiterGainReductionDb = 0.0f;
    float computedAutoInputGainDb = 0.0f;
    uint32_t sampleRate = 48000;
    uint32_t bufferSize = 1024;
    bool active = false;
};

} // namespace undulate::dsp
