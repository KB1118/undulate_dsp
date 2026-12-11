#include "undulate/tray/TrayApp.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace undulate::tray {

namespace {

constexpr UINT kTrayCallbackMsg = WM_APP + 1;
constexpr UINT_PTR kPollTimerId = 1;
constexpr UINT kTrayIconId = 1001;

constexpr UINT kCmdOpenWebUi = 2001;
constexpr UINT kCmdMasterToggle = 2002;
constexpr UINT kCmdStartupToggle = 2003;
constexpr UINT kCmdExit = 2004;
constexpr UINT kCmdStartService = 2005;
constexpr UINT kCmdProfileOff = 2010;
constexpr UINT kCmdProfileBase = 2100; // 2100 .. 2499
constexpr UINT kCmdQuickToggleBase = 2500;
constexpr UINT kCmdDeviceBase = 2600;  // 2600 .. 2699

constexpr UINT kMsgStateChanged = WM_APP + 2;
constexpr UINT kMsgSyncDevice = WM_APP + 3;
constexpr UINT kMsgSnapshotUpdated = WM_APP + 4;

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

} // namespace

TrayApp::TrayApp(ProfileManager& profiles, HttpWsServer& server)
    : profiles_(profiles), server_(server) {}

TrayApp::~TrayApp() {
    stopMonitor_.store(true, std::memory_order_release);
    if (monitorThread_.joinable()) {
        monitorThread_.join();
    }
    removeTrayIcon();
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (iconActive_ != nullptr) DestroyIcon(iconActive_);
    if (iconBypassed_ != nullptr) DestroyIcon(iconBypassed_);
}

void TrayApp::removeTrayIcon() {
    if (trayIconAdded_ && hwnd_ != nullptr) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayIconAdded_ = false;
    }
}

HICON TrayApp::createWaveIcon(bool active) const {
    constexpr int kSize = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = kSize;
    bi.bV5Height = -kSize; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP colorBmp = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!colorBmp || !bits) return LoadIconW(nullptr, IDI_APPLICATION);

    auto* pixels = static_cast<uint32_t*>(bits);
    std::memset(pixels, 0, kSize * kSize * sizeof(uint32_t));

    // Rounded dark circle badge + undulating sine wave glyph
    const uint32_t bgColor = active ? 0xFF1F2430 : 0xFF262626;
    const uint32_t borderColor = active ? 0xFF7AA2F7 : 0xFF6B7280;
    const uint32_t waveColor = active ? 0xFFA8C7FA : 0xFF9CA3AF;

    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float dx = (x + 0.5f) - 16.0f;
            const float dy = (y + 0.5f) - 16.0f;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist <= 14.5f) {
                pixels[y * kSize + x] = (dist >= 13.0f) ? borderColor : bgColor;
            }
        }
    }

    // Draw smooth double-crest undulating wave across the center
    for (int x = 6; x <= 25; ++x) {
        const float t = static_cast<float>(x - 6) / 19.0f;
        const float env = std::sin(t * 3.1415926f);
        const float waveY = 16.0f - 6.0f * env * std::sin(t * 3.1415926f * 2.5f);
        for (int dy = -1; dy <= 1; ++dy) {
            const int py = static_cast<int>(std::round(waveY)) + dy;
            if (py >= 4 && py < kSize - 4) {
                pixels[py * kSize + x] = waveColor;
            }
        }
    }

    HBITMAP maskBmp = CreateBitmap(kSize, kSize, 1, 1, nullptr);
    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = colorBmp;
    ii.hbmMask = maskBmp;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return hIcon ? hIcon : LoadIconW(nullptr, IDI_APPLICATION);
}

bool TrayApp::isServiceRunning() const {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, L"UndulateService", SERVICE_QUERY_STATUS);
    bool running = false;
    if (svc) {
        SERVICE_STATUS status{};
        if (QueryServiceStatus(svc, &status)) {
            running = (status.dwCurrentState == SERVICE_RUNNING);
        }
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    return running;
}

bool TrayApp::ensureServiceRunning(bool allowUacFallback) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;

    SC_HANDLE svc = OpenServiceW(scm, L"UndulateService", SERVICE_QUERY_STATUS | SERVICE_START);
    if (!svc) {
        const DWORD err = GetLastError();
        CloseServiceHandle(scm);
        if (err == ERROR_ACCESS_DENIED && allowUacFallback) {
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_NOCLOSEPROCESS;
            sei.lpVerb = L"runas";
            sei.lpFile = L"sc.exe";
            sei.lpParameters = L"start UndulateService";
            sei.nShow = SW_HIDE;
            if (ShellExecuteExW(&sei) && sei.hProcess) {
                WaitForSingleObject(sei.hProcess, 6000);
                CloseHandle(sei.hProcess);
            }
            return isServiceRunning();
        }
        return false;
    }

    SERVICE_STATUS status{};
    bool running = false;
    if (QueryServiceStatus(svc, &status)) {
        if (status.dwCurrentState == SERVICE_RUNNING) {
            running = true;
        } else {
            if (status.dwCurrentState == SERVICE_STOPPED) {
                StartServiceW(svc, 0, nullptr);
            }
            for (int i = 0; i < 20; ++i) {
                Sleep(150);
                if (!QueryServiceStatus(svc, &status)) break;
                if (status.dwCurrentState == SERVICE_RUNNING) {
                    running = true;
                    break;
                }
            }
        }
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return running;
}

bool TrayApp::sendServicePipeCommand(const char* command, std::string* outReply) {
    if (command == nullptr) return false;
    if (!WaitNamedPipeW(undulate::ipc::kServiceControlPipeNameW, 600)) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            return false;
        }
    }

    HANDLE pipe = CreateFileW(
        undulate::ipc::kServiceControlPipeNameW,
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
        return false;
    }

    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

    DWORD written = 0;
    const DWORD len = static_cast<DWORD>(std::strlen(command));
    BOOL ok = WriteFile(pipe, command, len, &written, nullptr);
    if (ok && outReply != nullptr) {
        char buf[256]{};
        DWORD readBytes = 0;
        if (ReadFile(pipe, buf, sizeof(buf) - 1, &readBytes, nullptr) && readBytes > 0) {
            outReply->assign(buf, readBytes);
        }
    }
    CloseHandle(pipe);
    return ok != FALSE;
}

void TrayApp::stopServiceGracefully() {
    // Ask UndulateService to shut down cleanly via control pipe (works without elevation).
    std::string reply;
    sendServicePipeCommand("SHUTDOWN\n", &reply);

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return;
    SC_HANDLE svc = OpenServiceW(scm, L"UndulateService", SERVICE_QUERY_STATUS | SERVICE_STOP);
    if (!svc) {
        svc = OpenServiceW(scm, L"UndulateService", SERVICE_QUERY_STATUS);
    }
    if (svc) {
        SERVICE_STATUS status{};
        if (QueryServiceStatus(svc, &status) &&
            status.dwCurrentState != SERVICE_STOPPED &&
            reply.empty()) {
            ControlService(svc, SERVICE_CONTROL_STOP, &status);
        }
        for (int i = 0; i < 20; ++i) {
            if (!QueryServiceStatus(svc, &status) || status.dwCurrentState == SERVICE_STOPPED) {
                break;
            }
            Sleep(100);
        }
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
}

void TrayApp::monitorThreadMain() {
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto* monitor = new undulate::service::EndpointMonitor(false, false);
    monitor->start();

    std::string prevId;
    std::string prevName;
    float prevVol = -999.0f;
    uint64_t prevRev = 0;
    uint64_t lastRescanRev = 0;
    uint32_t tick = 0;

    while (!stopMonitor_.load(std::memory_order_acquire)) {
        monitor->pollDefaultEndpoint();

        std::wstring wId, wName;
        float volDb = 0.0f;
        float scalar = 1.0f;
        monitor->currentDefaultDevice(wId, wName, volDb, scalar);
        if (scalar <= 0.001f) volDb = -60.0f;

        const uint64_t curRev = monitor->deviceRevision();
        const std::string idUtf8 = wideToUtf8(wId);
        const std::string nameUtf8 = wideToUtf8(wName);
        const bool devChanged = (idUtf8 != prevId) || (nameUtf8 != prevName);
        const bool volChanged = (std::abs(volDb - prevVol) > 0.2f);
        const bool listChanged = (curRev != prevRev);

        if (devChanged || volChanged || listChanged || (tick % 8 == 0)) {
            auto eps = monitor->listActiveEndpoints();
            bool needRescan = false;
            for (const auto& ep : eps) {
                if (ep.isDefault && !ep.isHooked) {
                    needRescan = true;
                    break;
                }
            }
            if (needRescan && curRev != lastRescanRev) {
                lastRescanRev = curRev;
                std::string reply;
                if (sendServicePipeCommand("RESCAN\n", &reply) && reply.find("MODIFIED") != std::string::npos) {
                    eps = monitor->listActiveEndpoints();
                }
            }

            std::lock_guard<std::mutex> lock(snapshotMutex_);
            snapshotEndpoints_ = std::move(eps);
            snapshotDevId_ = idUtf8;
            snapshotDevName_ = nameUtf8;
            snapshotVolDb_ = volDb;
            snapshotValid_ = true;
            prevRev = curRev;
        }

        if ((devChanged || volChanged || listChanged) && hwnd_ != nullptr && !stopMonitor_.load(std::memory_order_acquire)) {
            prevId = idUtf8;
            prevName = nameUtf8;
            prevVol = volDb;
            PostMessageW(hwnd_, kMsgSnapshotUpdated, 0, 0);
        }

        ++tick;
        for (int i = 0; i < 5 && !stopMonitor_.load(std::memory_order_acquire); ++i) {
            Sleep(50);
        }
    }

    monitor->stop();
    monitor->Release();
    if (SUCCEEDED(hrCo)) {
        CoUninitialize();
    }
}

bool TrayApp::createAndRun() {
    // Ensure UndulateService is running before attaching to shared memory.
    ensureServiceRunning(true);
    profiles_.ensureGlobalSharedMemorySynced();

    const wchar_t* kClassName = L"UndulateTrayWindowClass";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TrayApp::windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        0, kClassName, L"Undulate", 0,
        0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) return false;

    iconActive_ = createWaveIcon(true);
    iconBypassed_ = createWaveIcon(false);

    stopMonitor_.store(false, std::memory_order_release);
    monitorThread_ = std::thread(&TrayApp::monitorThreadMain, this);

    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = kTrayIconId;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = kTrayCallbackMsg;
    updateTrayIcon();
    trayIconAdded_ = (Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE);

    server_.setOnStateChanged([this]() {
        if (hwnd_ && !exiting_) PostMessageW(hwnd_, kMsgStateChanged, 0, 0);
    });
    server_.setOnSyncDeviceRequested([this]() {
        if (hwnd_ && !exiting_) PostMessageW(hwnd_, kMsgSyncDevice, 0, 0);
    });

    SetTimer(hwnd_, kPollTimerId, 500, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Ensure monitor thread and UndulateService stop cleanly before returning.
    stopMonitor_.store(true, std::memory_order_release);
    if (monitorThread_.joinable()) {
        monitorThread_.join();
    }
    stopServiceGracefully();
    removeTrayIcon();
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    return true;
}

LRESULT CALLBACK TrayApp::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TrayApp* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<TrayApp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<TrayApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->handleMessage(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayApp::handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case kTrayCallbackMsg:
        if (exiting_) return 0;
        if (lParam == WM_LBUTTONUP || lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            showContextMenu();
        } else if (lParam == WM_LBUTTONDBLCLK) {
            openWebUi();
        }
        return 0;

    case kMsgStateChanged:
        if (exiting_) return 0;
        if (menuOpen_) {
            pendingUiSync_ = true;
            return 0;
        }
        updateTrayIcon();
        Shell_NotifyIconW(NIM_MODIFY, &nid_);
        return 0;

    case kMsgSyncDevice:
        if (exiting_) return 0;
        if (menuOpen_) {
            pendingUiSync_ = true;
            return 0;
        }
        {
            // Sync immediately from ProfileManager if Web UI initiated a device switch
            // so stale snapshotDevId_ does not bounce back to the previous device.
            const auto cur = profiles_.activeDeviceState();
            if (!cur.deviceId.empty() && cur.deviceId != "default") {
                std::lock_guard<std::mutex> lock(snapshotMutex_);
                snapshotDevId_ = cur.deviceId;
                if (!cur.deviceName.empty()) {
                    snapshotDevName_ = cur.deviceName;
                }
                const std::wstring wCurId = utf8ToWide(cur.deviceId);
                for (auto& ep : snapshotEndpoints_) {
                    ep.isDefault = (ep.id == wCurId);
                    if (ep.isDefault) {
                        snapshotVolDb_ = (ep.volumeScalar <= 0.001f) ? -60.0f : ep.volumeDb;
                    }
                }
                snapshotValid_ = true;
            }
        }
        syncDeviceAndVolume();
        return 0;

    case kMsgSnapshotUpdated:
        if (exiting_) return 0;
        if (menuOpen_) {
            pendingUiSync_ = true;
            return 0;
        }
        syncDeviceAndVolume();
        return 0;

    case WM_TIMER:
        if (exiting_) return 0;
        if (wParam == kPollTimerId) {
            if (menuOpen_) {
                pendingUiSync_ = true;
                return 0;
            }
            syncDeviceAndVolume();
        }
        return 0;

    case WM_COMMAND: {
        const UINT cmd = LOWORD(wParam);
        auto cfg = profiles_.activeConfig();
        bool changed = false;

        if (cmd == kCmdOpenWebUi) {
            openWebUi();
        } else if (cmd == kCmdStartService) {
            ensureServiceRunning(true);
            profiles_.ensureGlobalSharedMemorySynced();
            changed = true;
        } else if (cmd == kCmdMasterToggle) {
            cfg.masterEnabled = !cfg.masterEnabled;
            profiles_.updateActiveConfig(cfg);
            changed = true;
        } else if (cmd == kCmdStartupToggle) {
            auto s = profiles_.settings();
            s.launchAtStartup = !s.launchAtStartup;
            profiles_.updateSettings(s);
            changed = true;
        } else if (cmd == kCmdExit) {
            exiting_ = true;
            KillTimer(hwnd, kPollTimerId);
            removeTrayIcon();
            profiles_.bypassSharedMemoryForExit();
            stopMonitor_.store(true, std::memory_order_release);
            PostQuitMessage(0);
            return 0;
        } else if (cmd == kCmdProfileOff) {
            profiles_.activateProfile("");
            changed = true;
        } else if (cmd >= kCmdProfileBase && cmd < kCmdProfileBase + menuProfileIds_.size()) {
            profiles_.activateProfile(menuProfileIds_[cmd - kCmdProfileBase]);
            changed = true;
        } else if (cmd >= kCmdDeviceBase && cmd < kCmdDeviceBase + menuDeviceIds_.size()) {
            const size_t idx = cmd - kCmdDeviceBase;
            const std::wstring devId = menuDeviceIds_[idx];
            const std::string devName = (idx < menuDeviceNames_.size()) ? menuDeviceNames_[idx] : std::string{};
            if (undulate::service::EndpointMonitor::setDefaultEndpoint(devId)) {
                Sleep(60);
                std::lock_guard<std::mutex> lock(snapshotMutex_);
                snapshotDevId_ = wideToUtf8(devId);
                if (!devName.empty()) {
                    snapshotDevName_ = devName;
                }
                for (auto& ep : snapshotEndpoints_) {
                    ep.isDefault = (ep.id == devId);
                    if (ep.isDefault) {
                        snapshotVolDb_ = (ep.volumeScalar <= 0.001f) ? -60.0f : ep.volumeDb;
                    }
                }
            }
            syncDeviceAndVolume();
        } else if (cmd >= kCmdQuickToggleBase && cmd < kCmdQuickToggleBase + 9) {
            switch (cmd - kCmdQuickToggleBase) {
            case 0: cfg.autoEq.enabled = !cfg.autoEq.enabled; break;
            case 1: cfg.graphicEq.enabled = !cfg.graphicEq.enabled; break;
            case 2: cfg.equalLoudness.enabled = !cfg.equalLoudness.enabled; break;
            case 3: cfg.bassTuner.enabled = !cfg.bassTuner.enabled; break;
            case 4: cfg.virtualizer.enabled = !cfg.virtualizer.enabled; break;
            case 5: cfg.reverberation.enabled = !cfg.reverberation.enabled; break;
            case 6: cfg.inputGain.enabled = !cfg.inputGain.enabled; break;
            case 7: cfg.limiter.enabled = !cfg.limiter.enabled; break;
            case 8: cfg.channelBalance.enabled = !cfg.channelBalance.enabled; break;
            }
            profiles_.updateActiveConfig(cfg);
            changed = true;
        }

        if (changed) {
            updateTrayIcon();
            Shell_NotifyIconW(NIM_MODIFY, &nid_);
            server_.broadcastState();
        }
        return 0;
    }

    case WM_DESTROY:
        KillTimer(hwnd, kPollTimerId);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void TrayApp::updateTrayIcon() {
    const auto state = profiles_.activeDeviceState();
    const bool active = state.config.masterEnabled;
    nid_.hIcon = active ? iconActive_ : iconBypassed_;

    const std::string tip = "Undulate - " + std::string(active ? "On" : "Off") + " (" + state.deviceName + ")";
    const std::wstring wTip = utf8ToWide(tip);
    wcsncpy_s(nid_.szTip, wTip.c_str(), _TRUNCATE);
}

void TrayApp::syncDeviceAndVolume() {
    profiles_.ensureGlobalSharedMemorySynced();

    std::string devId;
    std::string devName;
    float volDb = 0.0f;
    bool haveSnapshot = false;

    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        if (snapshotValid_ && !snapshotDevId_.empty()) {
            devId = snapshotDevId_;
            devName = snapshotDevName_;
            volDb = snapshotVolDb_;
            haveSnapshot = true;
        }
    }

    if (!haveSnapshot) {
        const auto rt = profiles_.readRuntimeInfo();
        if (rt.activeEndpointId[0] != '\0') {
            devId = rt.activeEndpointId;
            devName = rt.activeEndpointName;
            volDb = (rt.windowsVolumeScalar <= 0.001f) ? -60.0f : rt.windowsVolumeDb;
        }
    }

    if (!devId.empty()) {
        bool shouldBroadcast = false;
        if (devId != lastEndpointId_ || (!devName.empty() && devName != lastEndpointName_)) {
            lastEndpointId_ = devId;
            if (!devName.empty()) {
                lastEndpointName_ = devName;
            }
            profiles_.onActiveDeviceChanged(devId, devName);
            updateTrayIcon();
            Shell_NotifyIconW(NIM_MODIFY, &nid_);
            shouldBroadcast = true;
        }
        if (std::abs(volDb - lastVolumeDb_) > 0.2f) {
            lastVolumeDb_ = volDb;
            profiles_.onWindowsVolumeChanged(volDb);
            shouldBroadcast = true;
        }
        if (shouldBroadcast) {
            server_.broadcastState();
        }
    }
}

void TrayApp::showContextMenu() {
    if (menuOpen_) return;

    const auto state = profiles_.activeDeviceState();
    const auto& cfg = state.config;
    const auto allProfiles = profiles_.listProfiles();
    const auto settings = profiles_.settings();
    const bool svcRunning = isServiceRunning();

    std::vector<undulate::service::AudioEndpointInfo> endpoints;
    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        endpoints = snapshotEndpoints_;
    }

    HMENU menu = CreatePopupMenu();
    HMENU deviceSub = CreatePopupMenu();
    HMENU profileSub = CreatePopupMenu();
    HMENU togglesSub = CreatePopupMenu();

    menuDeviceIds_.clear();
    menuDeviceNames_.clear();
    for (size_t i = 0; i < endpoints.size() && i < 64; ++i) {
        const auto& ep = endpoints[i];
        menuDeviceIds_.push_back(ep.id);
        menuDeviceNames_.push_back(wideToUtf8(ep.friendlyName));
        const std::wstring label = ep.friendlyName + (ep.isHooked ? L"" : L" (unhooked)");
        AppendMenuW(deviceSub, MF_STRING | (ep.isDefault ? MF_CHECKED : 0),
                    kCmdDeviceBase + static_cast<UINT>(i), label.c_str());
    }
    if (endpoints.empty()) {
        AppendMenuW(deviceSub, MF_STRING | MF_DISABLED | MF_GRAYED, 0, L"No active output devices");
    }
    const std::wstring devLabel = L"Output: " + utf8ToWide(state.deviceName);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(deviceSub), devLabel.c_str());
    if (!svcRunning) {
        AppendMenuW(menu, MF_STRING, kCmdStartService, L"Start Audio Service (Stopped)");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (cfg.masterEnabled ? MF_CHECKED : 0),
                kCmdMasterToggle, cfg.masterEnabled ? L"Undulate: On" : L"Undulate: Off");
    AppendMenuW(menu, MF_STRING, kCmdOpenWebUi, L"Open Web UI");
    SetMenuDefaultItem(menu, kCmdOpenWebUi, FALSE);

    // Switch EQ Profile hover submenu
    AppendMenuW(profileSub, MF_STRING | (state.activeEqProfileId.empty() ? MF_CHECKED : 0),
                kCmdProfileOff, L"None (Off)");
    menuProfileIds_.clear();
    if (!allProfiles.empty()) {
        AppendMenuW(profileSub, MF_SEPARATOR, 0, nullptr);
    }
    const size_t maxProfiles = std::min<size_t>(allProfiles.size(), 350);
    for (size_t i = 0; i < maxProfiles; ++i) {
        const auto& p = allProfiles[i];
        menuProfileIds_.push_back(p.id);
        const bool isSelected = (p.id == state.activeEqProfileId) && cfg.autoEq.enabled;
        const std::wstring wName = utf8ToWide(p.name);
        AppendMenuW(profileSub, MF_STRING | (isSelected ? MF_CHECKED : 0),
                    kCmdProfileBase + static_cast<UINT>(i), wName.c_str());
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(profileSub), L"Switch EQ Profile");

    // Quick Toggles hover submenu
    auto addToggle = [&](UINT offset, const wchar_t* label, bool on) {
        AppendMenuW(togglesSub, MF_STRING | (on ? MF_CHECKED : 0), kCmdQuickToggleBase + offset, label);
    };
    addToggle(0, L"AutoEq", cfg.autoEq.enabled);
    addToggle(1, L"Graphic equalizer", cfg.graphicEq.enabled);
    addToggle(2, L"Equal loudness", cfg.equalLoudness.enabled);
    addToggle(3, L"Bass tuner", cfg.bassTuner.enabled);
    addToggle(4, L"Virtualizer", cfg.virtualizer.enabled);
    addToggle(5, L"Reverberation", cfg.reverberation.enabled);
    addToggle(6, L"Input gain", cfg.inputGain.enabled);
    addToggle(7, L"Limiter", cfg.limiter.enabled);
    addToggle(8, L"Channel balance", cfg.channelBalance.enabled);
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(togglesSub), L"Quick Toggles");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (settings.launchAtStartup ? MF_CHECKED : 0),
                kCmdStartupToggle, L"Launch at startup");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    menuOpen_ = true;
    pendingUiSync_ = false;
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    menuOpen_ = false;
    PostMessageW(hwnd_, WM_NULL, 0, 0);

    DestroyMenu(menu);

    if (pendingUiSync_) {
        pendingUiSync_ = false;
        PostMessageW(hwnd_, kMsgSyncDevice, 0, 0);
    }
}

void TrayApp::openWebUi() {
    const std::wstring url = L"http://127.0.0.1:" + std::to_wstring(server_.boundPort());
    if (profiles_.settings().openMode == "app_window") {
        const std::wstring appArg = L"--app=" + url;
        // Try launching Microsoft Edge in standalone app-window mode; fall back to default browser.
        HINSTANCE res = ShellExecuteW(nullptr, L"open", L"msedge.exe", appArg.c_str(), nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) > 32) {
            return;
        }
    }
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace undulate::tray
