#include "undulate/service/EndpointMonitor.hpp"
#include "undulate/service/EndpointRegistryHook.hpp"
#include "undulate/ipc/SharedDspState.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <atomic>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

namespace {

constexpr wchar_t kServiceName[] = L"UndulateService";
constexpr wchar_t kServiceDisplayName[] = L"Undulate Audio Service";

SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
SERVICE_STATUS g_serviceStatus{};
HANDLE g_stopEvent = nullptr;

void setServiceState(DWORD state, DWORD exitCode = NO_ERROR, DWORD waitHint = 0) {
    if (g_statusHandle == nullptr) return;
    g_serviceStatus.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_serviceStatus.dwCurrentState = state;
    g_serviceStatus.dwWin32ExitCode = exitCode;
    g_serviceStatus.dwWaitHint = waitHint;
    g_serviceStatus.dwControlsAccepted = (state == SERVICE_RUNNING) ? (SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN) : 0;
    SetServiceStatus(g_statusHandle, &g_serviceStatus);
}

DWORD WINAPI serviceCtrlHandler(DWORD ctrl, DWORD /*eventType*/, LPVOID /*eventData*/, LPVOID /*context*/) {
    switch (ctrl) {
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        setServiceState(SERVICE_STOP_PENDING, NO_ERROR, 3000);
        if (g_stopEvent != nullptr) {
            SetEvent(g_stopEvent);
        }
        return NO_ERROR;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    default:
        return ERROR_CALL_NOT_IMPLEMENTED;
    }
}

void writeOverlappedPipe(HANDLE pipe, const std::string& data) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD written = 0;
    if (!WriteFile(pipe, data.data(), static_cast<DWORD>(data.size()), &written, &ov)) {
        if (GetLastError() == ERROR_IO_PENDING) {
            WaitForSingleObject(ov.hEvent, 2000);
            GetOverlappedResult(pipe, &ov, &written, FALSE);
        }
    }
    if (ov.hEvent != nullptr) {
        CloseHandle(ov.hEvent);
    }
}

bool readOverlappedPipe(HANDLE pipe, char* buf, DWORD bufSize, DWORD& outBytes, HANDLE stopEvent) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    outBytes = 0;
    BOOL ok = ReadFile(pipe, buf, bufSize, &outBytes, &ov);
    if (!ok) {
        if (GetLastError() == ERROR_IO_PENDING) {
            HANDLE waits[2] = {stopEvent, ov.hEvent};
            const DWORD wr = WaitForMultipleObjects(2, waits, FALSE, 2000);
            if (wr == WAIT_OBJECT_0 + 1) {
                ok = GetOverlappedResult(pipe, &ov, &outBytes, FALSE);
            } else {
                CancelIoEx(pipe, &ov);
                DWORD dummy = 0;
                GetOverlappedResult(pipe, &ov, &dummy, TRUE);
                ok = FALSE;
            }
        }
    }
    if (ov.hEvent != nullptr) {
        CloseHandle(ov.hEvent);
    }
    return ok != FALSE;
}

void runPipeServer(undulate::service::EndpointMonitor* monitor, HANDLE stopEvent) {
    PSECURITY_DESCRIPTOR pSd = nullptr;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;
    const BOOL sddlOk = ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:(A;;GA;;;SY)(A;;GA;;;AU)", SDDL_REVISION_1, &pSd, nullptr);
    if (sddlOk) {
        sa.lpSecurityDescriptor = pSd;
    }

    while (WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
        HANDLE pipe = CreateNamedPipeW(
            undulate::ipc::kServiceControlPipeNameW,
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            4,
            1024,
            1024,
            1000,
            sddlOk ? &sa : nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }

        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL connected = ConnectNamedPipe(pipe, &ov);
        if (!connected) {
            const DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = {stopEvent, ov.hEvent};
                const DWORD waitRes = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (waitRes == WAIT_OBJECT_0) {
                    CancelIoEx(pipe, &ov);
                    DWORD dummyBytes = 0;
                    GetOverlappedResult(pipe, &ov, &dummyBytes, TRUE);
                    CloseHandle(ov.hEvent);
                    CloseHandle(pipe);
                    break;
                }
                DWORD dummyBytes = 0;
                connected = GetOverlappedResult(pipe, &ov, &dummyBytes, FALSE);
            } else if (err == ERROR_PIPE_CONNECTED) {
                connected = TRUE;
            }
        }
        CloseHandle(ov.hEvent);

        if (connected) {
            char req[256]{};
            DWORD readBytes = 0;
            if (readOverlappedPipe(pipe, req, sizeof(req) - 1, readBytes, stopEvent) && readBytes > 0) {
                std::string cmd(req, readBytes);
                std::string reply = "ERR\n";
                if (cmd.rfind("PING", 0) == 0) {
                    reply = "OK\n";
                } else if (cmd.rfind("RESCAN", 0) == 0) {
                    const bool modified = monitor->rescanAndHookIfNeeded();
                    reply = modified ? "OK MODIFIED\n" : "OK UNCHANGED\n";
                } else if (cmd.rfind("RESTORE", 0) == 0) {
                    bool modified = false;
                    const bool ok = undulate::service::EndpointRegistryHook::restoreAllBackups(modified);
                    if (modified) {
                        undulate::service::EndpointRegistryHook::restartWindowsAudioService();
                    }
                    reply = ok ? "OK RESTORED\n" : "ERR RESTORE\n";
                } else if (cmd.rfind("SHUTDOWN", 0) == 0) {
                    reply = "OK SHUTDOWN\n";
                    writeOverlappedPipe(pipe, reply);
                    FlushFileBuffers(pipe);
                    DisconnectNamedPipe(pipe);
                    CloseHandle(pipe);
                    setServiceState(SERVICE_STOP_PENDING, NO_ERROR, 3000);
                    if (stopEvent != nullptr) {
                        SetEvent(stopEvent);
                    }
                    break;
                }
                writeOverlappedPipe(pipe, reply);
                FlushFileBuffers(pipe);
            }
            DisconnectNamedPipe(pipe);
        }
        CloseHandle(pipe);
    }

    if (pSd != nullptr) {
        LocalFree(pSd);
    }
}

void WINAPI serviceMain(DWORD /*argc*/, LPWSTR* /*argv*/) {
    g_statusHandle = RegisterServiceCtrlHandlerExW(kServiceName, serviceCtrlHandler, nullptr);
    if (g_statusHandle == nullptr) return;

    setServiceState(SERVICE_START_PENDING, NO_ERROR, 3000);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    auto* monitor = new undulate::service::EndpointMonitor(true);
    if (!monitor->start()) {
        monitor->Release();
        CloseHandle(g_stopEvent);
        setServiceState(SERVICE_STOPPED, ERROR_SERVICE_SPECIFIC_ERROR);
        return;
    }

    setServiceState(SERVICE_RUNNING);
    std::thread pipeThread(runPipeServer, monitor, g_stopEvent);
    while (WaitForSingleObject(g_stopEvent, 350) == WAIT_TIMEOUT) {
        if (monitor->consumeRescanNeeded()) {
            monitor->rescanAndHookIfNeeded();
        }
        monitor->pollDefaultEndpoint();
    }

    if (pipeThread.joinable()) {
        pipeThread.join();
    }
    monitor->stop();
    monitor->Release();
    CloseHandle(g_stopEvent);
    g_stopEvent = nullptr;
    setServiceState(SERVICE_STOPPED);
}

BOOL WINAPI consoleCtrlHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        if (g_stopEvent != nullptr) {
            SetEvent(g_stopEvent);
        }
        return TRUE;
    }
    return FALSE;
}

int installWindowsService() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring cmdLine = std::wstring(L"\"") + exePath + L"\" --service";

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
    if (scm == nullptr) {
        std::wcerr << L"Failed to open SCM (run as Administrator). Error: " << GetLastError() << L"\n";
        return 1;
    }

    // Depend only on AudioEndpointBuilder (not Audiosrv) so restarting Audiosrv
    // when hooking a newly connected audio device never stops UndulateService.
    SC_HANDLE svc = CreateServiceW(
        scm, kServiceName, kServiceDisplayName,
        SERVICE_ALL_ACCESS | WRITE_DAC, SERVICE_WIN32_OWN_PROCESS,
        SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
        cmdLine.c_str(), nullptr, nullptr, L"AudioEndpointBuilder\0", nullptr, nullptr);

    if (svc == nullptr) {
        if (GetLastError() == ERROR_SERVICE_EXISTS) {
            svc = OpenServiceW(scm, kServiceName, SERVICE_ALL_ACCESS | READ_CONTROL | WRITE_DAC);
            if (svc != nullptr) {
                ChangeServiceConfigW(
                    svc, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                    cmdLine.c_str(), nullptr, nullptr, L"AudioEndpointBuilder\0",
                    nullptr, nullptr, kServiceDisplayName);
            }
        }
    }

    if (svc == nullptr) {
        std::wcerr << L"CreateServiceW/OpenServiceW failed. Error: " << GetLastError() << L"\n";
        CloseServiceHandle(scm);
        return 1;
    }

    // Grant Authenticated Users permission to query & start UndulateService without UAC
    // so UndulateTray (non-elevated) can automatically start it when launched from Start Menu.
    {
        DWORD needed = 0;
        QueryServiceObjectSecurity(svc, DACL_SECURITY_INFORMATION, nullptr, 0, &needed);
        if (needed > 0) {
            std::vector<BYTE> sdBuf(needed);
            auto* pOldSd = reinterpret_cast<PSECURITY_DESCRIPTOR>(sdBuf.data());
            if (QueryServiceObjectSecurity(svc, DACL_SECURITY_INFORMATION, pOldSd, needed, &needed)) {
                BOOL daclPresent = FALSE;
                BOOL daclDefaulted = FALSE;
                PACL pOldDacl = nullptr;
                if (GetSecurityDescriptorDacl(pOldSd, &daclPresent, &pOldDacl, &daclDefaulted)) {
                    SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
                    PSID authUsersSid = nullptr;
                    if (AllocateAndInitializeSid(&ntAuth, 1, SECURITY_AUTHENTICATED_USER_RID,
                                                 0, 0, 0, 0, 0, 0, 0, &authUsersSid)) {
                        EXPLICIT_ACCESSW ea{};
                        ea.grfAccessPermissions = SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG |
                                                  SERVICE_INTERROGATE | SERVICE_START | SERVICE_STOP;
                        ea.grfAccessMode = GRANT_ACCESS;
                        ea.grfInheritance = NO_INHERITANCE;
                        ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
                        ea.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
                        ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(authUsersSid);

                        PACL pNewDacl = nullptr;
                        if (SetEntriesInAclW(1, &ea, pOldDacl, &pNewDacl) == ERROR_SUCCESS && pNewDacl) {
                            SECURITY_DESCRIPTOR newSd{};
                            if (InitializeSecurityDescriptor(&newSd, SECURITY_DESCRIPTOR_REVISION) &&
                                SetSecurityDescriptorDacl(&newSd, TRUE, pNewDacl, FALSE)) {
                                SetServiceObjectSecurity(svc, DACL_SECURITY_INFORMATION, &newSd);
                            }
                            LocalFree(pNewDacl);
                        }
                        FreeSid(authUsersSid);
                    }
                }
            }
        }
    }

    SERVICE_DESCRIPTIONW desc{};
    desc.lpDescription = const_cast<LPWSTR>(L"Manages Undulate system-wide audio endpoints and volume synchronization.");
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &desc);

    SERVICE_STATUS status{};
    if (QueryServiceStatus(svc, &status) && status.dwCurrentState != SERVICE_RUNNING) {
        if (!StartServiceW(svc, 0, nullptr)) {
            const DWORD err = GetLastError();
            if (err != ERROR_SERVICE_ALREADY_RUNNING) {
                std::wcerr << L"StartServiceW failed. Error: " << err << L"\n";
                CloseServiceHandle(svc);
                CloseServiceHandle(scm);
                return 1;
            }
        }
        for (int i = 0; i < 30; ++i) {
            if (!QueryServiceStatus(svc, &status) || status.dwCurrentState == SERVICE_RUNNING) {
                break;
            }
            Sleep(200);
        }
        if (status.dwCurrentState != SERVICE_RUNNING) {
            std::wcerr << L"UndulateService did not reach SERVICE_RUNNING (state=" << status.dwCurrentState << L")\n";
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return 1;
        }
    }

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    std::wcout << L"UndulateService installed and running.\n";
    return 0;
}

int uninstallWindowsService() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        std::wcerr << L"Failed to open SCM (run as Administrator). Error: " << GetLastError() << L"\n";
        return 1;
    }

    SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_STOP | DELETE | SERVICE_QUERY_STATUS);
    if (svc == nullptr) {
        CloseServiceHandle(scm);
        std::wcout << L"UndulateService is not installed.\n";
        return 0;
    }

    SERVICE_STATUS status{};
    ControlService(svc, SERVICE_CONTROL_STOP, &status);
    for (int i = 0; i < 25; ++i) {
        if (!QueryServiceStatus(svc, &status) || status.dwCurrentState == SERVICE_STOPPED) break;
        Sleep(200);
    }

    const BOOL deleted = DeleteService(svc);
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    std::wcout << (deleted ? L"UndulateService removed.\n" : L"Failed to delete service.\n");
    return deleted ? 0 : 1;
}

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    if (argc >= 2) {
        const std::wstring arg = argv[1];
        if (arg == L"--service") {
            SERVICE_TABLE_ENTRYW table[] = {
                {const_cast<LPWSTR>(kServiceName), serviceMain},
                {nullptr, nullptr}
            };
            StartServiceCtrlDispatcherW(table);
            return 0;
        }
        if (arg == L"--list-endpoints") {
            auto* monitor = new undulate::service::EndpointMonitor(false);
            const auto endpoints = monitor->listActiveEndpoints();
            monitor->Release();
            std::wcout << L"Active Render Endpoints (" << endpoints.size() << L"):\n";
            for (const auto& ep : endpoints) {
                std::wcout << (ep.isDefault ? L" * " : L"   ")
                           << ep.friendlyName
                           << L" | GUID=" << ep.guid
                           << L" | Vol=" << static_cast<int>(ep.volumeScalar * 100.0f) << L"%"
                           << L" (" << ep.volumeDb << L" dB)"
                           << L" | Hooked=" << (ep.isHooked ? L"Yes" : L"No") << L"\n";
            }
            return 0;
        }
        if (arg == L"--hook-all") {
            bool anyModified = false;
            bool anyFailed = false;
            const auto results = undulate::service::EndpointRegistryHook::attachAllRenderEndpoints(anyModified);
            for (const auto& r : results) {
                std::wcout << L"Endpoint " << r.endpointGuid << L": "
                           << (r.alreadyHooked ? L"already hooked" : (r.modified ? L"hooked" : r.errorMessage))
                           << L"\n";
                if (!r.alreadyHooked && !r.modified) {
                    anyFailed = true;
                }
            }
            if (anyModified) {
                undulate::service::EndpointRegistryHook::restartWindowsAudioService();
            }
            return anyFailed ? 1 : 0;
        }
        if (arg == L"--restore-all") {
            bool anyModified = false;
            const bool ok = undulate::service::EndpointRegistryHook::restoreAllBackups(anyModified);
            if (anyModified) {
                undulate::service::EndpointRegistryHook::restartWindowsAudioService();
            }
            std::wcout << (ok ? L"Restored backed up endpoint FxProperties.\n" : L"Restore completed with errors.\n");
            return ok ? 0 : 1;
        }
        if (arg == L"--install-service") {
            return installWindowsService();
        }
        if (arg == L"--uninstall-service") {
            return uninstallWindowsService();
        }
        if (arg == L"--console") {
            g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);

            auto* monitor = new undulate::service::EndpointMonitor(false);
            if (!monitor->start()) {
                std::wcerr << L"Failed to start EndpointMonitor.\n";
                monitor->Release();
                CloseHandle(g_stopEvent);
                return 1;
            }
            std::wcout << L"UndulateService running in console mode. Press Ctrl+C to exit.\n";
            std::thread pipeThread(runPipeServer, monitor, g_stopEvent);
            WaitForSingleObject(g_stopEvent, INFINITE);
            if (pipeThread.joinable()) pipeThread.join();
            monitor->stop();
            monitor->Release();
            CloseHandle(g_stopEvent);
            return 0;
        }
    }

    std::wcout << L"UndulateService.exe usage:\n"
               << L"  --service            Run as Windows Service\n"
               << L"  --console            Run in interactive console mode\n"
               << L"  --list-endpoints     List active audio render devices\n"
               << L"  --hook-all           Attach UndulateAPO to all active render devices (Admin)\n"
               << L"  --restore-all        Restore original FxProperties backups (Admin)\n"
               << L"  --install-service    Install and start Windows service (Admin)\n"
               << L"  --uninstall-service  Stop and remove Windows service (Admin)\n";
    return 0;
}
