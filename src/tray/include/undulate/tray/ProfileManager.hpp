#pragma once

#include "undulate/dsp/DspEngine.hpp"
#include "undulate/dsp/Types.hpp"
#include "undulate/ipc/SharedDspState.hpp"
#include "undulate/ipc/SharedMemoryTransport.hpp"
#include "undulate/tray/AutoEqDatabase.hpp"
#include "undulate/tray/Json.hpp"

#include <array>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace undulate::tray {

struct EqProfile {
    std::string id;
    std::string name;
    std::string source; // "imported" or measurement source
    std::string graphicEqText;
    std::vector<undulate::dsp::FrequencyGainPoint> rawPoints;
    std::vector<undulate::dsp::FrequencyGainPoint> normalizedPoints;
};

struct CustomGeqPreset {
    std::string name;
    std::array<float, undulate::dsp::kGraphicEqBandCount> bandsDb{};
};

struct AppSettings {
    bool launchAtStartup = true;
    std::string themeMode = "dark";   // "dark" | "light"
    std::string openMode = "browser"; // "browser" | "app_window"
    uint16_t port = 48123;
    bool autoSwitchPerDevice = true;
    uint32_t bufferSize = 1024;
};

struct DeviceProfileState {
    std::string deviceId;
    std::string deviceName;
    std::string activeEqProfileId;
    undulate::dsp::DspConfig config;
};

// Persists app settings, imported/AutoEq profiles, custom GEQ presets, and per-device DSP state,
// and synchronizes active config to SharedMemoryTransport.
class ProfileManager {
public:
    bool initialize(const std::filesystem::path& dataDir,
                    const std::filesystem::path& assetsDir,
                    const wchar_t* sharedMemoryName = nullptr);

    const AppSettings& settings() const noexcept { return settings_; }
    void updateSettings(const AppSettings& next, bool syncStartupRegistry = true);

    // Registry startup helper (HKCU\Software\Microsoft\Windows\CurrentVersion\Run)
    static bool isStartupEnabledInRegistry(const wchar_t* valueName = L"Undulate");
    static bool setStartupEnabledInRegistry(bool enable, const std::wstring& exeCommand, const wchar_t* valueName = L"Undulate");

    std::vector<EqProfile> listProfiles() const;
    const EqProfile* findProfile(const std::string& id) const;
    bool importGraphicEqProfile(const std::string& name, const std::string& text,
                                EqProfile& outProfile, std::string& outError);
    bool selectAutoEqModel(const std::string& autoEqId, EqProfile& outProfile, std::string& outError);
    bool removeProfile(const std::string& id);

    std::vector<CustomGeqPreset> listCustomGeqPresets() const;
    void saveCustomGeqPreset(const CustomGeqPreset& preset);
    bool deleteCustomGeqPreset(const std::string& name);

    // Active device & DSP state management
    void onActiveDeviceChanged(const std::string& deviceId, const std::string& deviceName);
    void onWindowsVolumeChanged(float volumeDb);

    DeviceProfileState activeDeviceState() const;
    undulate::dsp::DspConfig activeConfig() const;
    void updateActiveConfig(const undulate::dsp::DspConfig& nextConfig, const std::string* newProfileId = nullptr);
    bool activateProfile(const std::string& profileId);

    AutoEqDatabase& autoEqDb() noexcept { return autoEqDb_; }
    const AutoEqDatabase& autoEqDb() const noexcept { return autoEqDb_; }

    undulate::ipc::SharedTelemetry readTelemetry() const;
    undulate::ipc::SharedRuntimeInfo readRuntimeInfo() const;
    bool ensureGlobalSharedMemorySynced();
    void bypassSharedMemoryForExit();

    json::Value buildStateJson() const;
    json::Value buildCurvePreviewJson() const;

    static json::Value dspConfigToJson(const undulate::dsp::DspConfig& cfg);
    static void applyJsonToDspConfig(const json::Value& j, undulate::dsp::DspConfig& cfg);

private:
    void loadSettings();
    void saveSettings() const;
    void loadProfiles();
    void saveProfileToDisk(const EqProfile& p) const;
    void loadCustomGeqPresets();
    void saveCustomGeqPresets() const;
    void loadDeviceStates();
    void saveDeviceStates() const;
    void pushActiveConfigToSharedMemory();

    static std::string makeSafeId(const std::string& raw);

    mutable std::mutex mutex_;
    std::filesystem::path dataDir_;
    std::filesystem::path profilesDir_;

    AppSettings settings_;
    std::vector<EqProfile> profiles_;
    std::vector<CustomGeqPreset> customGeqPresets_;
    std::unordered_map<std::string, DeviceProfileState> deviceStates_;

    std::string activeDeviceId_ = "default";
    std::string activeDeviceName_ = "Default Audio Device";
    float currentWindowsVolumeDb_ = -20.0f;
    float computedAutoInputGainDb_ = 0.0f;

    AutoEqDatabase autoEqDb_;
    undulate::ipc::SharedMemoryTransport sharedMem_;
    undulate::dsp::DspEngine previewEngine_;
};

} // namespace undulate::tray
