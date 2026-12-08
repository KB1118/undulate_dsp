#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include "undulate/service/EndpointMonitor.hpp"
#include "undulate/tray/HttpWsServer.hpp"
#include "undulate/tray/ProfileManager.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace undulate::tray {

// Resident Windows System Tray application with hover submenus for EQ profile switching,
// quick module toggles, Launch at Startup, and Open Web UI.
class TrayApp {
public:
    TrayApp(ProfileManager& profiles, HttpWsServer& server);
    ~TrayApp();

    bool createAndRun();
    void openWebUi();

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void updateTrayIcon();
    void showContextMenu();
    void syncDeviceAndVolume();
    HICON createWaveIcon(bool active) const;

    HWND hwnd_ = nullptr;
    NOTIFYICONDATAW nid_{};
    HICON iconActive_ = nullptr;
    HICON iconBypassed_ = nullptr;

    ProfileManager& profiles_;
    HttpWsServer& server_;
    undulate::service::EndpointMonitor* localEndpointMonitor_ = nullptr;

    std::string lastEndpointId_;
    float lastVolumeDb_ = -999.0f;
    std::vector<std::string> menuProfileIds_;
    std::vector<std::wstring> menuDeviceIds_;
};

} // namespace undulate::tray
