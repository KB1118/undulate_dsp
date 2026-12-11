#include "undulate/tray/ProfileManager.hpp"
#include "undulate/dsp/GraphicEqParser.hpp"
#include "undulate/dsp/GraphicEqualizer.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace undulate::tray {

namespace {

constexpr wchar_t kRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::string readFileText(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void writeFileText(const std::filesystem::path& p, const std::string& content) {
    std::ofstream out(p, std::ios::binary);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string geqPresetToString(undulate::dsp::GraphicEqPreset p) {
    using P = undulate::dsp::GraphicEqPreset;
    switch (p) {
    case P::Flat: return "flat";
    case P::Dark: return "dark";
    case P::Bright: return "bright";
    case P::BassBoost: return "bass_boost";
    case P::BassReduction: return "bass_reduction";
    case P::TrebleBoost: return "treble_boost";
    case P::TrebleReduction: return "treble_reduction";
    case P::VocalBoost: return "vocal_boost";
    case P::MShaped: return "m_shaped";
    case P::UShaped: return "u_shaped";
    case P::VShaped: return "v_shaped";
    case P::WShaped: return "w_shaped";
    case P::Custom: return "custom";
    default: return "flat";
    }
}

undulate::dsp::GraphicEqPreset geqPresetFromString(const std::string& s) {
    using P = undulate::dsp::GraphicEqPreset;
    if (s == "dark") return P::Dark;
    if (s == "bright") return P::Bright;
    if (s == "bass_boost") return P::BassBoost;
    if (s == "bass_reduction") return P::BassReduction;
    if (s == "treble_boost") return P::TrebleBoost;
    if (s == "treble_reduction") return P::TrebleReduction;
    if (s == "vocal_boost") return P::VocalBoost;
    if (s == "m_shaped") return P::MShaped;
    if (s == "u_shaped") return P::UShaped;
    if (s == "v_shaped") return P::VShaped;
    if (s == "w_shaped") return P::WShaped;
    if (s == "custom") return P::Custom;
    return P::Flat;
}

std::string bassTypeToString(undulate::dsp::BassType t) {
    using B = undulate::dsp::BassType;
    switch (t) {
    case B::TransientCompressor: return "transient_compressor";
    case B::SustainCompressor: return "sustain_compressor";
    case B::Natural:
    default: return "natural";
    }
}

undulate::dsp::BassType bassTypeFromString(const std::string& s) {
    using B = undulate::dsp::BassType;
    if (s == "transient_compressor") return B::TransientCompressor;
    if (s == "sustain_compressor") return B::SustainCompressor;
    return B::Natural;
}

std::string reverbPresetToString(undulate::dsp::ReverbPreset r) {
    using R = undulate::dsp::ReverbPreset;
    switch (r) {
    case R::MediumRoom: return "medium_room";
    case R::LargeRoom: return "large_room";
    case R::MediumHall: return "medium_hall";
    case R::LargeHall: return "large_hall";
    case R::Plate: return "plate";
    case R::SmallRoom:
    default: return "small_room";
    }
}

undulate::dsp::ReverbPreset reverbPresetFromString(const std::string& s) {
    using R = undulate::dsp::ReverbPreset;
    if (s == "medium_room") return R::MediumRoom;
    if (s == "large_room") return R::LargeRoom;
    if (s == "medium_hall") return R::MediumHall;
    if (s == "large_hall") return R::LargeHall;
    if (s == "plate") return R::Plate;
    return R::SmallRoom;
}

} // namespace

bool ProfileManager::isStartupEnabledInRegistry(const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD bytes = 0;
    const LONG rc = RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &bytes);
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && bytes > sizeof(wchar_t);
}

bool ProfileManager::setStartupEnabledInRegistry(bool enable, const std::wstring& exeCommand, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    LONG rc = ERROR_SUCCESS;
    if (enable) {
        const DWORD bytes = static_cast<DWORD>((exeCommand.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(hKey, valueName, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(exeCommand.c_str()), bytes);
    } else {
        rc = RegDeleteValueW(hKey, valueName);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

std::string ProfileManager::makeSafeId(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '-' || c == '_') {
            out.push_back(static_cast<char>(std::tolower(c)));
        } else if (c == ' ' || c == '.') {
            if (out.empty() || out.back() != '_') out.push_back('_');
        }
    }
    if (out.empty()) out = "profile";
    uint64_t h = 2166136261U;
    for (unsigned char c : raw) {
        h ^= c;
        h *= 16777619U;
    }
    char suffix[16]{};
    std::snprintf(suffix, sizeof(suffix), "_%06llx", static_cast<unsigned long long>(h & 0xFFFFFFULL));
    return out.substr(0, 48) + suffix;
}

bool ProfileManager::initialize(
    const std::filesystem::path& dataDir,
    const std::filesystem::path& assetsDir,
    const wchar_t* sharedMemoryName) {
    std::lock_guard<std::mutex> lock(mutex_);
    dataDir_ = dataDir;
    profilesDir_ = dataDir_ / "profiles";

    std::error_code ec;
    std::filesystem::create_directories(dataDir_, ec);
    std::filesystem::create_directories(profilesDir_, ec);

    sharedMem_.openOrCreate(sharedMemoryName, true);
    previewEngine_.prepare(48000.0, 1024);
    autoEqDb_.load(assetsDir, dataDir_ / "autoeq_cache");

    loadSettings();
    loadProfiles();
    loadCustomGeqPresets();
    loadDeviceStates();

    if (!deviceStates_.contains(activeDeviceId_)) {
        DeviceProfileState def;
        def.deviceId = activeDeviceId_;
        def.deviceName = activeDeviceName_;
        def.config.bufferSize = settings_.bufferSize;
        def.config.inputGain.enabled = true;
        def.config.inputGain.automatic = true;
        deviceStates_[activeDeviceId_] = std::move(def);
    }

    pushActiveConfigToSharedMemory();
    return true;
}

void ProfileManager::loadSettings() {
    const auto text = readFileText(dataDir_ / "settings.json");
    json::Value root;
    if (!text.empty() && json::parse(text, root) && root.isObject()) {
        settings_.launchAtStartup = root.getBool("launchAtStartup", true);
        settings_.themeMode = root.getString("themeMode", "dark");
        settings_.openMode = root.getString("openMode", "browser");
        settings_.port = static_cast<uint16_t>(std::clamp(root.getNumber("port", 48123.0), 1024.0, 65535.0));
        settings_.autoSwitchPerDevice = root.getBool("autoSwitchPerDevice", true);
        settings_.bufferSize = static_cast<uint32_t>(root.getNumber("bufferSize", 1024.0));
    } else {
        saveSettings();
    }
}

void ProfileManager::saveSettings() const {
    json::Object obj;
    obj["launchAtStartup"] = settings_.launchAtStartup;
    obj["themeMode"] = settings_.themeMode;
    obj["openMode"] = settings_.openMode;
    obj["port"] = static_cast<double>(settings_.port);
    obj["autoSwitchPerDevice"] = settings_.autoSwitchPerDevice;
    obj["bufferSize"] = static_cast<double>(settings_.bufferSize);
    writeFileText(dataDir_ / "settings.json", json::Value(obj).dump(true));
}

void ProfileManager::updateSettings(const AppSettings& next, bool syncStartupRegistry) {
    std::lock_guard<std::mutex> lock(mutex_);
    settings_ = next;
    if (settings_.themeMode != "light" && settings_.themeMode != "dark") {
        settings_.themeMode = "dark";
    }
    if (settings_.openMode != "app_window" && settings_.openMode != "browser") {
        settings_.openMode = "browser";
    }
    settings_.bufferSize = static_cast<uint32_t>(
        undulate::dsp::Fft::nextPowerOfTwo(std::clamp<size_t>(settings_.bufferSize, 512, 4096)));

    if (syncStartupRegistry) {
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            setStartupEnabledInRegistry(settings_.launchAtStartup, std::wstring(L"\"") + exePath + L"\"");
        }
    }

    auto& dev = deviceStates_[activeDeviceId_];
    dev.config.bufferSize = settings_.bufferSize;
    saveSettings();
    saveDeviceStates();
    pushActiveConfigToSharedMemory();
}

void ProfileManager::loadProfiles() {
    profiles_.clear();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(profilesDir_, ec)) {
        if (entry.path().extension() != ".json") continue;
        json::Value root;
        if (!json::parse(readFileText(entry.path()), root) || !root.isObject()) continue;

        EqProfile p;
        p.id = root.getString("id");
        p.name = root.getString("name");
        p.source = root.getString("source", "imported");
        p.graphicEqText = root.getString("graphicEqText");
        if (p.id.empty() || p.graphicEqText.empty()) continue;

        const auto parsed = undulate::dsp::GraphicEqParser::parse(p.graphicEqText);
        if (!parsed.success) continue;
        p.rawPoints = parsed.rawPoints;
        p.normalizedPoints = parsed.normalizedPoints;
        profiles_.push_back(std::move(p));
    }
    std::sort(profiles_.begin(), profiles_.end(), [](const EqProfile& a, const EqProfile& b) {
        return a.name < b.name;
    });
}

void ProfileManager::saveProfileToDisk(const EqProfile& p) const {
    json::Object obj;
    obj["id"] = p.id;
    obj["name"] = p.name;
    obj["source"] = p.source;
    obj["graphicEqText"] = p.graphicEqText;
    writeFileText(profilesDir_ / (p.id + ".json"), json::Value(obj).dump(true));
}

std::vector<EqProfile> ProfileManager::listProfiles() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return profiles_;
}

const EqProfile* ProfileManager::findProfile(const std::string& id) const {
    for (const auto& p : profiles_) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

bool ProfileManager::importGraphicEqProfile(
    const std::string& name, const std::string& text,
    EqProfile& outProfile, std::string& outError) {
    const auto parsed = undulate::dsp::GraphicEqParser::parse(text);
    if (!parsed.success) {
        outError = parsed.errorMessage;
        return false;
    }

    std::string cleanName = name;
    if (cleanName.empty()) cleanName = "Imported Profile";
    // Strip .txt extension if passed directly
    if (cleanName.size() > 4 && cleanName.substr(cleanName.size() - 4) == ".txt") {
        cleanName = cleanName.substr(0, cleanName.size() - 4);
    }

    std::lock_guard<std::mutex> lock(mutex_);
    EqProfile profile;
    profile.id = makeSafeId(cleanName);
    profile.name = cleanName;
    profile.source = "imported";
    profile.graphicEqText = text;
    profile.rawPoints = parsed.rawPoints;
    profile.normalizedPoints = parsed.normalizedPoints;

    auto existing = std::find_if(profiles_.begin(), profiles_.end(), [&](const EqProfile& p) {
        return p.id == profile.id;
    });
    if (existing != profiles_.end()) {
        *existing = profile;
    } else {
        profiles_.push_back(profile);
        std::sort(profiles_.begin(), profiles_.end(), [](const EqProfile& a, const EqProfile& b) {
            return a.name < b.name;
        });
    }

    saveProfileToDisk(profile);
    outProfile = std::move(profile);
    return true;
}

bool ProfileManager::selectAutoEqModel(const std::string& autoEqId, EqProfile& outProfile, std::string& outError) {
    std::string eqText;
    undulate::dsp::GraphicEqParseResult parsed;
    const auto* indexEntry = autoEqDb_.findById(autoEqId);
    if (!indexEntry) {
        outError = "Model not found in AutoEq database";
        return false;
    }
    if (!autoEqDb_.resolveCurve(autoEqId, eqText, parsed, outError)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    EqProfile profile;
    profile.id = makeSafeId("autoeq_" + autoEqId);
    profile.name = indexEntry->name + " (" + indexEntry->source + ")";
    profile.source = indexEntry->source;
    profile.graphicEqText = std::move(eqText);
    profile.rawPoints = std::move(parsed.rawPoints);
    profile.normalizedPoints = std::move(parsed.normalizedPoints);

    auto existing = std::find_if(profiles_.begin(), profiles_.end(), [&](const EqProfile& p) {
        return p.id == profile.id;
    });
    if (existing != profiles_.end()) {
        *existing = profile;
    } else {
        profiles_.push_back(profile);
        std::sort(profiles_.begin(), profiles_.end(), [](const EqProfile& a, const EqProfile& b) {
            return a.name < b.name;
        });
    }

    saveProfileToDisk(profile);
    outProfile = std::move(profile);
    return true;
}

bool ProfileManager::removeProfile(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = std::find_if(profiles_.begin(), profiles_.end(), [&](const EqProfile& p) { return p.id == id; });
    if (it == profiles_.end()) return false;
    profiles_.erase(it);

    std::error_code ec;
    std::filesystem::remove(profilesDir_ / (id + ".json"), ec);

    auto& dev = deviceStates_[activeDeviceId_];
    if (dev.activeEqProfileId == id) {
        dev.activeEqProfileId.clear();
        dev.config.autoEq.enabled = false;
        dev.config.autoEq.curve.clear();
        saveDeviceStates();
        pushActiveConfigToSharedMemory();
    }
    return true;
}

void ProfileManager::loadCustomGeqPresets() {
    customGeqPresets_.clear();
    json::Value root;
    if (!json::parse(readFileText(dataDir_ / "geq_presets.json"), root) || !root.isArray()) {
        return;
    }
    for (const auto& item : root.asArray()) {
        if (!item.isObject()) continue;
        CustomGeqPreset p;
        p.name = item.getString("name");
        if (p.name.empty()) continue;
        const auto* bands = item.get("bandsDb");
        if (bands && bands->isArray()) {
            const auto& arr = bands->asArray();
            for (size_t i = 0; i < std::min(arr.size(), p.bandsDb.size()); ++i) {
                p.bandsDb[i] = static_cast<float>(arr[i].asNumber(0.0));
            }
        }
        customGeqPresets_.push_back(std::move(p));
    }
}

void ProfileManager::saveCustomGeqPresets() const {
    json::Array arr;
    for (const auto& p : customGeqPresets_) {
        json::Object obj;
        obj["name"] = p.name;
        json::Array bands;
        for (float b : p.bandsDb) bands.emplace_back(static_cast<double>(b));
        obj["bandsDb"] = std::move(bands);
        arr.emplace_back(std::move(obj));
    }
    writeFileText(dataDir_ / "geq_presets.json", json::Value(arr).dump(true));
}

std::vector<CustomGeqPreset> ProfileManager::listCustomGeqPresets() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return customGeqPresets_;
}

void ProfileManager::saveCustomGeqPreset(const CustomGeqPreset& preset) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = std::find_if(customGeqPresets_.begin(), customGeqPresets_.end(), [&](const CustomGeqPreset& p) {
        return p.name == preset.name;
    });
    if (it != customGeqPresets_.end()) {
        *it = preset;
    } else {
        customGeqPresets_.push_back(preset);
    }
    saveCustomGeqPresets();
}

bool ProfileManager::deleteCustomGeqPreset(const std::string& name) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = std::find_if(customGeqPresets_.begin(), customGeqPresets_.end(), [&](const CustomGeqPreset& p) {
        return p.name == name;
    });
    if (it == customGeqPresets_.end()) return false;
    customGeqPresets_.erase(it);
    saveCustomGeqPresets();
    return true;
}

void ProfileManager::loadDeviceStates() {
    deviceStates_.clear();
    json::Value root;
    if (!json::parse(readFileText(dataDir_ / "devices.json"), root) || !root.isObject()) {
        return;
    }
    for (const auto& [devId, val] : root.asObject()) {
        if (!val.isObject()) continue;
        DeviceProfileState state;
        state.deviceId = devId;
        state.deviceName = val.getString("deviceName", devId);
        state.activeEqProfileId = val.getString("activeEqProfileId");
        state.config.bufferSize = settings_.bufferSize;
        if (const auto* cfgVal = val.get("config")) {
            applyJsonToDspConfig(*cfgVal, state.config);
        }
        if (!state.activeEqProfileId.empty()) {
            if (const auto* prof = findProfile(state.activeEqProfileId)) {
                state.config.autoEq.curve = prof->normalizedPoints;
            }
        }
        deviceStates_[devId] = std::move(state);
    }
}

void ProfileManager::saveDeviceStates() const {
    json::Object root;
    for (const auto& [devId, state] : deviceStates_) {
        json::Object d;
        d["deviceName"] = state.deviceName;
        d["activeEqProfileId"] = state.activeEqProfileId;
        d["config"] = dspConfigToJson(state.config);
        root[devId] = std::move(d);
    }
    writeFileText(dataDir_ / "devices.json", json::Value(root).dump(true));
}

void ProfileManager::onActiveDeviceChanged(const std::string& deviceId, const std::string& deviceName) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (deviceId.empty() || deviceId == activeDeviceId_) {
        if (!deviceName.empty() && deviceName != activeDeviceName_) {
            activeDeviceName_ = deviceName;
            deviceStates_[activeDeviceId_].deviceName = deviceName;
            saveDeviceStates();
        }
        return;
    }

    if (!settings_.autoSwitchPerDevice) {
        const std::string resolvedName = deviceName.empty() ? deviceId : deviceName;
        if (resolvedName != activeDeviceName_) {
            activeDeviceName_ = resolvedName;
            deviceStates_[activeDeviceId_].deviceName = resolvedName;
            saveDeviceStates();
        }
        return;
    }

    activeDeviceId_ = deviceId;
    activeDeviceName_ = deviceName.empty() ? deviceId : deviceName;

    if (!deviceStates_.contains(activeDeviceId_)) {
        DeviceProfileState fresh;
        fresh.deviceId = activeDeviceId_;
        fresh.deviceName = activeDeviceName_;
        fresh.config.bufferSize = settings_.bufferSize;
        fresh.config.inputGain.enabled = true;
        fresh.config.inputGain.automatic = true;
        deviceStates_[activeDeviceId_] = std::move(fresh);
    } else {
        deviceStates_[activeDeviceId_].deviceName = activeDeviceName_;
    }

    saveDeviceStates();
    pushActiveConfigToSharedMemory();
}

void ProfileManager::onWindowsVolumeChanged(float volumeDb) {
    std::lock_guard<std::mutex> lock(mutex_);
    currentWindowsVolumeDb_ = volumeDb;
    auto& dev = deviceStates_[activeDeviceId_];
    dev.config.equalLoudness.currentVolumeDb = volumeDb;
    if (dev.config.equalLoudness.enabled) {
        pushActiveConfigToSharedMemory();
    }
}

DeviceProfileState ProfileManager::activeDeviceState() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = deviceStates_.find(activeDeviceId_);
    if (it != deviceStates_.end()) return it->second;
    return {};
}

undulate::dsp::DspConfig ProfileManager::activeConfig() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = deviceStates_.find(activeDeviceId_);
    if (it != deviceStates_.end()) return it->second.config;
    return {};
}

void ProfileManager::updateActiveConfig(const undulate::dsp::DspConfig& nextConfig, const std::string* newProfileId) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& state = deviceStates_[activeDeviceId_];
    state.deviceName = activeDeviceName_;
    state.config = nextConfig;
    state.config.bufferSize = settings_.bufferSize;
    state.config.equalLoudness.currentVolumeDb = currentWindowsVolumeDb_;

    if (newProfileId != nullptr) {
        state.activeEqProfileId = *newProfileId;
        if (const auto* prof = findProfile(*newProfileId)) {
            state.config.autoEq.curve = prof->normalizedPoints;
        }
    }

    saveDeviceStates();
    pushActiveConfigToSharedMemory();
}

bool ProfileManager::activateProfile(const std::string& profileId) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& state = deviceStates_[activeDeviceId_];
    if (profileId.empty()) {
        state.activeEqProfileId.clear();
        state.config.autoEq.enabled = false;
        state.config.autoEq.curve.clear();
    } else {
        const auto* prof = findProfile(profileId);
        if (!prof) return false;
        state.activeEqProfileId = prof->id;
        state.config.autoEq.enabled = true;
        state.config.autoEq.curve = prof->normalizedPoints;
    }
    saveDeviceStates();
    pushActiveConfigToSharedMemory();
    return true;
}

void ProfileManager::pushActiveConfigToSharedMemory() {
    auto& state = deviceStates_[activeDeviceId_];
    state.config.equalLoudness.currentVolumeDb = currentWindowsVolumeDb_;
    previewEngine_.setConfig(state.config);
    computedAutoInputGainDb_ = previewEngine_.telemetry().computedAutoInputGainDb;

    if (sharedMem_.isOpen()) {
        auto table = std::make_unique<undulate::ipc::SharedConfigTable>();
        undulate::ipc::fromDspConfig(state.config, table->fallbackConfig);

        auto addSlot = [&](const std::string& devId, const undulate::dsp::DspConfig& cfg) {
            if (table->slotCount >= undulate::ipc::kMaxSharedEndpoints) return;
            if (devId.empty() || devId == "default") return;
            char normGuid[undulate::ipc::kMaxEndpointGuidLen]{};
            undulate::ipc::extractNormalizedEndpointGuid(devId.c_str(), normGuid, sizeof(normGuid));
            if (normGuid[0] != '{') return;

            for (uint32_t i = 0; i < table->slotCount; ++i) {
                if (std::strcmp(table->slots[i].endpointGuid, normGuid) == 0) {
                    return;
                }
            }

            auto& slot = table->slots[table->slotCount];
            slot.valid = 1;
            strncpy_s(slot.endpointGuid, normGuid, _TRUNCATE);
            auto cfgCopy = cfg;
            cfgCopy.equalLoudness.currentVolumeDb = currentWindowsVolumeDb_;
            undulate::ipc::fromDspConfig(cfgCopy, slot.config);
            ++table->slotCount;
        };

        addSlot(activeDeviceId_, state.config);
        for (const auto& [devId, devState] : deviceStates_) {
            if (devId != activeDeviceId_) {
                addSlot(devId, devState.config);
            }
        }

        sharedMem_.writeConfigTable(*table);
    }
}

undulate::ipc::SharedTelemetry ProfileManager::readTelemetry() const {
    undulate::ipc::SharedTelemetry tel{};
    if (sharedMem_.isOpen()) {
        sharedMem_.readTelemetry(tel);
    }
    return tel;
}

undulate::ipc::SharedRuntimeInfo ProfileManager::readRuntimeInfo() const {
    undulate::ipc::SharedRuntimeInfo info{};
    if (sharedMem_.isOpen()) {
        sharedMem_.readRuntimeInfo(info);
    }
    return info;
}

bool ProfileManager::ensureGlobalSharedMemorySynced() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sharedMem_.isGlobalMapping()) {
        return true;
    }
    undulate::ipc::SharedMemoryTransport globalMem;
    if (!globalMem.openOrCreate(undulate::ipc::kDefaultSharedMemoryNameW, false)) {
        return false;
    }
    globalMem.close();
    if (sharedMem_.openOrCreate(undulate::ipc::kDefaultSharedMemoryNameW, false)) {
        pushActiveConfigToSharedMemory();
        return true;
    }
    return false;
}

void ProfileManager::bypassSharedMemoryForExit() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!sharedMem_.isOpen()) {
        return;
    }
    auto table = std::make_unique<undulate::ipc::SharedConfigTable>();
    if (!sharedMem_.readConfigTable(*table)) {
        auto it = deviceStates_.find(activeDeviceId_);
        if (it != deviceStates_.end()) {
            undulate::ipc::fromDspConfig(it->second.config, table->fallbackConfig);
        } else {
            undulate::ipc::initializeDefaultSharedConfig(table->fallbackConfig);
        }
    }
    table->fallbackConfig.masterEnabled = 0;
    const uint32_t count = std::min<uint32_t>(table->slotCount, undulate::ipc::kMaxSharedEndpoints);
    for (uint32_t i = 0; i < count; ++i) {
        table->slots[i].config.masterEnabled = 0;
    }
    sharedMem_.writeConfigTable(*table);
}

json::Value ProfileManager::dspConfigToJson(const undulate::dsp::DspConfig& cfg) {
    json::Object root;
    root["masterEnabled"] = cfg.masterEnabled;
    root["bufferSize"] = static_cast<double>(cfg.bufferSize);

    json::Object autoEq;
    autoEq["enabled"] = cfg.autoEq.enabled;
    autoEq["strength"] = static_cast<double>(cfg.autoEq.strength);
    root["autoEq"] = std::move(autoEq);

    json::Object geq;
    geq["enabled"] = cfg.graphicEq.enabled;
    geq["preset"] = geqPresetToString(cfg.graphicEq.preset);
    json::Array bands;
    const auto activeBands = (cfg.graphicEq.preset == undulate::dsp::GraphicEqPreset::Custom)
        ? cfg.graphicEq.bandGainsDb
        : undulate::dsp::GraphicEqualizer::presetGains(cfg.graphicEq.preset);
    for (float b : activeBands) bands.emplace_back(static_cast<double>(b));
    geq["bandsDb"] = std::move(bands);
    root["graphicEq"] = std::move(geq);

    json::Object eqLoud;
    eqLoud["enabled"] = cfg.equalLoudness.enabled;
    eqLoud["volumeThresholdDb"] = static_cast<double>(cfg.equalLoudness.volumeThresholdDb);
    eqLoud["currentVolumeDb"] = static_cast<double>(cfg.equalLoudness.currentVolumeDb);
    eqLoud["strength"] = static_cast<double>(cfg.equalLoudness.strength);
    root["equalLoudness"] = std::move(eqLoud);

    json::Object bass;
    bass["enabled"] = cfg.bassTuner.enabled;
    bass["type"] = bassTypeToString(cfg.bassTuner.type);
    bass["cutoffHz"] = static_cast<double>(cfg.bassTuner.cutoffHz);
    bass["postGainDb"] = static_cast<double>(cfg.bassTuner.postGainDb);
    root["bassTuner"] = std::move(bass);

    json::Object virt;
    virt["enabled"] = cfg.virtualizer.enabled;
    virt["strength"] = static_cast<double>(cfg.virtualizer.strength);
    root["virtualizer"] = std::move(virt);

    json::Object rev;
    rev["enabled"] = cfg.reverberation.enabled;
    rev["preset"] = reverbPresetToString(cfg.reverberation.preset);
    root["reverberation"] = std::move(rev);

    json::Object inGain;
    inGain["enabled"] = cfg.inputGain.enabled;
    inGain["automatic"] = cfg.inputGain.automatic;
    inGain["manualGainDb"] = static_cast<double>(cfg.inputGain.manualGainDb);
    root["inputGain"] = std::move(inGain);

    json::Object lim;
    lim["enabled"] = cfg.limiter.enabled;
    lim["attackMs"] = static_cast<double>(cfg.limiter.attackMs);
    lim["releaseMs"] = static_cast<double>(cfg.limiter.releaseMs);
    lim["ratio"] = static_cast<double>(cfg.limiter.ratio);
    lim["thresholdDb"] = static_cast<double>(cfg.limiter.thresholdDb);
    lim["postGainDb"] = static_cast<double>(cfg.limiter.postGainDb);
    root["limiter"] = std::move(lim);

    json::Object bal;
    bal["enabled"] = cfg.channelBalance.enabled;
    bal["leftGainDb"] = static_cast<double>(cfg.channelBalance.leftGainDb);
    bal["rightGainDb"] = static_cast<double>(cfg.channelBalance.rightGainDb);
    root["channelBalance"] = std::move(bal);

    return json::Value(std::move(root));
}

void ProfileManager::applyJsonToDspConfig(const json::Value& j, undulate::dsp::DspConfig& cfg) {
    if (!j.isObject()) return;
    if (j.get("masterEnabled")) cfg.masterEnabled = j.getBool("masterEnabled", cfg.masterEnabled);
    if (j.get("bufferSize")) cfg.bufferSize = static_cast<uint32_t>(j.getNumber("bufferSize", cfg.bufferSize));

    if (const auto* a = j.get("autoEq"); a && a->isObject()) {
        cfg.autoEq.enabled = a->getBool("enabled", cfg.autoEq.enabled);
        cfg.autoEq.strength = static_cast<float>(a->getNumber("strength", cfg.autoEq.strength));
    }

    if (const auto* g = j.get("graphicEq"); g && g->isObject()) {
        cfg.graphicEq.enabled = g->getBool("enabled", cfg.graphicEq.enabled);
        if (g->get("preset")) {
            cfg.graphicEq.preset = geqPresetFromString(g->getString("preset", "flat"));
        }
        if (const auto* bands = g->get("bandsDb"); bands && bands->isArray()) {
            const auto& arr = bands->asArray();
            for (size_t i = 0; i < std::min(arr.size(), cfg.graphicEq.bandGainsDb.size()); ++i) {
                cfg.graphicEq.bandGainsDb[i] = static_cast<float>(arr[i].asNumber(0.0));
            }
        }
    }

    if (const auto* e = j.get("equalLoudness"); e && e->isObject()) {
        cfg.equalLoudness.enabled = e->getBool("enabled", cfg.equalLoudness.enabled);
        cfg.equalLoudness.volumeThresholdDb = static_cast<float>(e->getNumber("volumeThresholdDb", cfg.equalLoudness.volumeThresholdDb));
        cfg.equalLoudness.strength = static_cast<float>(e->getNumber("strength", cfg.equalLoudness.strength));
    }

    if (const auto* b = j.get("bassTuner"); b && b->isObject()) {
        cfg.bassTuner.enabled = b->getBool("enabled", cfg.bassTuner.enabled);
        if (b->get("type")) cfg.bassTuner.type = bassTypeFromString(b->getString("type", "natural"));
        cfg.bassTuner.cutoffHz = static_cast<float>(b->getNumber("cutoffHz", cfg.bassTuner.cutoffHz));
        cfg.bassTuner.postGainDb = static_cast<float>(b->getNumber("postGainDb", cfg.bassTuner.postGainDb));
    }

    if (const auto* v = j.get("virtualizer"); v && v->isObject()) {
        cfg.virtualizer.enabled = v->getBool("enabled", cfg.virtualizer.enabled);
        cfg.virtualizer.strength = static_cast<float>(v->getNumber("strength", cfg.virtualizer.strength));
    }

    if (const auto* r = j.get("reverberation"); r && r->isObject()) {
        cfg.reverberation.enabled = r->getBool("enabled", cfg.reverberation.enabled);
        if (r->get("preset")) cfg.reverberation.preset = reverbPresetFromString(r->getString("preset", "small_room"));
    }

    if (const auto* ig = j.get("inputGain"); ig && ig->isObject()) {
        cfg.inputGain.enabled = ig->getBool("enabled", cfg.inputGain.enabled);
        cfg.inputGain.automatic = ig->getBool("automatic", cfg.inputGain.automatic);
        cfg.inputGain.manualGainDb = static_cast<float>(ig->getNumber("manualGainDb", cfg.inputGain.manualGainDb));
    }

    if (const auto* lim = j.get("limiter"); lim && lim->isObject()) {
        cfg.limiter.enabled = lim->getBool("enabled", cfg.limiter.enabled);
        cfg.limiter.attackMs = static_cast<float>(lim->getNumber("attackMs", cfg.limiter.attackMs));
        cfg.limiter.releaseMs = static_cast<float>(lim->getNumber("releaseMs", cfg.limiter.releaseMs));
        cfg.limiter.ratio = static_cast<float>(lim->getNumber("ratio", cfg.limiter.ratio));
        cfg.limiter.thresholdDb = static_cast<float>(lim->getNumber("thresholdDb", cfg.limiter.thresholdDb));
        cfg.limiter.postGainDb = static_cast<float>(lim->getNumber("postGainDb", cfg.limiter.postGainDb));
    }

    if (const auto* bal = j.get("channelBalance"); bal && bal->isObject()) {
        cfg.channelBalance.enabled = bal->getBool("enabled", cfg.channelBalance.enabled);
        cfg.channelBalance.leftGainDb = static_cast<float>(bal->getNumber("leftGainDb", cfg.channelBalance.leftGainDb));
        cfg.channelBalance.rightGainDb = static_cast<float>(bal->getNumber("rightGainDb", cfg.channelBalance.rightGainDb));
    }
}

json::Value ProfileManager::buildStateJson() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = deviceStates_.find(activeDeviceId_);
    const DeviceProfileState dev = (it != deviceStates_.end()) ? it->second : DeviceProfileState{};

    json::Object root;
    json::Object deviceObj;
    deviceObj["id"] = activeDeviceId_;
    deviceObj["name"] = activeDeviceName_;
    deviceObj["activeProfileId"] = dev.activeEqProfileId;
    deviceObj["windowsVolumeDb"] = static_cast<double>(currentWindowsVolumeDb_);
    root["device"] = std::move(deviceObj);

    root["config"] = dspConfigToJson(dev.config);

    json::Object settingsObj;
    settingsObj["launchAtStartup"] = settings_.launchAtStartup;
    settingsObj["themeMode"] = settings_.themeMode;
    settingsObj["openMode"] = settings_.openMode;
    settingsObj["port"] = static_cast<double>(settings_.port);
    settingsObj["autoSwitchPerDevice"] = settings_.autoSwitchPerDevice;
    settingsObj["bufferSize"] = static_cast<double>(settings_.bufferSize);
    root["settings"] = std::move(settingsObj);

    json::Array profArr;
    for (const auto& p : profiles_) {
        json::Object po;
        po["id"] = p.id;
        po["name"] = p.name;
        po["source"] = p.source;
        profArr.emplace_back(std::move(po));
    }
    root["profiles"] = std::move(profArr);

    json::Array geqArr;
    for (const auto& gp : customGeqPresets_) {
        json::Object go;
        go["name"] = gp.name;
        json::Array b;
        for (float v : gp.bandsDb) b.emplace_back(static_cast<double>(v));
        go["bandsDb"] = std::move(b);
        geqArr.emplace_back(std::move(go));
    }
    root["customGeqPresets"] = std::move(geqArr);

    undulate::ipc::SharedTelemetry tel{};
    if (sharedMem_.isOpen()) {
        sharedMem_.readTelemetry(tel);
    }
    json::Object telObj;
    telObj["computedAutoInputGainDb"] = static_cast<double>(computedAutoInputGainDb_);
    telObj["inputPeakDb"] = static_cast<double>(tel.inputPeakDb);
    telObj["outputPeakDb"] = static_cast<double>(tel.outputPeakDb);
    telObj["limiterGainReductionDb"] = static_cast<double>(tel.limiterGainReductionDb);
    telObj["sampleRate"] = static_cast<double>(tel.sampleRate);
    telObj["processedFrames"] = static_cast<double>(tel.processedFrames);
    telObj["apoActive"] = (tel.active != 0);
    root["telemetry"] = std::move(telObj);

    return json::Value(std::move(root));
}

json::Value ProfileManager::buildCurvePreviewJson() const {
    std::lock_guard<std::mutex> lock(mutex_);
    json::Array freqs;
    json::Array autoEqDb;
    json::Array geqDb;
    json::Array eqLoudDb;
    json::Array combinedDb;

    for (int i = 0; i <= 96; ++i) {
        const double f = 20.0 * std::pow(1000.0, static_cast<double>(i) / 96.0);
        const double a = previewEngine_.autoEq().evaluateTargetDb(f);
        const double g = previewEngine_.graphicEq().magnitudeResponseDb(f);
        const double e = previewEngine_.equalLoudness().evaluateCurveDb(f);
        freqs.emplace_back(f);
        autoEqDb.emplace_back(a);
        geqDb.emplace_back(g);
        eqLoudDb.emplace_back(e);
        combinedDb.emplace_back(a + g + e);
    }

    json::Object root;
    root["frequencies"] = std::move(freqs);
    root["autoEqDb"] = std::move(autoEqDb);
    root["graphicEqDb"] = std::move(geqDb);
    root["equalLoudnessDb"] = std::move(eqLoudDb);
    root["combinedDb"] = std::move(combinedDb);
    return json::Value(std::move(root));
}

} // namespace undulate::tray
