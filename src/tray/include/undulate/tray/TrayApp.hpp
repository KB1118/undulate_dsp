#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include "undulate/service/EndpointMonitor.hpp"
#include "undulate/tray/HttpWsServer.hpp"
#include "undulate/tray/ProfileManager.hpp"

#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace undulate::tray {

// Resident Windows System Tray application with hover submenus for device switching,
// EQ profile switching, quick module toggles, Launch at Startup, and Open Web UI.
class TrayApp {
public:
    static constexpr const wchar_t* kTrayWindowClassName = L"UndulateTrayWindowClass";
    static constexpr const wchar_t* kTrayWindowTitle = L"Undulate";
    static constexpr UINT kMsgRestoreTray = WM_APP + 5;

    TrayApp(ProfileManager& profiles, HttpWsServer& server);
    ~TrayApp();

    bool createAndRun();
    void openWebUi();

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void monitorThreadMain();
    bool isServiceRunning() const;
    bool ensureServiceRunning(bool allowUacFallback);
    static bool sendServicePipeCommand(const char* command, std::string* outReply = nullptr);
    void stopServiceGracefully();
    void ensureTrayIcon();
    void removeTrayIcon();
    void updateTrayIcon();
    void showContextMenu();
    void syncDeviceAndVolume();
    HICON createWaveIcon(bool active) const;

    HWND hwnd_ = nullptr;
    NOTIFYICONDATAW nid_{};
    UINT taskbarCreatedMsg_ = 0;
    bool trayIconAdded_ = false;
    bool exiting_ = false;
    HICON iconActive_ = nullptr;
    HICON iconBypassed_ = nullptr;

    ProfileManager& profiles_;
    HttpWsServer& server_;

    std::atomic<bool> stopMonitor_{false};
    std::thread monitorThread_;
    std::mutex snapshotMutex_;
    std::vector<undulate::service::AudioEndpointInfo> snapshotEndpoints_;
    std::string snapshotDevId_;
    std::string snapshotDevName_;
    float snapshotVolDb_ = 0.0f;
    bool snapshotValid_ = false;

    bool menuOpen_ = false;
    bool pendingUiSync_ = false;
    std::string lastEndpointId_;
    std::string lastEndpointName_;
    float lastVolumeDb_ = -999.0f;
    std::vector<std::string> menuProfileIds_;
};

} // namespace undulate::tray
