#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#include "undulate/ipc/SharedMemoryTransport.hpp"

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace undulate::service {

struct AudioEndpointInfo {
    std::wstring id;
    std::wstring guid;
    std::wstring friendlyName;
    bool isDefault = false;
    bool isHooked = false;
    float volumeDb = 0.0f;
    float volumeScalar = 1.0f;
};

// Monitors Windows render audio endpoints and master volume via WASAPI.
// Updates SharedRuntimeInfo and EqualLoudness volume in SharedMemoryTransport,
// and optionally auto-hooks newly connected endpoints when running elevated.
class EndpointMonitor final
    : public IMMNotificationClient,
      public IAudioEndpointVolumeCallback {
public:
    explicit EndpointMonitor(bool autoHookEndpoints = false, bool publishSharedMemory = true);
    ~EndpointMonitor();

    bool start();
    void stop();

    // Polls current default render device & volume (safety fallback if OS misses callback).
    void pollDefaultEndpoint();
    void currentDefaultDevice(std::wstring& outId, std::wstring& outName, float& outVolDb, float& outVolScalar);
    uint64_t deviceRevision() const noexcept { return deviceRevision_.load(std::memory_order_acquire); }

    std::vector<AudioEndpointInfo> listActiveEndpoints();
    bool rescanAndHookIfNeeded();
    bool consumeRescanNeeded() noexcept;
    static bool setDefaultEndpoint(const std::wstring& deviceId);

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IMMNotificationClient
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR pwstrDeviceId, DWORD dwNewState) override;
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR pwstrDeviceId) override;
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR pwstrDeviceId) override;
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR pwstrDefaultDeviceId) override;
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR pwstrDeviceId, const PROPERTYKEY key) override;

    // IAudioEndpointVolumeCallback
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) override;

private:
    void bindDefaultEndpoint();
    void unbindVolumeCallback();
    void recreateEnumerator();
    void publishStateToSharedMemory(const std::wstring& id, const std::wstring& name, float volDb, float volScalar);

    std::atomic<ULONG> refCount_{1};
    std::atomic<uint64_t> deviceRevision_{0};
    std::atomic<bool> stopping_{false};
    std::atomic<bool> rescanNeeded_{false};
    std::atomic<bool> rebindNeeded_{false};
    std::atomic<bool> volumeRefreshNeeded_{false};
    bool autoHookEndpoints_ = false;
    bool publishSharedMemory_ = true;
    bool comInitialized_ = false;
    std::atomic<bool> started_{false};

    std::mutex bindMutex_;
    std::mutex mutex_;
    IMMDeviceEnumerator* enumerator_ = nullptr;
    IMMDevice* defaultDevice_ = nullptr;
    IAudioEndpointVolume* endpointVolume_ = nullptr;

    std::wstring currentDeviceId_;
    std::wstring currentDeviceName_;
    float currentVolumeDb_ = 0.0f;
    float currentVolumeScalar_ = 1.0f;
    uint32_t hookedCount_ = 0;

    undulate::ipc::SharedMemoryTransport sharedMem_;
};

} // namespace undulate::service
