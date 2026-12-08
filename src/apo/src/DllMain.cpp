#include "undulate/apo/UndulateApo.hpp"

#include <atomic>
#include <cstring>
#include <new>

namespace {

HMODULE g_hModule = nullptr;

class UndulateClassFactory final : public IClassFactory {
public:
    UndulateClassFactory() {
        undulate::apo::g_moduleObjectCount.fetch_add(1, std::memory_order_relaxed);
    }
    ~UndulateClassFactory() {
        undulate::apo::g_moduleObjectCount.fetch_sub(1, std::memory_order_relaxed);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (ppvObject == nullptr) return E_POINTER;
        *ppvObject = nullptr;
        if (IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(IClassFactory))) {
            *ppvObject = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG next = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (next == 0) {
            delete this;
        }
        return next;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppvObject) override {
        if (ppvObject == nullptr) return E_POINTER;
        *ppvObject = nullptr;
        if (pUnkOuter != nullptr) return CLASS_E_NOAGGREGATION;

        auto* apo = new (std::nothrow) undulate::apo::UndulateApo();
        if (apo == nullptr) return E_OUTOFMEMORY;

        const HRESULT hr = apo->QueryInterface(riid, ppvObject);
        apo->Release();
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) {
            undulate::apo::g_moduleObjectCount.fetch_add(1, std::memory_order_relaxed);
        } else {
            undulate::apo::g_moduleObjectCount.fetch_sub(1, std::memory_order_relaxed);
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> refCount_{1};
};

HRESULT setRegString(HKEY root, const wchar_t* subKey, const wchar_t* valueName, const wchar_t* data) {
    HKEY hKey = nullptr;
    const LONG rc = RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS) {
        return HRESULT_FROM_WIN32(rc);
    }
    const DWORD bytes = static_cast<DWORD>((wcslen(data) + 1) * sizeof(wchar_t));
    const LONG wr = RegSetValueExW(hKey, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(data), bytes);
    RegCloseKey(hKey);
    return HRESULT_FROM_WIN32(wr);
}

} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow(void) {
    return undulate::apo::g_moduleObjectCount.load(std::memory_order_acquire) == 0 ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (ppv == nullptr) return E_POINTER;
    *ppv = nullptr;
    if (!IsEqualCLSID(rclsid, undulate::apo::CLSID_UndulateAPO)) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }

    auto* factory = new (std::nothrow) UndulateClassFactory();
    if (factory == nullptr) return E_OUTOFMEMORY;

    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllRegisterServer(void) {
    wchar_t modulePath[MAX_PATH]{};
    if (GetModuleFileNameW(g_hModule, modulePath, MAX_PATH) == 0) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    wchar_t clsidSubKey[128]{};
    swprintf_s(clsidSubKey, L"SOFTWARE\\Classes\\CLSID\\%s", undulate::ipc::kUndulateApoClsidStrW);
    HRESULT hr = setRegString(HKEY_LOCAL_MACHINE, clsidSubKey, nullptr, L"Undulate Audio Processor");
    if (FAILED(hr)) return hr;

    wchar_t inprocSubKey[160]{};
    swprintf_s(inprocSubKey, L"%s\\InprocServer32", clsidSubKey);
    hr = setRegString(HKEY_LOCAL_MACHINE, inprocSubKey, nullptr, modulePath);
    if (FAILED(hr)) return hr;

    hr = setRegString(HKEY_LOCAL_MACHINE, inprocSubKey, L"ThreadingModel", L"Both");
    if (FAILED(hr)) return hr;

    const size_t propsSize = sizeof(APO_REG_PROPERTIES) + 3 * sizeof(IID);
    auto* props = static_cast<APO_REG_PROPERTIES*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, propsSize));
    if (props == nullptr) return E_OUTOFMEMORY;

    undulate::apo::UndulateApo::fillRegistrationProperties(props);
    hr = RegisterAPO(props);
    HeapFree(GetProcessHeap(), 0, props);
    return hr;
}

STDAPI DllUnregisterServer(void) {
    UnregisterAPO(undulate::apo::CLSID_UndulateAPO);

    wchar_t clsidSubKey[128]{};
    swprintf_s(clsidSubKey, L"SOFTWARE\\Classes\\CLSID\\%s", undulate::ipc::kUndulateApoClsidStrW);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsidSubKey);
    return S_OK;
}
