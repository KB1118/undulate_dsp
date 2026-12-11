#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <devicetopology.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::atomic<bool> g_stop{false};
HANDLE g_wakeEvent = nullptr;

BOOL WINAPI consoleCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop.store(true, std::memory_order_release);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
        return TRUE;
    }
    return FALSE;
}

std::string timestampStr() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u.%03u",
                  st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buf;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring extractGuid(const std::wstring& id) {
    const size_t pos = id.rfind(L".{");
    return (pos != std::wstring::npos) ? id.substr(pos + 1) : id;
}

std::wstring queryFriendlyName(IMMDevice* dev) {
    if (!dev) return L"(null)";
    IPropertyStore* props = nullptr;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &props)) || !props) return L"Audio Device";
    PROPVARIANT v;
    PropVariantInit(&v);
    std::wstring name = L"Audio Device";
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) {
        name = v.pwszVal;
    }
    PropVariantClear(&v);
    props->Release();
    return name;
}

std::wstring queryDefaultId(IMMDeviceEnumerator* en, ERole role) {
    if (!en) return {};
    IMMDevice* dev = nullptr;
    std::wstring id;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, role, &dev)) && dev) {
        LPWSTR raw = nullptr;
        if (SUCCEEDED(dev->GetId(&raw)) && raw) {
            id = raw;
            CoTaskMemFree(raw);
        }
        dev->Release();
    }
    return id;
}

// Queries hardware jack / connector presence via IDeviceTopology when supported by the driver.
// Returns: 1 = connected, 0 = disconnected, -1 = unknown/not supported (e.g. Bluetooth/virtual).
int queryJackConnected(IMMDevice* dev) {
    if (!dev) return -1;
    IDeviceTopology* topo = nullptr;
    if (FAILED(dev->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**>(&topo))) || !topo) {
        return -1;
    }
    int result = -1;
    IConnector* conn = nullptr;
    if (SUCCEEDED(topo->GetConnector(0, &conn)) && conn) {
        IConnector* peer = nullptr;
        if (SUCCEEDED(conn->GetConnectedTo(&peer)) && peer) {
            IKsJackDescription* jack = nullptr;
            if (SUCCEEDED(peer->QueryInterface(__uuidof(IKsJackDescription),
                                               reinterpret_cast<void**>(&jack))) && jack) {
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

int countActiveAudioSessions(IMMDevice* dev) {
    if (!dev) return 0;
    IAudioSessionManager2* mgr = nullptr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**>(&mgr))) || !mgr) {
        return 0;
    }
    int activeCount = 0;
    IAudioSessionEnumerator* enumSess = nullptr;
    if (SUCCEEDED(mgr->GetSessionEnumerator(&enumSess)) && enumSess) {
        int count = 0;
        enumSess->GetCount(&count);
        for (int i = 0; i < count; ++i) {
            IAudioSessionControl* ctrl = nullptr;
            if (SUCCEEDED(enumSess->GetSession(i, &ctrl)) && ctrl) {
                AudioSessionState st = AudioSessionStateInactive;
                if (SUCCEEDED(ctrl->GetState(&st)) && st == AudioSessionStateActive) {
                    ++activeCount;
                }
                ctrl->Release();
            }
        }
        enumSess->Release();
    }
    mgr->Release();
    return activeCount;
}

float queryPeakMeter(IMMDevice* dev) {
    if (!dev) return 0.0f;
    IAudioMeterInformation* meter = nullptr;
    float peak = 0.0f;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**>(&meter))) && meter) {
        meter->GetPeakValue(&peak);
        meter->Release();
    }
    return peak;
}

struct EndpointSnapshot {
    std::wstring id;
    std::wstring guid;
    std::wstring name;
    bool isDefMultimedia = false;
    bool isDefConsole = false;
    bool isDefComm = false;
    int jackConnected = -1;
    int activeSessions = 0;
    float peak = 0.0f;
    int volPct = 0;
};

class ProbeClient final : public IMMNotificationClient {
public:
    explicit ProbeClient(IMMDeviceEnumerator* en) : enum_(en) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ref_.fetch_add(1) + 1; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = ref_.fetch_sub(1) - 1;
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(IMMNotificationClient))) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR id, DWORD dwNewState) override {
        logEvent("OnDeviceStateChanged", id, "newState=" + std::to_string(dwNewState));
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR id) override {
        logEvent("OnDeviceAdded", id, "");
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR id) override {
        logEvent("OnDeviceRemoved", id, "");
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR id) override {
        if (flow != eRender) return S_OK;
        const char* roleName = (role == eConsole) ? "eConsole" : (role == eMultimedia ? "eMultimedia" : "eComm");
        logEvent("OnDefaultDeviceChanged", id, std::string("role=") + roleName);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR id, const PROPERTYKEY key) override {
        if (key.fmtid == PKEY_Device_FriendlyName.fmtid && key.pid == PKEY_Device_FriendlyName.pid) {
            logEvent("OnPropertyValueChanged(Name)", id, "");
        }
        return S_OK;
    }

private:
    void logEvent(const char* kind, LPCWSTR id, const std::string& extra) {
        std::wstring wName;
        if (enum_ && id) {
            IMMDevice* dev = nullptr;
            if (SUCCEEDED(enum_->GetDevice(id, &dev)) && dev) {
                wName = queryFriendlyName(dev);
                dev->Release();
            }
        }
        {
            std::lock_guard<std::mutex> lock(logMutex_);
            std::cout << "[" << timestampStr() << "] [EVENT] " << kind;
            if (!wName.empty()) std::cout << " \"" << wideToUtf8(wName) << "\"";
            if (id) std::cout << " " << wideToUtf8(extractGuid(id));
            if (!extra.empty()) std::cout << " (" << extra << ")";
            std::cout << "\n" << std::flush;
        }
        if (g_wakeEvent) SetEvent(g_wakeEvent);
    }

    std::atomic<ULONG> ref_{1};
    IMMDeviceEnumerator* enum_;
    std::mutex logMutex_;
};

std::vector<EndpointSnapshot> collectActiveEndpoints(IMMDeviceEnumerator* en) {
    std::vector<EndpointSnapshot> out;
    if (!en) return out;

    const std::wstring defMM = queryDefaultId(en, eMultimedia);
    const std::wstring defCon = queryDefaultId(en, eConsole);
    const std::wstring defCom = queryDefaultId(en, eCommunications);

    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
        UINT count = 0;
        col->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (SUCCEEDED(col->Item(i, &dev)) && dev) {
                EndpointSnapshot ep;
                LPWSTR raw = nullptr;
                if (SUCCEEDED(dev->GetId(&raw)) && raw) {
                    ep.id = raw;
                    ep.guid = extractGuid(ep.id);
                    CoTaskMemFree(raw);
                }
                ep.name = queryFriendlyName(dev);
                ep.isDefMultimedia = (!defMM.empty() && ep.id == defMM);
                ep.isDefConsole = (!defCon.empty() && ep.id == defCon);
                ep.isDefComm = (!defCom.empty() && ep.id == defCom);
                ep.jackConnected = queryJackConnected(dev);
                ep.activeSessions = countActiveAudioSessions(dev);
                ep.peak = queryPeakMeter(dev);

                IAudioEndpointVolume* vol = nullptr;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                            reinterpret_cast<void**>(&vol))) && vol) {
                    float scalar = 0.0f;
                    vol->GetMasterVolumeLevelScalar(&scalar);
                    ep.volPct = static_cast<int>(std::round(scalar * 100.0f));
                    vol->Release();
                }

                out.push_back(std::move(ep));
                dev->Release();
            }
        }
        col->Release();
    }
    return out;
}

struct SelectionResult {
    std::wstring id;
    std::wstring guid;
    std::wstring name;
    std::string reason;
};

SelectionResult resolveActiveSelection(const std::vector<EndpointSnapshot>& eps) {
    SelectionResult res;
    if (eps.empty()) {
        res.name = L"No Output Device";
        res.reason = "no active endpoints";
        return res;
    }

    // 1. If a single endpoint is actively producing audio (peak > 0.0005), prefer it if it matches default or is only playing device
    int playingIdx = -1;
    int playingCount = 0;
    for (size_t i = 0; i < eps.size(); ++i) {
        if (eps[i].peak > 0.0005f) {
            playingIdx = static_cast<int>(i);
            ++playingCount;
        }
    }
    if (playingCount == 1 && eps[playingIdx].jackConnected != 0) {
        const auto& ep = eps[playingIdx];
        return {ep.id, ep.guid, ep.name, "live audio stream active"};
    }

    // 2. Otherwise prefer Windows eMultimedia default (checking jackConnected != 0)
    for (const auto& ep : eps) {
        if (ep.isDefMultimedia && ep.jackConnected != 0) {
            return {ep.id, ep.guid, ep.name, "Windows eMultimedia default"};
        }
    }

    // 3. Fallback to eConsole default (even if jack unknown)
    for (const auto& ep : eps) {
        if (ep.isDefConsole && ep.jackConnected != 0) {
            return {ep.id, ep.guid, ep.name, "Windows eConsole default"};
        }
    }

    // 4. Fallback to eMultimedia regardless of jack status
    for (const auto& ep : eps) {
        if (ep.isDefMultimedia) {
            return {ep.id, ep.guid, ep.name, "Windows eMultimedia default (jack=0)"};
        }
    }

    return {eps[0].id, eps[0].guid, eps[0].name, "first active endpoint"};
}

std::string buildEndpointsSignature(const std::vector<EndpointSnapshot>& eps) {
    std::ostringstream oss;
    for (const auto& ep : eps) {
        oss << wideToUtf8(ep.guid) << ":" << wideToUtf8(ep.name)
            << ":mm=" << ep.isDefMultimedia
            << ":con=" << ep.isDefConsole
            << ":jack=" << ep.jackConnected
            << ":sess=" << ep.activeSessions
            << ":play=" << (ep.peak > 0.0005f)
            << ";";
    }
    return oss.str();
}

} // namespace

int main(int argc, char* argv[]) {
    const bool runOnce = (argc >= 2 && std::string(argv[1]) == "--once");
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    SetConsoleCtrlHandler(consoleCtrl, TRUE);

    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) || !enumerator) {
        std::cerr << "Failed to create MMDeviceEnumerator.\n";
        CoUninitialize();
        return 1;
    }

    auto* client = new ProbeClient(enumerator);
    enumerator->RegisterEndpointNotificationCallback(client);

    std::cout << "======================================================================\n";
    std::cout << " Undulate Windows Audio Device Detection Probe\n";
    std::cout << " Plug/unplug headphones, connect/disconnect Bluetooth, or play audio.\n";
    std::cout << " Press Ctrl+C to exit.\n";
    std::cout << "======================================================================\n\n";

    std::wstring lastSelId;
    std::string lastReason;
    std::string lastSig;

    while (!g_stop.load(std::memory_order_acquire)) {
        const auto eps = collectActiveEndpoints(enumerator);
        const auto sel = resolveActiveSelection(eps);
        const std::string sig = buildEndpointsSignature(eps);

        if (sel.id != lastSelId || sel.reason != lastReason || sig != lastSig) {
            std::cout << "[" << timestampStr() << "] SELECTED: \"" << wideToUtf8(sel.name)
                      << "\" | GUID=" << wideToUtf8(sel.guid)
                      << " | Reason=" << sel.reason << "\n";
            std::cout << "  Active Windows Endpoints (" << eps.size() << "):\n";
            for (const auto& ep : eps) {
                const char* jackStr = (ep.jackConnected == 1) ? "Connected" : (ep.jackConnected == 0 ? "Disconnected" : "N/A");
                std::cout << "    " << (ep.id == sel.id ? "* " : "  ")
                          << wideToUtf8(ep.name)
                          << " | " << wideToUtf8(ep.guid)
                          << " | MM=" << (ep.isDefMultimedia ? "Y" : "N")
                          << " Con=" << (ep.isDefConsole ? "Y" : "N")
                          << " | Jack=" << jackStr
                          << " | ActiveSessions=" << ep.activeSessions
                          << " | Playing=" << (ep.peak > 0.0005f ? "Y" : "N")
                          << " | Vol=" << ep.volPct << "%\n";
            }
            std::cout << "\n" << std::flush;

            lastSelId = sel.id;
            lastReason = sel.reason;
            lastSig = sig;
        }

        if (runOnce) break;
        WaitForSingleObject(g_wakeEvent, 350);
    }

    enumerator->UnregisterEndpointNotificationCallback(client);
    enumerator->Release();
    client->Release();
    CloseHandle(g_wakeEvent);
    CoUninitialize();
    return 0;
}
