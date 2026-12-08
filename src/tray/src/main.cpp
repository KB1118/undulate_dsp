#include "undulate/tray/HttpWsServer.hpp"
#include "undulate/tray/ProfileManager.hpp"
#include "undulate/tray/TrayApp.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>

#include <csignal>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

namespace {

std::filesystem::path getExeDirectory() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path();
}

std::filesystem::path resolveSubdir(const std::filesystem::path& exeDir, const wchar_t* name) {
    const auto besideExe = exeDir / name;
    if (std::filesystem::exists(besideExe)) return besideExe;
    // Dev layout fallback (build/tray -> repo root)
    const auto repoRoot = exeDir.parent_path().parent_path() / name;
    if (std::filesystem::exists(repoRoot)) return repoRoot;
    return besideExe;
}

std::filesystem::path getAppDataDir() {
    PWSTR appData = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData != nullptr) {
        out = std::filesystem::path(appData) / L"Undulate";
        CoTaskMemFree(appData);
        return out;
    }
    return getExeDirectory() / L"data";
}

volatile bool g_headlessStop = false;
void onSigInt(int) { g_headlessStop = true; }

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    const std::wstring cmdLine = lpCmdLine ? lpCmdLine : L"";
    const bool headless = (cmdLine.find(L"--headless") != std::wstring::npos);

    HANDLE singleInstanceMutex = nullptr;
    if (!headless) {
        singleInstanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\UndulateTraySingleInstance");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            // Already running: open existing UI port in browser and exit cleanly.
            if (singleInstanceMutex) CloseHandle(singleInstanceMutex);
            ShellExecuteW(nullptr, L"open", L"http://127.0.0.1:48123", nullptr, nullptr, SW_SHOWNORMAL);
            CoUninitialize();
            return 0;
        }
    }

    const auto exeDir = getExeDirectory();
    const auto dataDir = getAppDataDir();
    const auto assetsDir = resolveSubdir(exeDir, L"assets");
    const auto webDir = resolveSubdir(exeDir, L"web");

    undulate::tray::ProfileManager profiles;
    profiles.initialize(dataDir, assetsDir);

    undulate::tray::HttpWsServer server(profiles, webDir);
    if (!server.start(profiles.settings().port)) {
        if (singleInstanceMutex) CloseHandle(singleInstanceMutex);
        CoUninitialize();
        return 1;
    }

    if (headless) {
        std::signal(SIGINT, onSigInt);
        while (!g_headlessStop) {
            Sleep(100);
        }
    } else {
        undulate::tray::TrayApp tray(profiles, server);
        tray.createAndRun();
    }

    server.stop();
    if (singleInstanceMutex) CloseHandle(singleInstanceMutex);
    CoUninitialize();
    return 0;
}
