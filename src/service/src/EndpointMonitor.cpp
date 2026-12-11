#include "undulate/service/EndpointMonitor.hpp"
#include "undulate/service/EndpointRegistryHook.hpp"

#include <functiondiscoverykeys_devpkey.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <devicetopology.h>
#include <mmreg.h>

#include <algorithm>
#include <cstring>

namespace undulate::service {

namespace {

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring queryDeviceFriendlyName(IMMDevice* device) {
    if (device == nullptr) return L"Unknown Device";
    IPropertyStore* props = nullptr;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props)) || props == nullptr) {
        return L"Audio Device";
    }
    PROPVARIANT varName;
    PropVariantInit(&varName);
    std::wstring name = L"Audio Device";
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName)) && varName.vt == VT_LPWSTR && varName.pwszVal != nullptr) {
        name = varName.pwszVal;
    }
    PropVariantClear(&varName);
    props->Release();
    return name;
}

bool isComDisconnectedError(HRESULT hr) noexcept {
    return hr == RPC_E_DISCONNECTED ||
           hr == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE) ||
           hr == HRESULT_FROM_WIN32(RPC_S_CALL_FAILED) ||
           hr == AUDCLNT_E_SERVICE_NOT_RUNNING;
}

HRESULT resolveDefaultRenderDevice(
    IMMDeviceEnumerator* enumPtr,
    IMMDevice** outDevice,
    std::wstring& outId) {
    if (outDevice == nullptr) return E_POINTER;
    *outDevice = nullptr;
    outId.clear();
    if (enumPtr == nullptr) return E_POINTER;

    // Prefer eMultimedia (used by media players/browsers/games), falling back to eConsole.
    HRESULT hr = enumPtr->GetDefaultAudioEndpoint(eRender, eMultimedia, outDevice);
    if (FAILED(hr) || *outDevice == nullptr) {
        hr = enumPtr->GetDefaultAudioEndpoint(eRender, eConsole, outDevice);
    }
    if (SUCCEEDED(hr) && *outDevice != nullptr) {
        LPWSTR rawId = nullptr;
        if (SUCCEEDED((*outDevice)->GetId(&rawId)) && rawId != nullptr) {
            outId = rawId;
            CoTaskMemFree(rawId);
        }
    }
    return hr;
}

std::wstring queryDefaultEndpointIdForRole(IMMDeviceEnumerator* enumPtr, ERole role) {
    if (enumPtr == nullptr) return {};
    IMMDevice* dev = nullptr;
    std::wstring id;
    if (SUCCEEDED(enumPtr->GetDefaultAudioEndpoint(eRender, role, &dev)) && dev != nullptr) {
        LPWSTR rawId = nullptr;
        if (SUCCEEDED(dev->GetId(&rawId)) && rawId != nullptr) {
            id = rawId;
            CoTaskMemFree(rawId);
        }
        dev->Release();
    }
    return id;
}

// Returns 1 = connected, 0 = disconnected, -1 = unknown/unsupported.
int queryJackConnected(IMMDevice* dev) {
    if (dev == nullptr) return -1;
    IDeviceTopology* topo = nullptr;
    if (FAILED(dev->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**>(&topo))) || topo == nullptr) {
        return -1;
    }
    int result = -1;
    IConnector* conn = nullptr;
    if (SUCCEEDED(topo->GetConnector(0, &conn)) && conn != nullptr) {
        IConnector* peer = nullptr;
        if (SUCCEEDED(conn->GetConnectedTo(&peer)) && peer != nullptr) {
            IKsJackDescription* jack = nullptr;
            if (SUCCEEDED(peer->QueryInterface(__uuidof(IKsJackDescription),
                                               reinterpret_cast<void**>(&jack))) && jack != nullptr) {
                UINT count = 0;
                if (SUCCEEDED(jack->GetJackCount(&count)) && count > 0) {
                    bool anyConn = false;
                    for (UINT i = 0; i < count; ++i) {
                        KSJACK_DESCRIPTION jd{};
                        if (SUCCEEDED(jack->GetJackDescription(i, &jd)) && jd.IsConnected) {
                            anyConn = true;
                        }
                    }
                    result = anyConn ? 1 : 0;
                }
                jack->Release();
            }
            if (result == -1) {
                BOOL connected = FALSE;
                if (SUCCEEDED(peer->IsConnected(&connected))) {
                    result = connected ? 1 : 0;
                }
            }
            peer->Release();
        }
        conn->Release();
    }
    topo->Release();
    return result;
}

float queryPeakMeter(IMMDevice* dev) {
    if (dev == nullptr) return 0.0f;
    IAudioMeterInformation* meter = nullptr;
    float peak = 0.0f;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**>(&meter))) && meter != nullptr) {
        meter->GetPeakValue(&peak);
        meter->Release();
    }
    return peak;
}

// Resolves the currently active Windows render endpoint using live playback, eMultimedia, and eConsole.
HRESULT resolveSelectedRenderDevice(
    IMMDeviceEnumerator* enumPtr,
    IMMDevice** outDevice,
    std::wstring& outId) {
    if (outDevice == nullptr) return E_POINTER;
    *outDevice = nullptr;
    outId.clear();
    if (enumPtr == nullptr) return E_POINTER;

    const std::wstring defMM = queryDefaultEndpointIdForRole(enumPtr, eMultimedia);
    const std::wstring defCon = queryDefaultEndpointIdForRole(enumPtr, eConsole);

    struct Candidate {
        IMMDevice* dev = nullptr;
        std::wstring id;
        bool isMM = false;
        bool isCon = false;
        int jack = -1;
        float peak = 0.0f;
    };
    std::vector<Candidate> candidates;

    IMMDeviceCollection* col = nullptr;
    HRESULT hr = enumPtr->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col);
    if (SUCCEEDED(hr) && col != nullptr) {
        UINT count = 0;
        col->GetCount(&count);
        candidates.reserve(count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (SUCCEEDED(col->Item(i, &dev)) && dev != nullptr) {
                Candidate c;
                c.dev = dev;
                LPWSTR rawId = nullptr;
                if (SUCCEEDED(dev->GetId(&rawId)) && rawId != nullptr) {
                    c.id = rawId;
                    CoTaskMemFree(rawId);
                }
                c.isMM = (!defMM.empty() && c.id == defMM);
                c.isCon = (!defCon.empty() && c.id == defCon);
                c.jack = queryJackConnected(dev);
                c.peak = queryPeakMeter(dev);
                candidates.push_back(std::move(c));
            }
        }
        col->Release();
    } else if (isComDisconnectedError(hr)) {
        return hr;
    }

    if (candidates.empty()) {
        return resolveDefaultRenderDevice(enumPtr, outDevice, outId);
    }

    int chosenIdx = -1;
    int playingIdx = -1;
    int playingCount = 0;
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].peak > 0.0005f && candidates[i].jack != 0) {
            playingIdx = static_cast<int>(i);
            ++playingCount;
        }
    }
    if (playingCount == 1) {
        chosenIdx = playingIdx;
    }

    if (chosenIdx < 0) {
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (candidates[i].isMM && candidates[i].jack != 0) {
                chosenIdx = static_cast<int>(i);
                break;
            }
        }
    }
    if (chosenIdx < 0) {
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (candidates[i].isCon && candidates[i].jack != 0) {
                chosenIdx = static_cast<int>(i);
                break;
            }
        }
    }
    if (chosenIdx < 0) {
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (candidates[i].isMM) {
                chosenIdx = static_cast<int>(i);
                break;
            }
        }
    }
    if (chosenIdx < 0) {
        chosenIdx = 0;
    }

    *outDevice = candidates[chosenIdx].dev;
    (*outDevice)->AddRef();
    outId = candidates[chosenIdx].id;

    for (auto& c : candidates) {
        if (c.dev != nullptr) {
            c.dev->Release();
        }
    }
    return S_OK;
}

} // namespace

EndpointMonitor::EndpointMonitor(bool autoHookEndpoints, bool publishSharedMemory)
    : autoHookEndpoints_(autoHookEndpoints), publishSharedMemory_(publishSharedMemory) {}

EndpointMonitor::~EndpointMonitor() {
    stop();
}

bool EndpointMonitor::start() {
    if (started_.load(std::memory_order_acquire)) return true;

    stopping_.store(false, std::memory_order_release);
    rescanNeeded_.store(false, std::memory_order_release);
    rebindNeeded_.store(false, std::memory_order_release);
    volumeRefreshNeeded_.store(false, std::memory_order_release);

    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hrCo)) {
        comInitialized_ = true;
    }

    if (publishSharedMemory_) {
        sharedMem_.openOrCreate(nullptr, true);
    }

    IMMDeviceEnumerator* newEnum = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&newEnum))) ||
        newEnum == nullptr) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        enumerator_ = newEnum;
    }

    newEnum->RegisterEndpointNotificationCallback(this);
    if (autoHookEndpoints_) {
        rescanAndHookIfNeeded();
    }
    started_.store(true, std::memory_order_release);
    bindDefaultEndpoint();
    return true;
}

void EndpointMonitor::stop() {
    stopping_.store(true, std::memory_order_release);
    if (!started_.exchange(false, std::memory_order_acq_rel)) {
        std::lock_guard<std::mutex> bindLock(bindMutex_);
        unbindVolumeCallback();
        return;
    }

    std::lock_guard<std::mutex> bindLock(bindMutex_);
    unbindVolumeCallback();

    IMMDeviceEnumerator* enumToRelease = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enumToRelease = enumerator_;
        enumerator_ = nullptr;
    }
    if (enumToRelease != nullptr) {
        enumToRelease->UnregisterEndpointNotificationCallback(this);
        enumToRelease->Release();
    }
    sharedMem_.close();
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

void EndpointMonitor::unbindVolumeCallback() {
    IAudioEndpointVolume* volToRelease = nullptr;
    IMMDevice* devToRelease = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        volToRelease = endpointVolume_;
        endpointVolume_ = nullptr;
        devToRelease = defaultDevice_;
        defaultDevice_ = nullptr;
    }
    if (volToRelease != nullptr) {
        volToRelease->UnregisterControlChangeNotify(this);
        volToRelease->Release();
    }
    if (devToRelease != nullptr) {
        devToRelease->Release();
    }
}

void EndpointMonitor::recreateEnumerator() {
    std::lock_guard<std::mutex> bindLock(bindMutex_);
    if (stopping_.load(std::memory_order_acquire) || !started_.load(std::memory_order_acquire)) {
        return;
    }

    unbindVolumeCallback();

    IMMDeviceEnumerator* oldEnum = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        oldEnum = enumerator_;
        enumerator_ = nullptr;
    }
    if (oldEnum != nullptr) {
        oldEnum->UnregisterEndpointNotificationCallback(this);
        oldEnum->Release();
    }

    IMMDeviceEnumerator* newEnum = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&newEnum))) &&
        newEnum != nullptr) {
        if (stopping_.load(std::memory_order_acquire)) {
            newEnum->Release();
            return;
        }
        newEnum->RegisterEndpointNotificationCallback(this);
        std::lock_guard<std::mutex> lock(mutex_);
        enumerator_ = newEnum;
    }
}

void EndpointMonitor::bindDefaultEndpoint() {
    std::lock_guard<std::mutex> bindLock(bindMutex_);
    if (stopping_.load(std::memory_order_acquire)) {
        return;
    }

    unbindVolumeCallback();

    IMMDeviceEnumerator* enumPtr = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enumPtr = enumerator_;
        if (enumPtr != nullptr) {
            enumPtr->AddRef();
        }
    }

    std::wstring id;
    std::wstring name = L"No Output Device";
    float volDb = 0.0f;
    float volScalar = 1.0f;
    IMMDevice* newDev = nullptr;
    IAudioEndpointVolume* newVol = nullptr;

    if (enumPtr != nullptr) {
        const HRESULT hr = resolveSelectedRenderDevice(enumPtr, &newDev, id);
        if (SUCCEEDED(hr) && newDev != nullptr) {
            name = queryDeviceFriendlyName(newDev);
            if (!stopping_.load(std::memory_order_acquire) &&
                SUCCEEDED(newDev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(&newVol))) &&
                newVol != nullptr) {
                newVol->GetMasterVolumeLevel(&volDb);
                newVol->GetMasterVolumeLevelScalar(&volScalar);
                if (!stopping_.load(std::memory_order_acquire)) {
                    newVol->RegisterControlChangeNotify(this);
                }
            }
        }
        enumPtr->Release();
    }

    if (stopping_.load(std::memory_order_acquire)) {
        if (newVol != nullptr) {
            newVol->UnregisterControlChangeNotify(this);
            newVol->Release();
        }
        if (newDev != nullptr) {
            newDev->Release();
        }
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        defaultDevice_ = newDev;
        endpointVolume_ = newVol;
        currentDeviceId_ = id;
        currentDeviceName_ = name;
        currentVolumeDb_ = volDb;
        currentVolumeScalar_ = volScalar;
    }

    publishStateToSharedMemory(id, name, volDb, volScalar);
    deviceRevision_.fetch_add(1, std::memory_order_release);
}

void EndpointMonitor::publishStateToSharedMemory(
    const std::wstring& id, const std::wstring& name, float volDb, float volScalar) {
    if (!publishSharedMemory_ || !sharedMem_.isOpen()) return;

    undulate::ipc::SharedRuntimeInfo info{};
    const std::string idUtf8 = wideToUtf8(id);
    const std::string nameUtf8 = wideToUtf8(name);
    strncpy_s(info.activeEndpointId, idUtf8.c_str(), _TRUNCATE);
    strncpy_s(info.activeEndpointName, nameUtf8.c_str(), _TRUNCATE);
    info.windowsVolumeDb = volDb;
    info.windowsVolumeScalar = volScalar;
    info.attachedEndpointCount = hookedCount_;
    info.serviceRunning = 1;
    sharedMem_.writeRuntimeInfo(info);
}

void EndpointMonitor::currentDefaultDevice(
    std::wstring& outId, std::wstring& outName, float& outVolDb, float& outVolScalar) {
    std::lock_guard<std::mutex> lock(mutex_);
    outId = currentDeviceId_;
    outName = currentDeviceName_;
    outVolDb = currentVolumeDb_;
    outVolScalar = currentVolumeScalar_;
}

void EndpointMonitor::pollDefaultEndpoint() {
    if (stopping_.load(std::memory_order_acquire) || !started_.load(std::memory_order_acquire)) {
        return;
    }

    // Drain any notification-deferred rebind safely outside MMDevApi COM callbacks.
    if (rebindNeeded_.exchange(false, std::memory_order_acq_rel)) {
        volumeRefreshNeeded_.store(false, std::memory_order_release);
        bindDefaultEndpoint();
        return;
    }

    IMMDeviceEnumerator* enumPtr = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enumPtr = enumerator_;
        if (enumPtr != nullptr) {
            enumPtr->AddRef();
        }
    }
    if (enumPtr == nullptr) return;

    std::wstring id;
    std::wstring name;
    float volDb = 0.0f;
    float volScalar = 1.0f;
    IMMDevice* defDev = nullptr;
    const HRESULT hr = resolveSelectedRenderDevice(enumPtr, &defDev, id);
    enumPtr->Release();

    if (isComDisconnectedError(hr)) {
        recreateEnumerator();
        bindDefaultEndpoint();
        return;
    }

    HRESULT hrVol = S_OK;
    if (defDev != nullptr) {
        name = queryDeviceFriendlyName(defDev);
        IAudioEndpointVolume* vol = nullptr;
        hrVol = defDev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                 reinterpret_cast<void**>(&vol));
        if (SUCCEEDED(hrVol) && vol != nullptr) {
            vol->GetMasterVolumeLevel(&volDb);
            vol->GetMasterVolumeLevelScalar(&volScalar);
            vol->Release();
        }
        defDev->Release();
    }

    if (isComDisconnectedError(hrVol)) {
        recreateEnumerator();
        bindDefaultEndpoint();
        return;
    }

    const bool volNotifyPending = volumeRefreshNeeded_.exchange(false, std::memory_order_acq_rel);
    bool changedDevice = false;
    bool changedVol = false;
    std::wstring curName;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool nameChanged = !id.empty() && !name.empty() && (name != currentDeviceName_);
        const bool needVolRebind = !id.empty() && (endpointVolume_ == nullptr);
        changedDevice = (id != currentDeviceId_) || nameChanged || needVolRebind;
        changedVol = volNotifyPending ||
                     (std::abs(volDb - currentVolumeDb_) > 0.2f || std::abs(volScalar - currentVolumeScalar_) > 0.01f);
        if (!changedDevice && changedVol) {
            currentVolumeDb_ = volDb;
            currentVolumeScalar_ = volScalar;
            curName = currentDeviceName_;
        }
    }

    if (changedDevice) {
        bindDefaultEndpoint();
    } else if (changedVol) {
        publishStateToSharedMemory(id, curName, volDb, volScalar);
    }
}

bool EndpointMonitor::setDefaultEndpoint(const std::wstring& deviceId) {
    if (deviceId.empty()) return false;

    struct DECLSPEC_UUID("f8679f50-850a-41cf-9c72-430f290290c8") IPolicyConfig : public IUnknown {
        virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
        virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
        virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
        virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
    };

    static constexpr CLSID kClsidPolicyConfig = {
        0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}
    };
    static constexpr IID kIidPolicyConfig = {
        0xF8679F50, 0x850A, 0x41CF, {0x9C, 0x72, 0x43, 0x0F, 0x29, 0x02, 0x90, 0xC8}
    };

    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IPolicyConfig* policy = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(kClsidPolicyConfig, nullptr, CLSCTX_ALL, kIidPolicyConfig,
                                   reinterpret_cast<void**>(&policy))) && policy != nullptr) {
        const HRESULT h1 = policy->SetDefaultEndpoint(deviceId.c_str(), eConsole);
        const HRESULT h2 = policy->SetDefaultEndpoint(deviceId.c_str(), eMultimedia);
        policy->SetDefaultEndpoint(deviceId.c_str(), eCommunications);
        ok = SUCCEEDED(h1) || SUCCEEDED(h2);
        policy->Release();
    }
    if (SUCCEEDED(hrCo)) {
        CoUninitialize();
    }
    return ok;
}

bool EndpointMonitor::consumeRescanNeeded() noexcept {
    return rescanNeeded_.exchange(false, std::memory_order_acq_rel);
}

bool EndpointMonitor::rescanAndHookIfNeeded() {
    bool anyModified = false;
    const auto results = EndpointRegistryHook::attachAllRenderEndpoints(anyModified);
    uint32_t count = 0;
    for (const auto& r : results) {
        if (r.alreadyHooked || r.modified) {
            ++count;
        }
    }
    hookedCount_ = count;
    if (anyModified) {
        EndpointRegistryHook::restartWindowsAudioService();
    }
    return anyModified;
}

std::vector<AudioEndpointInfo> EndpointMonitor::listActiveEndpoints() {
    std::vector<AudioEndpointInfo> list;
    const bool needCoInit = !comInitialized_;
    HRESULT hrCo = E_FAIL;
    if (needCoInit) {
        hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    }

    IMMDeviceEnumerator* enumPtr = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enumPtr = enumerator_;
        if (enumPtr != nullptr) {
            enumPtr->AddRef();
        }
    }
    if (enumPtr == nullptr) {
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                         __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumPtr));
    }

    if (enumPtr != nullptr) {
        std::wstring defaultId;
        IMMDevice* defDev = nullptr;
        if (SUCCEEDED(resolveSelectedRenderDevice(enumPtr, &defDev, defaultId)) && defDev != nullptr) {
            defDev->Release();
        }

        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(enumPtr->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col != nullptr) {
            UINT count = 0;
            col->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (SUCCEEDED(col->Item(i, &dev)) && dev != nullptr) {
                    AudioEndpointInfo info;
                    LPWSTR rawId = nullptr;
                    if (SUCCEEDED(dev->GetId(&rawId)) && rawId != nullptr) {
                        info.id = rawId;
                        info.guid = EndpointRegistryHook::extractEndpointGuid(info.id);
                        info.isDefault = (info.id == defaultId);
                        info.isHooked = EndpointRegistryHook::isEndpointHooked(info.guid);
                        CoTaskMemFree(rawId);
                    }
                    info.friendlyName = queryDeviceFriendlyName(dev);

                    IAudioEndpointVolume* vol = nullptr;
                    if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                                reinterpret_cast<void**>(&vol))) && vol != nullptr) {
                        vol->GetMasterVolumeLevel(&info.volumeDb);
                        vol->GetMasterVolumeLevelScalar(&info.volumeScalar);
                        vol->Release();
                    }

                    list.push_back(std::move(info));
                    dev->Release();
                }
            }
            col->Release();
        }
        enumPtr->Release();
    }

    if (needCoInit && SUCCEEDED(hrCo)) {
        CoUninitialize();
    }
    return list;
}

HRESULT STDMETHODCALLTYPE EndpointMonitor::QueryInterface(REFIID riid, void** ppvObject) {
    if (ppvObject == nullptr) return E_POINTER;
    *ppvObject = nullptr;
    if (IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(IMMNotificationClient))) {
        *ppvObject = static_cast<IMMNotificationClient*>(this);
        AddRef();
        return S_OK;
    }
    if (IsEqualIID(riid, __uuidof(IAudioEndpointVolumeCallback))) {
        *ppvObject = static_cast<IAudioEndpointVolumeCallback*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE EndpointMonitor::AddRef() {
    return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG STDMETHODCALLTYPE EndpointMonitor::Release() {
    const ULONG next = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (next == 0) {
        delete this;
    }
    return next;
}

HRESULT STDMETHODCALLTYPE EndpointMonitor::OnDeviceStateChanged(LPCWSTR /*pwstrDeviceId*/, DWORD dwNewState) {
    if (stopping_.load(std::memory_order_acquire)) return S_OK;
    if (autoHookEndpoints_ && dwNewState == DEVICE_STATE_ACTIVE) {
        // Defer registry hook & Audiosrv restart to the service worker loop (outside COM callback).
        rescanNeeded_.store(true, std::memory_order_release);
    }
    // Never invoke IMMDeviceEnumerator / IMMDevice::Activate / RegisterControlChangeNotify inside
    // MMDevApi notification callbacks: MMDevApi holds an internal lock here and re-entering it deadlocks.
    rebindNeeded_.store(true, std::memory_order_release);
    deviceRevision_.fetch_add(1, std::memory_order_release);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE EndpointMonitor::OnDeviceAdded(LPCWSTR /*pwstrDeviceId*/) {
    if (stopping_.load(std::memory_order_acquire)) return S_OK;
    if (autoHookEndpoints_) {
        rescanNeeded_.store(true, std::memory_order_release);
    }
    rebindNeeded_.store(true, std::memory_order_release);
    deviceRevision_.fetch_add(1, std::memory_order_release);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE EndpointMonitor::OnDeviceRemoved(LPCWSTR /*pwstrDeviceId*/) {
    if (stopping_.load(std::memory_order_acquire)) return S_OK;
    rebindNeeded_.store(true, std::memory_order_release);
    deviceRevision_.fetch_add(1, std::memory_order_release);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE EndpointMonitor::OnDefaultDeviceChanged(
    EDataFlow flow, ERole role, LPCWSTR /*pwstrDefaultDeviceId*/) {
    if (stopping_.load(std::memory_order_acquire)) return S_OK;
    if (flow == eRender && (role == eConsole || role == eMultimedia)) {
        rebindNeeded_.store(true, std::memory_order_release);
        deviceRevision_.fetch_add(1, std::memory_order_release);
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE EndpointMonitor::OnPropertyValueChanged(LPCWSTR /*pwstrDeviceId*/, const PROPERTYKEY key) {
    if (stopping_.load(std::memory_order_acquire)) return S_OK;
    if (key.fmtid == PKEY_Device_FriendlyName.fmtid && key.pid == PKEY_Device_FriendlyName.pid) {
        rebindNeeded_.store(true, std::memory_order_release);
        deviceRevision_.fetch_add(1, std::memory_order_release);
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE EndpointMonitor::OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) {
    if (pNotify == nullptr || stopping_.load(std::memory_order_acquire)) return S_OK;
    // Defer volume readout + shared memory publish to pollDefaultEndpoint() outside COM callback.
    volumeRefreshNeeded_.store(true, std::memory_order_release);
    return S_OK;
}

} // namespace undulate::service
