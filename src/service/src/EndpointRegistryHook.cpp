#include "undulate/service/EndpointRegistryHook.hpp"
#include "undulate/ipc/SharedDspState.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <aclapi.h>
#include <algorithm>
#include <cwctype>
#include <vector>

namespace undulate::service {

namespace {

constexpr wchar_t kMmRenderRoot[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render";
constexpr wchar_t kBackupRoot[] = L"SOFTWARE\\Undulate\\Backups";
constexpr wchar_t kAudioGlobalRoot[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Audio";
constexpr wchar_t kDisableProtectedAudioDg[] = L"DisableProtectedAudioDG";

// Windows FxProperties value names (PKEY_FX_*, PKEY_CompositeFX_*, PKEY_EFX_*, PKEY_AudioEndpoint_Disable_SysFx)
constexpr wchar_t kValFxAssociation[] = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},0";
constexpr wchar_t kValEndpointEffectClsid[] = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},7";
constexpr wchar_t kValCompositeEndpointClsid[] = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},15";
constexpr wchar_t kValEfxProcessingModes[] = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},7";
constexpr wchar_t kValApplyToBluetooth[] = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},30";
constexpr wchar_t kValApplyToUsb[] = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},31";
constexpr wchar_t kValDisableSysFx[] = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
constexpr wchar_t kModeDefaultGuid[] = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}";
constexpr wchar_t kKsNodeTypeAnyGuid[] = L"{00000000-0000-0000-0000-000000000000}";

bool equalsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) return false;
    }
    return true;
}

bool readRegSz(HKEY key, const wchar_t* name, std::wstring& out) {
    DWORD type = 0;
    DWORD bytes = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || bytes < sizeof(wchar_t)) {
        return false;
    }
    std::wstring buf(bytes / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &bytes) != ERROR_SUCCESS) {
        return false;
    }
    while (!buf.empty() && buf.back() == L'\0') {
        buf.pop_back();
    }
    out = buf;
    return true;
}

bool readRegMultiSz(HKEY key, const wchar_t* name, std::vector<std::wstring>& out) {
    out.clear();
    DWORD type = 0;
    DWORD bytes = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS ||
        type != REG_MULTI_SZ || bytes < sizeof(wchar_t)) {
        return false;
    }
    std::vector<wchar_t> buf(bytes / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &bytes) != ERROR_SUCCESS) {
        return false;
    }
    const wchar_t* ptr = buf.data();
    while (*ptr != L'\0') {
        out.emplace_back(ptr);
        ptr += wcslen(ptr) + 1;
    }
    return true;
}

bool writeRegMultiSz(HKEY key, const wchar_t* name, const std::vector<std::wstring>& items) {
    std::vector<wchar_t> buf;
    for (const auto& s : items) {
        buf.insert(buf.end(), s.begin(), s.end());
        buf.push_back(L'\0');
    }
    if (buf.empty()) {
        buf.push_back(L'\0');
    }
    buf.push_back(L'\0');
    const DWORD bytes = static_cast<DWORD>(buf.size() * sizeof(wchar_t));
    return RegSetValueExW(key, name, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(buf.data()), bytes) == ERROR_SUCCESS;
}

bool readRegDword(HKEY key, const wchar_t* name, DWORD& out) {
    DWORD type = 0;
    DWORD bytes = sizeof(DWORD);
    return RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&out), &bytes) == ERROR_SUCCESS &&
           type == REG_DWORD;
}

void backupRawValue(HKEY srcKey, HKEY backupKey, const wchar_t* valueName, const wchar_t* markerName) {
    DWORD type = 0;
    DWORD bytes = 0;
    if (RegQueryValueExW(srcKey, valueName, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS) {
        std::vector<BYTE> data(bytes);
        if (RegQueryValueExW(srcKey, valueName, nullptr, &type, data.data(), &bytes) == ERROR_SUCCESS) {
            RegSetValueExW(backupKey, valueName, 0, type, data.data(), bytes);
            DWORD existed = 1;
            RegSetValueExW(backupKey, markerName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&existed), sizeof(existed));
            return;
        }
    }
    DWORD existed = 0;
    RegSetValueExW(backupKey, markerName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&existed), sizeof(existed));
}

void restoreRawValue(HKEY dstKey, HKEY backupKey, const wchar_t* valueName, const wchar_t* markerName) {
    DWORD existed = 0;
    if (!readRegDword(backupKey, markerName, existed)) {
        return;
    }
    if (existed == 0) {
        RegDeleteValueW(dstKey, valueName);
        return;
    }
    DWORD type = 0;
    DWORD bytes = 0;
    if (RegQueryValueExW(backupKey, valueName, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS) {
        std::vector<BYTE> data(bytes);
        if (RegQueryValueExW(backupKey, valueName, nullptr, &type, data.data(), &bytes) == ERROR_SUCCESS) {
            RegSetValueExW(dstKey, valueName, 0, type, data.data(), bytes);
        }
    }
}

bool containsGuid(const std::vector<std::wstring>& list, const std::wstring& target) {
    for (const auto& s : list) {
        if (equalsIgnoreCase(s, target)) return true;
    }
    return false;
}

void ensureDisableProtectedAudioDg(bool& modified) {
    HKEY hAudio = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kAudioGlobalRoot, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_READ | KEY_WRITE, nullptr, &hAudio, nullptr) != ERROR_SUCCESS) {
        return;
    }

    DWORD currentVal = 0;
    const bool alreadyOne = readRegDword(hAudio, kDisableProtectedAudioDg, currentVal) && currentVal == 1;
    if (!alreadyOne) {
        const std::wstring backupPath = std::wstring(kBackupRoot) + L"\\_GlobalAudio";
        HKEY hBackup = nullptr;
        DWORD disp = 0;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, backupPath.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
                            KEY_READ | KEY_WRITE, nullptr, &hBackup, &disp) == ERROR_SUCCESS) {
            if (disp == REG_CREATED_NEW_KEY) {
                backupRawValue(hAudio, hBackup, kDisableProtectedAudioDg, L"had_disable_protected_dg");
            }
            RegCloseKey(hBackup);
        }
        DWORD one = 1;
        if (RegSetValueExW(hAudio, kDisableProtectedAudioDg, 0, REG_DWORD,
                           reinterpret_cast<const BYTE*>(&one), sizeof(one)) == ERROR_SUCCESS) {
            modified = true;
        }
    }
    RegCloseKey(hAudio);
}

void restoreDisableProtectedAudioDg(bool& modified) {
    const std::wstring backupPath = std::wstring(kBackupRoot) + L"\\_GlobalAudio";
    HKEY hBackup = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, backupPath.c_str(), 0, KEY_READ, &hBackup) != ERROR_SUCCESS) {
        return;
    }
    HKEY hAudio = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kAudioGlobalRoot, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &hAudio) == ERROR_SUCCESS) {
        restoreRawValue(hAudio, hBackup, kDisableProtectedAudioDg, L"had_disable_protected_dg");
        RegCloseKey(hAudio);
        modified = true;
    }
    RegCloseKey(hBackup);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, backupPath.c_str());
}

bool enablePrivilege(const wchar_t* privName) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }
    LUID luid{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, privName, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) != FALSE &&
             GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(token);
    return ok;
}

bool grantFxKeyWriteAccess(const std::wstring& fxPath) {
    enablePrivilege(SE_TAKE_OWNERSHIP_NAME);
    enablePrivilege(SE_RESTORE_NAME);
    enablePrivilege(SE_BACKUP_NAME);

    HKEY hDac = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, READ_CONTROL | WRITE_DAC, &hDac);
    if (rc == ERROR_ACCESS_DENIED) {
        HKEY hOwn = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, WRITE_OWNER, &hOwn) == ERROR_SUCCESS) {
            SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
            PSID adminSid = nullptr;
            if (AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                         0, 0, 0, 0, 0, 0, &adminSid)) {
                SetSecurityInfo(hOwn, SE_REGISTRY_KEY, OWNER_SECURITY_INFORMATION, adminSid, nullptr, nullptr, nullptr);
                FreeSid(adminSid);
            }
            RegCloseKey(hOwn);
        }
        rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, READ_CONTROL | WRITE_DAC, &hDac);
    }
    if (rc != ERROR_SUCCESS) {
        return false;
    }

    PACL oldDacl = nullptr;
    PSECURITY_DESCRIPTOR pSd = nullptr;
    bool granted = false;
    if (GetSecurityInfo(hDac, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION,
                        nullptr, nullptr, &oldDacl, nullptr, &pSd) == ERROR_SUCCESS) {
        SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
        PSID sysSid = nullptr;
        PSID adminSid = nullptr;
        AllocateAndInitializeSid(&ntAuth, 1, SECURITY_LOCAL_SYSTEM_RID, 0, 0, 0, 0, 0, 0, 0, &sysSid);
        AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &adminSid);

        EXPLICIT_ACCESSW ea[2]{};
        DWORD count = 0;
        if (sysSid) {
            ea[count].grfAccessPermissions = KEY_READ | KEY_SET_VALUE;
            ea[count].grfAccessMode = GRANT_ACCESS;
            ea[count].grfInheritance = NO_INHERITANCE;
            ea[count].Trustee.TrusteeForm = TRUSTEE_IS_SID;
            ea[count].Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
            ea[count].Trustee.ptstrName = reinterpret_cast<LPWSTR>(sysSid);
            ++count;
        }
        if (adminSid) {
            ea[count].grfAccessPermissions = KEY_READ | KEY_SET_VALUE;
            ea[count].grfAccessMode = GRANT_ACCESS;
            ea[count].grfInheritance = NO_INHERITANCE;
            ea[count].Trustee.TrusteeForm = TRUSTEE_IS_SID;
            ea[count].Trustee.TrusteeType = TRUSTEE_IS_ALIAS;
            ea[count].Trustee.ptstrName = reinterpret_cast<LPWSTR>(adminSid);
            ++count;
        }

        PACL newDacl = nullptr;
        if (count > 0 && SetEntriesInAclW(count, ea, oldDacl, &newDacl) == ERROR_SUCCESS) {
            if (SetSecurityInfo(hDac, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION,
                                nullptr, nullptr, newDacl, nullptr) == ERROR_SUCCESS) {
                granted = true;
            }
            LocalFree(newDacl);
        }
        if (sysSid) FreeSid(sysSid);
        if (adminSid) FreeSid(adminSid);
        if (pSd) LocalFree(pSd);
    }

    RegCloseKey(hDac);
    return granted;
}

LONG openFxPropertiesForSetValue(const std::wstring& fxPath, HKEY& outKey) {
    outKey = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &outKey);
    if (rc == ERROR_FILE_NOT_FOUND) {
        rc = RegCreateKeyExW(
            HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &outKey, nullptr);
    }
    if (rc == ERROR_ACCESS_DENIED) {
        if (grantFxKeyWriteAccess(fxPath)) {
            rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &outKey);
        }
    }
    return rc;
}

} // namespace

std::wstring EndpointRegistryHook::extractEndpointGuid(const std::wstring& wasapiEndpointId) {
    const size_t dotPos = wasapiEndpointId.rfind(L".{");
    if (dotPos != std::wstring::npos) {
        return wasapiEndpointId.substr(dotPos + 1);
    }
    return wasapiEndpointId;
}

bool EndpointRegistryHook::isEndpointHooked(const std::wstring& endpointGuid) {
    const std::wstring fxPath = std::wstring(kMmRenderRoot) + L"\\" + endpointGuid + L"\\FxProperties";
    HKEY hFx = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, fxPath.c_str(), 0, KEY_READ, &hFx) != ERROR_SUCCESS) {
        return false;
    }

    bool hooked = false;
    std::wstring single;
    if (readRegSz(hFx, kValEndpointEffectClsid, single) &&
        equalsIgnoreCase(single, undulate::ipc::kUndulateApoClsidStrW)) {
        hooked = true;
    }

    std::vector<std::wstring> multi;
    if (!hooked && readRegMultiSz(hFx, kValCompositeEndpointClsid, multi) &&
        containsGuid(multi, undulate::ipc::kUndulateApoClsidStrW)) {
        hooked = true;
    }

    RegCloseKey(hFx);
    return hooked;
}

EndpointHookResult EndpointRegistryHook::attachToEndpoint(const std::wstring& endpointGuid) {
    EndpointHookResult res;
    res.endpointGuid = endpointGuid;

    if (isEndpointHooked(endpointGuid)) {
        res.alreadyHooked = true;
        return res;
    }

    const std::wstring fxPath = std::wstring(kMmRenderRoot) + L"\\" + endpointGuid + L"\\FxProperties";
    HKEY hFx = nullptr;
    const LONG openRc = openFxPropertiesForSetValue(fxPath, hFx);
    if (openRc != ERROR_SUCCESS) {
        res.errorMessage = L"Failed to open FxProperties (need SYSTEM/Admin privilege), code=" + std::to_wstring(openRc);
        return res;
    }

    // Create one-time backup before touching any endpoint values
    const std::wstring backupPath = std::wstring(kBackupRoot) + L"\\" + endpointGuid;
    HKEY hBackup = nullptr;
    DWORD disp = 0;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, backupPath.c_str(), 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_READ | KEY_WRITE, nullptr, &hBackup, &disp) == ERROR_SUCCESS) {
        if (disp == REG_CREATED_NEW_KEY) {
            backupRawValue(hFx, hBackup, kValEndpointEffectClsid, L"had_endpoint_clsid");
            backupRawValue(hFx, hBackup, kValCompositeEndpointClsid, L"had_composite_clsid");
            backupRawValue(hFx, hBackup, kValEfxProcessingModes, L"had_efx_modes");
            backupRawValue(hFx, hBackup, kValApplyToBluetooth, L"had_bt");
            backupRawValue(hFx, hBackup, kValApplyToUsb, L"had_usb");
            backupRawValue(hFx, hBackup, kValDisableSysFx, L"had_disable_sysfx");
        }
        RegCloseKey(hBackup);
    }

    // Preserve any existing single EndpointEffectClsid by promoting it into CompositeFX list,
    // and remove legacy single key only if we promoted it to CompositeFX.
    std::vector<std::wstring> composite;
    readRegMultiSz(hFx, kValCompositeEndpointClsid, composite);

    std::wstring existingSingle;
    if (readRegSz(hFx, kValEndpointEffectClsid, existingSingle) && !existingSingle.empty()) {
        if (!containsGuid(composite, existingSingle)) {
            composite.push_back(existingSingle);
        }
        RegDeleteValueW(hFx, kValEndpointEffectClsid);
    }

    if (!containsGuid(composite, undulate::ipc::kUndulateApoClsidStrW)) {
        composite.push_back(undulate::ipc::kUndulateApoClsidStrW);
    }

    // Use CompositeFX_EndpointEffectClsid (REG_MULTI_SZ) cleanly without writing conflicting legacy ,7.
    writeRegMultiSz(hFx, kValCompositeEndpointClsid, composite);

    std::wstring assoc;
    if (!readRegSz(hFx, kValFxAssociation, assoc) || assoc.empty()) {
        RegSetValueExW(
            hFx, kValFxAssociation, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(kKsNodeTypeAnyGuid),
            static_cast<DWORD>((wcslen(kKsNodeTypeAnyGuid) + 1) * sizeof(wchar_t)));
    }

    // Ensure AUDIO_SIGNALPROCESSINGMODE_DEFAULT is enabled for EFX streaming
    std::vector<std::wstring> modes;
    readRegMultiSz(hFx, kValEfxProcessingModes, modes);
    if (!containsGuid(modes, kModeDefaultGuid)) {
        modes.push_back(kModeDefaultGuid);
        writeRegMultiSz(hFx, kValEfxProcessingModes, modes);
    }

    DWORD one = 1;
    DWORD zero = 0;
    RegSetValueExW(hFx, kValApplyToBluetooth, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one));
    RegSetValueExW(hFx, kValApplyToUsb, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one));
    RegSetValueExW(hFx, kValDisableSysFx, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));

    RegCloseKey(hFx);
    res.modified = true;
    return res;
}

std::vector<EndpointHookResult> EndpointRegistryHook::attachAllRenderEndpoints(bool& anyModified) {
    anyModified = false;
    ensureDisableProtectedAudioDg(anyModified);
    std::vector<EndpointHookResult> results;

    HKEY hRender = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kMmRenderRoot, 0, KEY_READ, &hRender) != ERROR_SUCCESS) {
        return results;
    }

    DWORD index = 0;
    wchar_t subName[128]{};
    DWORD subLen = 128;
    while (RegEnumKeyExW(hRender, index++, subName, &subLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        const std::wstring guid = subName;
        // Hook both active (1) and unplugged/paired (8, e.g. Bluetooth / 3.5mm jacks)
        // endpoints so plugging in or connecting them later works without restarting Audiosrv.
        HKEY hDev = nullptr;
        DWORD devState = 0;
        if (RegOpenKeyExW(hRender, guid.c_str(), 0, KEY_READ, &hDev) == ERROR_SUCCESS) {
            readRegDword(hDev, L"DeviceState", devState);
            RegCloseKey(hDev);
        }
        if (devState == 1 || devState == 8) {
            auto r = attachToEndpoint(guid);
            if (r.modified) {
                anyModified = true;
            }
            results.push_back(std::move(r));
        }
        subLen = 128;
    }

    RegCloseKey(hRender);
    return results;
}

bool EndpointRegistryHook::restoreAllBackups(bool& anyModified) {
    anyModified = false;
    HKEY hBackups = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kBackupRoot, 0, KEY_READ | KEY_WRITE, &hBackups) != ERROR_SUCCESS) {
        return true; // Nothing backed up
    }

    std::vector<std::wstring> guids;
    DWORD index = 0;
    wchar_t subName[128]{};
    DWORD subLen = 128;
    while (RegEnumKeyExW(hBackups, index++, subName, &subLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        guids.emplace_back(subName);
        subLen = 128;
    }

    bool allOk = true;
    for (const auto& guid : guids) {
        if (guid == L"_GlobalAudio") continue;
        HKEY hSubBackup = nullptr;
        if (RegOpenKeyExW(hBackups, guid.c_str(), 0, KEY_READ, &hSubBackup) != ERROR_SUCCESS) {
            continue;
        }
        const std::wstring fxPath = std::wstring(kMmRenderRoot) + L"\\" + guid + L"\\FxProperties";
        HKEY hFx = nullptr;
        if (openFxPropertiesForSetValue(fxPath, hFx) == ERROR_SUCCESS) {
            restoreRawValue(hFx, hSubBackup, kValEndpointEffectClsid, L"had_endpoint_clsid");
            restoreRawValue(hFx, hSubBackup, kValCompositeEndpointClsid, L"had_composite_clsid");
            restoreRawValue(hFx, hSubBackup, kValEfxProcessingModes, L"had_efx_modes");
            restoreRawValue(hFx, hSubBackup, kValApplyToBluetooth, L"had_bt");
            restoreRawValue(hFx, hSubBackup, kValApplyToUsb, L"had_usb");
            restoreRawValue(hFx, hSubBackup, kValDisableSysFx, L"had_disable_sysfx");
            RegCloseKey(hFx);
            anyModified = true;
        } else {
            allOk = false;
        }
        RegCloseKey(hSubBackup);
        RegDeleteTreeW(hBackups, guid.c_str());
    }

    RegCloseKey(hBackups);
    restoreDisableProtectedAudioDg(anyModified);
    return allOk;
}

bool EndpointRegistryHook::restartWindowsAudioService() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) return false;

    SC_HANDLE svc = OpenServiceW(scm, L"Audiosrv", SERVICE_STOP | SERVICE_START | SERVICE_QUERY_STATUS);
    if (svc == nullptr) {
        CloseServiceHandle(scm);
        return false;
    }

    SERVICE_STATUS status{};
    ControlService(svc, SERVICE_CONTROL_STOP, &status);
    for (int i = 0; i < 30; ++i) {
        if (!QueryServiceStatus(svc, &status) || status.dwCurrentState == SERVICE_STOPPED) {
            break;
        }
        Sleep(200);
    }

    const BOOL started = StartServiceW(svc, 0, nullptr);
    if (started) {
        for (int i = 0; i < 30; ++i) {
            if (!QueryServiceStatus(svc, &status) || status.dwCurrentState == SERVICE_RUNNING) {
                break;
            }
            Sleep(200);
        }
    }

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return started != FALSE;
}

} // namespace undulate::service
