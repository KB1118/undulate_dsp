#pragma once

#include "undulate/dsp/Types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>

namespace undulate::ipc {

inline constexpr uint64_t kSharedMemoryMagic = 0x554E44554C415445ULL; // "UNDULATE"
inline constexpr uint32_t kSharedMemoryVersion = 2;
inline constexpr size_t kMaxSharedCurvePoints = 256;
inline constexpr size_t kMaxEndpointStrLen = 128;
inline constexpr size_t kMaxEndpointGuidLen = 64;
inline constexpr size_t kMaxSharedEndpoints = 16;

// Unique CLSID for Undulate Audio Processing Object:
// {9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}
inline constexpr char kUndulateApoClsidStrA[] = "{9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}";
inline constexpr wchar_t kUndulateApoClsidStrW[] = L"{9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}";
inline constexpr wchar_t kDefaultSharedMemoryNameW[] = L"Global\\UndulateDspSharedMemoryV2";
inline constexpr wchar_t kLocalFallbackSharedMemoryNameW[] = L"Local\\UndulateDspSharedMemoryV2";
inline constexpr wchar_t kServiceControlPipeNameW[] = L"\\\\.\\pipe\\UndulateServiceControl";

#pragma pack(push, 8)

struct SharedCurvePoint {
    double frequencyHz;
    double gainDb;
};

struct SharedDspConfig {
    uint8_t masterEnabled;
    uint8_t autoEqEnabled;
    uint8_t graphicEqEnabled;
    uint8_t graphicEqPreset;
    uint8_t equalLoudnessEnabled;
    uint8_t bassTunerEnabled;
    uint8_t bassTunerType;
    uint8_t virtualizerEnabled;
    uint8_t reverberationEnabled;
    uint8_t reverberationPreset;
    uint8_t inputGainEnabled;
    uint8_t inputGainAutomatic;
    uint8_t limiterEnabled;
    uint8_t channelBalanceEnabled;
    uint8_t reserved[2];

    uint32_t bufferSize;

    // AutoEq
    float autoEqStrength;
    uint32_t autoEqPointCount;
    SharedCurvePoint autoEqCurve[kMaxSharedCurvePoints];

    // Graphic EQ (9 bands)
    float graphicEqBandsDb[undulate::dsp::kGraphicEqBandCount];

    // Equal Loudness
    float equalLoudnessThresholdDb;
    float equalLoudnessVolumeDb;
    float equalLoudnessStrength;

    // Bass Tuner
    float bassTunerCutoffHz;
    float bassTunerPostGainDb;

    // Virtualizer
    float virtualizerStrength;

    // Input Gain
    float inputGainManualDb;

    // Limiter
    float limiterAttackMs;
    float limiterReleaseMs;
    float limiterRatio;
    float limiterThresholdDb;
    float limiterPostGainDb;

    // Channel Balance
    float channelLeftGainDb;
    float channelRightGainDb;
};

struct SharedRuntimeInfo {
    char activeEndpointId[kMaxEndpointStrLen];
    char activeEndpointName[kMaxEndpointStrLen];
    float windowsVolumeDb;
    float windowsVolumeScalar;
    uint32_t attachedEndpointCount;
    uint8_t serviceRunning;
    uint8_t reserved[3];
};

struct SharedTelemetry {
    float inputPeakDb;
    float outputPeakDb;
    float limiterGainReductionDb;
    float computedAutoInputGainDb;
    uint32_t sampleRate;
    uint32_t bufferSize;
    uint64_t processedFrames;
    uint64_t lastAudioTickMs;
    char activeEndpointGuid[kMaxEndpointGuidLen];
    uint8_t active;
    uint8_t reserved[7];
};

struct SharedEndpointConfigSlot {
    uint8_t valid;
    uint8_t reserved[7];
    char endpointGuid[kMaxEndpointGuidLen];
    SharedDspConfig config;
};

struct SharedConfigTable {
    SharedDspConfig fallbackConfig;
    uint32_t slotCount;
    uint32_t reserved;
    SharedEndpointConfigSlot slots[kMaxSharedEndpoints];
};

struct SharedDspMemory {
    uint64_t magic;
    uint32_t version;
    uint32_t structSize;

    // Sequence lock: odd = writer active, even = consistent snapshot committed.
    std::atomic<uint64_t> configSeq;
    SharedConfigTable configTable;

    std::atomic<uint64_t> runtimeSeq;
    SharedRuntimeInfo runtime;

    std::atomic<uint64_t> telemetrySeq;
    SharedTelemetry telemetry;
};

#pragma pack(pop)

inline void extractNormalizedEndpointGuid(const char* idOrGuid, char* outGuid, size_t outCap) noexcept {
    if (outGuid == nullptr || outCap == 0) return;
    outGuid[0] = '\0';
    if (idOrGuid == nullptr || idOrGuid[0] == '\0') return;

    const char* start = idOrGuid;
    const char* dotBrace = std::strstr(idOrGuid, ".{");
    if (dotBrace != nullptr) {
        start = dotBrace + 1;
    }

    size_t i = 0;
    while (start[i] != '\0' && i + 1 < outCap) {
        outGuid[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(start[i])));
        ++i;
    }
    outGuid[i] = '\0';
}

inline void initializeDefaultSharedConfig(SharedDspConfig& dst) noexcept {
    std::memset(&dst, 0, sizeof(dst));
    dst.masterEnabled = 1;
    dst.bufferSize = 1024;
    dst.autoEqStrength = 1.0f;
    dst.equalLoudnessThresholdDb = -20.0f;
    dst.equalLoudnessVolumeDb = -20.0f;
    dst.equalLoudnessStrength = 1.0f;
    dst.bassTunerCutoffHz = 60.0f;
    dst.inputGainAutomatic = 1;
    dst.limiterAttackMs = 1.0f;
    dst.limiterReleaseMs = 60.0f;
    dst.limiterRatio = 10.0f;
    dst.limiterThresholdDb = -2.0f;
}

inline void fromDspConfig(const undulate::dsp::DspConfig& src, SharedDspConfig& dst) noexcept {
    std::memset(&dst, 0, sizeof(dst));
    dst.masterEnabled = src.masterEnabled ? 1 : 0;
    dst.bufferSize = src.bufferSize;

    dst.autoEqEnabled = src.autoEq.enabled ? 1 : 0;
    dst.autoEqStrength = src.autoEq.strength;
    const size_t count = std::min(src.autoEq.curve.size(), kMaxSharedCurvePoints);
    dst.autoEqPointCount = static_cast<uint32_t>(count);
    for (size_t i = 0; i < count; ++i) {
        dst.autoEqCurve[i].frequencyHz = src.autoEq.curve[i].frequencyHz;
        dst.autoEqCurve[i].gainDb = src.autoEq.curve[i].gainDb;
    }

    dst.graphicEqEnabled = src.graphicEq.enabled ? 1 : 0;
    dst.graphicEqPreset = static_cast<uint8_t>(src.graphicEq.preset);
    for (size_t i = 0; i < undulate::dsp::kGraphicEqBandCount; ++i) {
        dst.graphicEqBandsDb[i] = src.graphicEq.bandGainsDb[i];
    }

    dst.equalLoudnessEnabled = src.equalLoudness.enabled ? 1 : 0;
    dst.equalLoudnessThresholdDb = src.equalLoudness.volumeThresholdDb;
    dst.equalLoudnessVolumeDb = src.equalLoudness.currentVolumeDb;
    dst.equalLoudnessStrength = src.equalLoudness.strength;

    dst.bassTunerEnabled = src.bassTuner.enabled ? 1 : 0;
    dst.bassTunerType = static_cast<uint8_t>(src.bassTuner.type);
    dst.bassTunerCutoffHz = src.bassTuner.cutoffHz;
    dst.bassTunerPostGainDb = src.bassTuner.postGainDb;

    dst.virtualizerEnabled = src.virtualizer.enabled ? 1 : 0;
    dst.virtualizerStrength = src.virtualizer.strength;

    dst.reverberationEnabled = src.reverberation.enabled ? 1 : 0;
    dst.reverberationPreset = static_cast<uint8_t>(src.reverberation.preset);

    dst.inputGainEnabled = src.inputGain.enabled ? 1 : 0;
    dst.inputGainAutomatic = src.inputGain.automatic ? 1 : 0;
    dst.inputGainManualDb = src.inputGain.manualGainDb;

    dst.limiterEnabled = src.limiter.enabled ? 1 : 0;
    dst.limiterAttackMs = src.limiter.attackMs;
    dst.limiterReleaseMs = src.limiter.releaseMs;
    dst.limiterRatio = src.limiter.ratio;
    dst.limiterThresholdDb = src.limiter.thresholdDb;
    dst.limiterPostGainDb = src.limiter.postGainDb;

    dst.channelBalanceEnabled = src.channelBalance.enabled ? 1 : 0;
    dst.channelLeftGainDb = src.channelBalance.leftGainDb;
    dst.channelRightGainDb = src.channelBalance.rightGainDb;
}

inline void toDspConfig(const SharedDspConfig& src, undulate::dsp::DspConfig& dst) {
    dst.masterEnabled = (src.masterEnabled != 0);
    dst.bufferSize = src.bufferSize;

    dst.autoEq.enabled = (src.autoEqEnabled != 0);
    dst.autoEq.strength = src.autoEqStrength;
    const size_t count = std::min<size_t>(src.autoEqPointCount, kMaxSharedCurvePoints);
    dst.autoEq.curve.resize(count);
    for (size_t i = 0; i < count; ++i) {
        dst.autoEq.curve[i].frequencyHz = src.autoEqCurve[i].frequencyHz;
        dst.autoEq.curve[i].gainDb = src.autoEqCurve[i].gainDb;
    }

    dst.graphicEq.enabled = (src.graphicEqEnabled != 0);
    dst.graphicEq.preset = static_cast<undulate::dsp::GraphicEqPreset>(src.graphicEqPreset);
    for (size_t i = 0; i < undulate::dsp::kGraphicEqBandCount; ++i) {
        dst.graphicEq.bandGainsDb[i] = src.graphicEqBandsDb[i];
    }

    dst.equalLoudness.enabled = (src.equalLoudnessEnabled != 0);
    dst.equalLoudness.volumeThresholdDb = src.equalLoudnessThresholdDb;
    dst.equalLoudness.currentVolumeDb = src.equalLoudnessVolumeDb;
    dst.equalLoudness.strength = src.equalLoudnessStrength;

    dst.bassTuner.enabled = (src.bassTunerEnabled != 0);
    dst.bassTuner.type = static_cast<undulate::dsp::BassType>(src.bassTunerType);
    dst.bassTuner.cutoffHz = src.bassTunerCutoffHz;
    dst.bassTuner.postGainDb = src.bassTunerPostGainDb;

    dst.virtualizer.enabled = (src.virtualizerEnabled != 0);
    dst.virtualizer.strength = src.virtualizerStrength;

    dst.reverberation.enabled = (src.reverberationEnabled != 0);
    dst.reverberation.preset = static_cast<undulate::dsp::ReverbPreset>(src.reverberationPreset);

    dst.inputGain.enabled = (src.inputGainEnabled != 0);
    dst.inputGain.automatic = (src.inputGainAutomatic != 0);
    dst.inputGain.manualGainDb = src.inputGainManualDb;

    dst.limiter.enabled = (src.limiterEnabled != 0);
    dst.limiter.attackMs = src.limiterAttackMs;
    dst.limiter.releaseMs = src.limiterReleaseMs;
    dst.limiter.ratio = src.limiterRatio;
    dst.limiter.thresholdDb = src.limiterThresholdDb;
    dst.limiter.postGainDb = src.limiterPostGainDb;

    dst.channelBalance.enabled = (src.channelBalanceEnabled != 0);
    dst.channelBalance.leftGainDb = src.channelLeftGainDb;
    dst.channelBalance.rightGainDb = src.channelRightGainDb;
}

} // namespace undulate::ipc
