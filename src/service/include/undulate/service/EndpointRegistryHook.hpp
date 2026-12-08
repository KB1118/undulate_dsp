#pragma once

#include <string>
#include <vector>

namespace undulate::service {

struct EndpointHookResult {
    std::wstring endpointGuid;
    bool alreadyHooked = false;
    bool modified = false;
    std::wstring errorMessage;
};

// Manages safe registry attachment, backup, and restoration of UndulateAPO on
// Windows MMDevices render endpoints (HKLM\...\MMDevices\Audio\Render\{GUID}\FxProperties).
class EndpointRegistryHook {
public:
    // Extracts "{GUID}" from a WASAPI endpoint ID like "{0.0.0.00000000}.{GUID}".
    static std::wstring extractEndpointGuid(const std::wstring& wasapiEndpointId);

    // Checks if UndulateAPO CLSID is already attached to the endpoint's FxProperties.
    static bool isEndpointHooked(const std::wstring& endpointGuid);

    // Backs up original FxProperties to HKLM\SOFTWARE\Undulate\Backups\{GUID} and attaches UndulateAPO.
    static EndpointHookResult attachToEndpoint(const std::wstring& endpointGuid);

    // Attaches UndulateAPO to all active/present render endpoints found in registry.
    static std::vector<EndpointHookResult> attachAllRenderEndpoints(bool& anyModified);

    // Restores all backed-up FxProperties values and deletes backup keys.
    static bool restoreAllBackups(bool& anyModified);

    // Restarts Windows Audio service (Audiosrv) so AudioEngine reloads newly attached APOs.
    static bool restartWindowsAudioService();
};

} // namespace undulate::service
