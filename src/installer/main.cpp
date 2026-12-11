#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include "resource.h"

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#pragma comment(linker, "/SUBSYSTEM:WINDOWS")

namespace {

constexpr wchar_t kAppName[] = L"Undulate";
constexpr wchar_t kAppVersion[] = L"0.1.0";
constexpr wchar_t kDefaultInstallDir[] = L"C:\\Program Files\\Undulate";
constexpr wchar_t kUninstallRegPath[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Undulate";
constexpr wchar_t kStartupRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

constexpr int kIdBtnInstall = 1001;
constexpr int kIdBtnUninstall = 1002;
constexpr int kIdBtnClose = 1003;
constexpr int kIdChkStartup = 1004;
constexpr int kIdChkLaunch = 1005;
constexpr int kIdProgress = 1006;
constexpr int kIdStatus = 1007;
constexpr int kIdLog = 1008;

constexpr UINT kMsgLog = WM_APP + 10;
constexpr UINT kMsgProgress = WM_APP + 11;
constexpr UINT kMsgDone = WM_APP + 12;

HWND g_hwnd = nullptr;
HWND g_btnInstall = nullptr;
HWND g_btnUninstall = nullptr;
HWND g_btnClose = nullptr;
HWND g_chkStartup = nullptr;
HWND g_chkLaunch = nullptr;
HWND g_progress = nullptr;
HWND g_status = nullptr;
HWND g_log = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontBody = nullptr;
std::atomic<bool> g_busy{false};

void uiLog(const std::wstring& msg) {
    if (!g_hwnd) return;
    auto* copy = new std::wstring(msg);
    PostMessageW(g_hwnd, kMsgLog, 0, reinterpret_cast<LPARAM>(copy));
}

void uiProgress(int pct, const std::wstring& status) {
    if (!g_hwnd) return;
    auto* copy = new std::wstring(status);
    PostMessageW(g_hwnd, kMsgProgress, static_cast<WPARAM>(pct), reinterpret_cast<LPARAM>(copy));
}

void uiDone(bool ok, const std::wstring& summary) {
    if (!g_hwnd) return;
    auto* copy = new std::wstring(summary);
    PostMessageW(g_hwnd, kMsgDone, ok ? 1 : 0, reinterpret_cast<LPARAM>(copy));
}

bool runHiddenProcess(const std::wstring& cmdLine, DWORD& exitCode) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLine;
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        exitCode = GetLastError();
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void killProcessesByName(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0) {
                HANDLE proc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (proc) {
                    TerminateProcess(proc, 0);
                    WaitForSingleObject(proc, 3000);
                    CloseHandle(proc);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

bool isProcessRunning(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool stopServiceAndWait(const wchar_t* svcName, bool& wasRunning) {
    wasRunning = false;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, svcName, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        return false;
    }
    SERVICE_STATUS status{};
    if (QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_STOPPED) {
        wasRunning = true;
        ControlService(svc, SERVICE_CONTROL_STOP, &status);
        for (int i = 0; i < 40; ++i) {
            if (!QueryServiceStatus(svc, &status) || status.dwCurrentState == SERVICE_STOPPED) break;
            Sleep(200);
        }
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return true;
}

bool startServiceAndWait(const wchar_t* svcName) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, svcName, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        return false;
    }
    BOOL ok = StartServiceW(svc, 0, nullptr);
    if (!ok && GetLastError() == ERROR_SERVICE_ALREADY_RUNNING) {
        ok = TRUE;
    }
    SERVICE_STATUS status{};
    for (int i = 0; i < 35; ++i) {
        if (!QueryServiceStatus(svc, &status) || status.dwCurrentState == SERVICE_RUNNING) break;
        Sleep(200);
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return status.dwCurrentState == SERVICE_RUNNING;
}

bool extractPayloadZip(const std::filesystem::path& zipOutPath) {
    HRSRC hRes = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_PAYLOAD_ZIP), RT_RCDATA);
    if (!hRes) return false;
    HGLOBAL hMem = LoadResource(nullptr, hRes);
    if (!hMem) return false;
    const DWORD size = SizeofResource(nullptr, hRes);
    const void* ptr = LockResource(hMem);
    if (!ptr || size == 0) return false;

    HANDLE hFile = CreateFileW(zipOutPath.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(hFile, ptr, size, &written, nullptr) && written == size;
    CloseHandle(hFile);
    return ok != FALSE;
}

void createStartMenuShortcut(const std::wstring& targetExe, const std::wstring& workingDir) {
    PWSTR progData = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_CommonPrograms, 0, nullptr, &progData)) || !progData) return;
    std::filesystem::path linkPath = std::filesystem::path(progData) / L"Undulate.lnk";
    CoTaskMemFree(progData);

    IShellLinkW* psl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_IShellLinkW, reinterpret_cast<void**>(&psl))) && psl) {
        psl->SetPath(targetExe.c_str());
        psl->SetWorkingDirectory(workingDir.c_str());
        psl->SetDescription(L"Undulate Audio Equalizer & DSP");
        IPersistFile* ppf = nullptr;
        if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
            ppf->Save(linkPath.c_str(), TRUE);
            ppf->Release();
        }
        psl->Release();
    }
}

void removeStartMenuShortcut() {
    PWSTR progData = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_CommonPrograms, 0, nullptr, &progData)) || !progData) return;
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(progData) / L"Undulate.lnk", ec);
    CoTaskMemFree(progData);
}

void writeUninstallRegEntry(const std::wstring& installDir, const std::wstring& uninstallerExe) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kUninstallRegPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return;
    }
    auto setSz = [&](const wchar_t* name, const std::wstring& val) {
        RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    };
    auto setDword = [&](const wchar_t* name, DWORD val) {
        RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
    };

    setSz(L"DisplayName", kAppName);
    setSz(L"DisplayVersion", kAppVersion);
    setSz(L"Publisher", kAppName);
    setSz(L"InstallLocation", installDir);
    setSz(L"DisplayIcon", installDir + L"\\UndulateTray.exe");
    setSz(L"UninstallString", L"\"" + uninstallerExe + L"\" --uninstall");
    setDword(L"NoModify", 1);
    setDword(L"NoRepair", 0);
    RegCloseKey(hKey);
}

void setStartupRegistry(bool enable, const std::wstring& trayExe) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kStartupRunRegPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        const std::wstring val = L"\"" + trayExe + L"\"";
        RegSetValueExW(hKey, L"Undulate", 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, L"Undulate");
    }
    RegCloseKey(hKey);
}

void performInstall(bool launchAtStartup, bool launchNow) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::filesystem::path installDir = kDefaultInstallDir;
    const std::wstring apoDll = (installDir / L"UndulateAPO.dll").wstring();
    const std::wstring svcExe = (installDir / L"UndulateService.exe").wstring();
    const std::wstring trayExe = (installDir / L"UndulateTray.exe").wstring();
    const std::wstring setupCopy = (installDir / L"UndulateSetup.exe").wstring();

    uiProgress(10, L"Stopping existing Undulate processes...");
    uiLog(L"Stopping running UndulateTray / UndulateService...");
    killProcessesByName(L"UndulateTray.exe");
    bool svcWasRunning = false;
    stopServiceAndWait(L"UndulateService", svcWasRunning);
    if (isProcessRunning(L"UndulateService.exe")) {
        uiLog(L"Terminating lingering UndulateService process...");
        killProcessesByName(L"UndulateService.exe");
    }

    bool audioWasRunning = false;
    std::error_code ec;
    if (std::filesystem::exists(apoDll, ec)) {
        uiLog(L"Temporarily stopping Windows Audio to release UndulateAPO.dll...");
        stopServiceAndWait(L"Audiosrv", audioWasRunning);
        for (int i = 0; i < 15 && isProcessRunning(L"audiodg.exe"); ++i) {
            Sleep(200);
        }
        if (isProcessRunning(L"audiodg.exe")) {
            killProcessesByName(L"audiodg.exe");
        }
    }

    uiProgress(30, L"Extracting Undulate files...");
    std::filesystem::create_directories(installDir, ec);
    wchar_t tempDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDir);
    const std::filesystem::path zipPath = std::filesystem::path(tempDir) / L"undulate_payload.zip";

    if (!extractPayloadZip(zipPath)) {
        if (audioWasRunning) startServiceAndWait(L"Audiosrv");
        uiDone(false, L"Failed to extract embedded Undulate package.");
        CoUninitialize();
        return;
    }

    DWORD exitCode = 0;
    const std::wstring tarCmd = L"C:\\Windows\\System32\\tar.exe -xf \"" + zipPath.wstring() +
                                L"\" -C \"" + installDir.wstring() + L"\"";
    if (!runHiddenProcess(tarCmd, exitCode) || exitCode != 0) {
        std::filesystem::remove(zipPath, ec);
        if (audioWasRunning) startServiceAndWait(L"Audiosrv");
        uiDone(false, L"Failed to extract package to C:\\Program Files\\Undulate (tar exit code " +
                          std::to_wstring(exitCode) + L").");
        CoUninitialize();
        return;
    }
    std::filesystem::remove(zipPath, ec);

    // Copy self for Windows Apps & Features UninstallString (unless already running from that path)
    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    if (_wcsicmp(selfPath, setupCopy.c_str()) != 0) {
        std::filesystem::copy_file(selfPath, setupCopy, std::filesystem::copy_options::overwrite_existing, ec);
    }

    uiProgress(50, L"Configuring permissions...");
    uiLog(L"Granting Windows Audio Engine (audiodg) permissions...");
    runHiddenProcess(L"icacls.exe \"" + installDir.wstring() +
                     L"\" /grant *S-1-5-19:(OI)(CI)(RX) /grant BUILTIN\\Users:(OI)(CI)(RX) /grant *S-1-15-2-1:(OI)(CI)(RX) /T /Q",
                     exitCode);

    const std::wstring logDir = L"C:\\ProgramData\\Undulate";
    std::filesystem::create_directories(logDir, ec);
    runHiddenProcess(L"icacls.exe \"" + logDir +
                     L"\" /grant *S-1-5-19:(OI)(CI)(M) /grant \"NT SERVICE\\Audiosrv\":(OI)(CI)(M) /grant BUILTIN\\Users:(OI)(CI)(M) /Q",
                     exitCode);

    uiProgress(65, L"Registering UndulateAPO.dll...");
    uiLog(L"Registering COM Audio Processing Object...");
    if (!runHiddenProcess(L"regsvr32.exe /s \"" + apoDll + L"\"", exitCode) || exitCode != 0) {
        if (audioWasRunning) startServiceAndWait(L"Audiosrv");
        uiDone(false, L"regsvr32 UndulateAPO.dll failed (exit code " + std::to_wstring(exitCode) + L").");
        CoUninitialize();
        return;
    }

    uiProgress(78, L"Hooking audio playback devices...");
    uiLog(L"Attaching UndulateAPO to active & paired audio endpoints...");
    if (!runHiddenProcess(L"\"" + svcExe + L"\" --hook-all", exitCode) || exitCode != 0) {
        if (audioWasRunning) startServiceAndWait(L"Audiosrv");
        uiDone(false, L"Failed to attach UndulateAPO to audio endpoints.");
        CoUninitialize();
        return;
    }

    if (audioWasRunning) {
        uiLog(L"Starting Windows Audio service...");
        startServiceAndWait(L"Audiosrv");
    }

    uiProgress(90, L"Installing UndulateService...");
    uiLog(L"Installing and starting Undulate Audio Service...");
    if (!runHiddenProcess(L"\"" + svcExe + L"\" --install-service", exitCode) || exitCode != 0) {
        uiDone(false, L"Failed to install/start UndulateService.");
        CoUninitialize();
        return;
    }

    setStartupRegistry(launchAtStartup, trayExe);
    createStartMenuShortcut(trayExe, installDir.wstring());
    writeUninstallRegEntry(installDir.wstring(), setupCopy);

    if (launchNow) {
        uiLog(L"Launching Undulate in system tray...");
        ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + trayExe + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    }

    uiProgress(100, L"Installation complete!");
    uiLog(L"Undulate is installed and running in your system tray.");
    uiDone(true, L"Undulate installed successfully!\nLook for the Undulate wave icon in your system tray.");
    CoUninitialize();
}

void performUninstall() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::filesystem::path installDir = kDefaultInstallDir;
    const std::wstring apoDll = (installDir / L"UndulateAPO.dll").wstring();
    const std::wstring svcExe = (installDir / L"UndulateService.exe").wstring();

    uiProgress(15, L"Stopping Undulate...");
    uiLog(L"Stopping UndulateTray...");
    killProcessesByName(L"UndulateTray.exe");

    DWORD exitCode = 0;
    std::error_code ec;
    if (std::filesystem::exists(svcExe, ec)) {
        uiProgress(35, L"Removing UndulateService...");
        uiLog(L"Uninstalling UndulateService...");
        runHiddenProcess(L"\"" + svcExe + L"\" --uninstall-service", exitCode);
        if (isProcessRunning(L"UndulateService.exe")) {
            killProcessesByName(L"UndulateService.exe");
        }

        uiProgress(55, L"Restoring Windows audio endpoints...");
        uiLog(L"Restoring backed up endpoint FxProperties...");
        runHiddenProcess(L"\"" + svcExe + L"\" --restore-all", exitCode);
    }

    uiProgress(70, L"Releasing UndulateAPO.dll...");
    bool audioWasRunning = false;
    stopServiceAndWait(L"Audiosrv", audioWasRunning);
    for (int i = 0; i < 15 && isProcessRunning(L"audiodg.exe"); ++i) {
        Sleep(200);
    }
    if (isProcessRunning(L"audiodg.exe")) {
        killProcessesByName(L"audiodg.exe");
    }

    if (std::filesystem::exists(apoDll, ec)) {
        uiLog(L"Unregistering UndulateAPO.dll...");
        runHiddenProcess(L"regsvr32.exe /u /s \"" + apoDll + L"\"", exitCode);
    }

    if (audioWasRunning) {
        startServiceAndWait(L"Audiosrv");
    }

    uiProgress(90, L"Cleaning up shortcuts & files...");
    setStartupRegistry(false, L"");
    removeStartMenuShortcut();
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, kUninstallRegPath);

    wchar_t selfPath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    const std::filesystem::path selfFs(selfPath);
    if (_wcsicmp(selfFs.parent_path().c_str(), installDir.c_str()) == 0) {
        // Schedule self-deletion after exit if running from inside C:\Program Files\Undulate
        for (const auto& entry : std::filesystem::directory_iterator(installDir, ec)) {
            if (_wcsicmp(entry.path().c_str(), selfPath) != 0) {
                std::filesystem::remove_all(entry.path(), ec);
            }
        }
        const std::wstring delCmd = L"cmd.exe /c timeout /t 2 /nobreak >nul & rmdir /s /q \"" + installDir.wstring() + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::wstring mut = delCmd;
        if (CreateProcessW(nullptr, mut.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    } else {
        std::filesystem::remove_all(installDir, ec);
    }

    uiProgress(100, L"Uninstall complete.");
    uiLog(L"Undulate has been removed and original Windows audio settings restored.");
    uiDone(true, L"Undulate was uninstalled cleanly.");
    CoUninitialize();
}

LRESULT CALLBACK setupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        const HINSTANCE hInst = GetModuleHandleW(nullptr);
        g_fontTitle = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Display");
        g_fontBody = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

        HWND hTitle = CreateWindowW(L"STATIC", L"Undulate Setup",
                                    WS_CHILD | WS_VISIBLE, 24, 18, 480, 30, hwnd, nullptr, hInst, nullptr);
        SendMessageW(hTitle, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontTitle), TRUE);

        HWND hSub = CreateWindowW(L"STATIC",
                                  L"System-wide headphone equalizer & DSP engine for Windows 10/11 (x64).",
                                  WS_CHILD | WS_VISIBLE | SS_NOPREFIX, 24, 52, 490, 20, hwnd, nullptr, hInst, nullptr);
        SendMessageW(hSub, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);

        g_chkStartup = CreateWindowW(L"BUTTON", L"Launch Undulate automatically at Windows startup",
                                     WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                     24, 86, 460, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdChkStartup)), hInst, nullptr);
        SendMessageW(g_chkStartup, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);
        SendMessageW(g_chkStartup, BM_SETCHECK, BST_CHECKED, 0);

        g_chkLaunch = CreateWindowW(L"BUTTON", L"Launch Undulate in system tray after installation",
                                    WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                    24, 112, 460, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdChkLaunch)), hInst, nullptr);
        SendMessageW(g_chkLaunch, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);
        SendMessageW(g_chkLaunch, BM_SETCHECK, BST_CHECKED, 0);

        g_status = CreateWindowW(L"STATIC", L"Install location: C:\\Program Files\\Undulate",
                                 WS_CHILD | WS_VISIBLE, 24, 148, 490, 20, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatus)), hInst, nullptr);
        SendMessageW(g_status, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);

        g_progress = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD | WS_VISIBLE,
                                     24, 174, 490, 20, hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdProgress)), hInst, nullptr);
        SendMessageW(g_progress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

        g_log = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL,
                                24, 206, 490, 112, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdLog)), hInst, nullptr);
        SendMessageW(g_log, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);

        const bool alreadyInstalled = std::filesystem::exists(std::filesystem::path(kDefaultInstallDir) / L"UndulateAPO.dll");
        g_btnInstall = CreateWindowW(L"BUTTON", alreadyInstalled ? L"Repair / Update" : L"Install",
                                     WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                     280, 332, 128, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnInstall)), hInst, nullptr);
        SendMessageW(g_btnInstall, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);

        g_btnUninstall = CreateWindowW(L"BUTTON", L"Uninstall",
                                       WS_CHILD | WS_VISIBLE | (alreadyInstalled ? 0 : WS_DISABLED),
                                       24, 332, 104, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnUninstall)), hInst, nullptr);
        SendMessageW(g_btnUninstall, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);

        g_btnClose = CreateWindowW(L"BUTTON", L"Close",
                                   WS_CHILD | WS_VISIBLE,
                                   416, 332, 98, 32, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnClose)), hInst, nullptr);
        SendMessageW(g_btnClose, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkMode(hdc, TRANSPARENT);
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    }

    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == kIdBtnClose && !g_busy.load()) {
            PostQuitMessage(0);
        } else if (id == kIdBtnInstall && !g_busy.load()) {
            g_busy.store(true);
            EnableWindow(g_btnInstall, FALSE);
            EnableWindow(g_btnUninstall, FALSE);
            EnableWindow(g_btnClose, FALSE);
            const bool startup = (SendMessageW(g_chkStartup, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const bool launch = (SendMessageW(g_chkLaunch, BM_GETCHECK, 0, 0) == BST_CHECKED);
            std::thread(performInstall, startup, launch).detach();
        } else if (id == kIdBtnUninstall && !g_busy.load()) {
            if (MessageBoxW(hwnd, L"Uninstall Undulate and restore original Windows audio settings?",
                            L"Uninstall Undulate", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                g_busy.store(true);
                EnableWindow(g_btnInstall, FALSE);
                EnableWindow(g_btnUninstall, FALSE);
                EnableWindow(g_btnClose, FALSE);
                std::thread(performUninstall).detach();
            }
        }
        return 0;
    }

    case kMsgLog: {
        auto* txt = reinterpret_cast<std::wstring*>(lParam);
        if (txt) {
            const int len = GetWindowTextLengthW(g_log);
            SendMessageW(g_log, EM_SETSEL, len, len);
            SendMessageW(g_log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>((*txt + L"\r\n").c_str()));
            delete txt;
        }
        return 0;
    }

    case kMsgProgress: {
        SendMessageW(g_progress, PBM_SETPOS, wParam, 0);
        auto* txt = reinterpret_cast<std::wstring*>(lParam);
        if (txt) {
            SetWindowTextW(g_status, txt->c_str());
            delete txt;
        }
        return 0;
    }

    case kMsgDone: {
        g_busy.store(false);
        EnableWindow(g_btnClose, TRUE);
        const bool installed = std::filesystem::exists(std::filesystem::path(kDefaultInstallDir) / L"UndulateAPO.dll");
        EnableWindow(g_btnInstall, TRUE);
        SetWindowTextW(g_btnInstall, installed ? L"Repair / Update" : L"Install");
        EnableWindow(g_btnUninstall, installed ? TRUE : FALSE);
        auto* summary = reinterpret_cast<std::wstring*>(lParam);
        if (summary) {
            MessageBoxW(hwnd, summary->c_str(), kAppName,
                        wParam ? (MB_OK | MB_ICONINFORMATION) : (MB_OK | MB_ICONERROR));
            delete summary;
        }
        return 0;
    }

    case WM_CLOSE:
        if (!g_busy.load()) {
            DestroyWindow(hwnd);
        }
        return 0;

    case WM_DESTROY:
        if (g_fontTitle) DeleteObject(g_fontTitle);
        if (g_fontBody) DeleteObject(g_fontBody);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    const std::wstring cmd = lpCmdLine ? lpCmdLine : L"";
    if (cmd.find(L"--uninstall") != std::wstring::npos) {
        if (MessageBoxW(nullptr, L"Uninstall Undulate and restore original Windows audio settings?",
                        L"Uninstall Undulate", MB_YESNO | MB_ICONQUESTION) == IDYES) {
            performUninstall();
        }
        return 0;
    }

    const wchar_t* kCls = L"UndulateSetupWindowClass";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = setupWndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_UNDULATE_ICON));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = kCls;
    RegisterClassExW(&wc);

    RECT rc{0, 0, 540, 382};
    AdjustWindowRectEx(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0);

    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const int screenH = GetSystemMetrics(SM_CYSCREEN);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;

    g_hwnd = CreateWindowExW(
        0, kCls, L"Undulate Setup",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        (screenW - w) / 2, (screenH - h) / 2, w, h,
        nullptr, nullptr, hInst, nullptr);

    ShowWindow(g_hwnd, nCmdShow);
    UpdateWindow(g_hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
