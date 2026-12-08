#include "undulate/ipc/SharedMemoryTransport.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>

#include <cstring>

namespace undulate::ipc {

namespace {

HANDLE createSharedMappingWithDacl(const wchar_t* name, DWORD size, bool& createdNew) {
    // Allow SYSTEM (SY), Local Service (LS), NT SERVICE\Audiosrv, and Authenticated Users (AU)
    // full access so Tray, Service, and APO DLL inside audiodg.exe communicate cleanly across sessions.
    PSECURITY_DESCRIPTOR pSd = nullptr;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;

    const BOOL sddlOk = ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;S-1-5-80-3139157870-2983391045-3678747466-658725711-975953008)(A;;GA;;;AU)",
        SDDL_REVISION_1,
        &pSd,
        nullptr);
    if (sddlOk) {
        sa.lpSecurityDescriptor = pSd;
    }

    SetLastError(0);
    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        sddlOk ? &sa : nullptr,
        PAGE_READWRITE,
        0,
        size,
        name);
    const DWORD err = GetLastError();
    createdNew = (hMap != nullptr && err != ERROR_ALREADY_EXISTS);

    if (pSd != nullptr) {
        LocalFree(pSd);
    }
    return hMap;
}

template <typename T>
void seqlockWrite(std::atomic<uint64_t>& seq, T& dst, const T& src) noexcept {
    uint64_t cur = seq.load(std::memory_order_relaxed);
    if ((cur & 1ULL) != 0ULL) {
        ++cur;
    }
    seq.store(cur + 1, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_acq_rel);
    std::memcpy(&dst, &src, sizeof(T));
    std::atomic_thread_fence(std::memory_order_release);
    seq.store(cur + 2, std::memory_order_release);
}

template <typename T>
bool seqlockRead(const std::atomic<uint64_t>& seq, const T& src, T& dst, uint64_t& outSeq) noexcept {
    for (int attempt = 0; attempt < 8; ++attempt) {
        const uint64_t s1 = seq.load(std::memory_order_acquire);
        if ((s1 & 1ULL) != 0ULL) {
            continue;
        }
        std::memcpy(&dst, &src, sizeof(T));
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint64_t s2 = seq.load(std::memory_order_acquire);
        if (s1 == s2) {
            outSeq = s2;
            return true;
        }
    }
    return false;
}

} // namespace

SharedMemoryTransport::~SharedMemoryTransport() {
    close();
}

bool SharedMemoryTransport::openOrCreate(const wchar_t* mappingName, bool createIfMissing) {
    close();

    const DWORD bytes = static_cast<DWORD>(sizeof(SharedDspMemory));
    HANDLE hMap = nullptr;
    bool createdNew = false;
    std::wstring chosenName;

    auto tryOpenOrCreate = [&](const wchar_t* candidate) -> bool {
        hMap = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, candidate);
        if (hMap != nullptr) {
            createdNew = false;
            chosenName = candidate;
            return true;
        }
        if (createIfMissing) {
            hMap = createSharedMappingWithDacl(candidate, bytes, createdNew);
            if (hMap != nullptr) {
                chosenName = candidate;
                return true;
            }
        }
        return false;
    };

    if (mappingName != nullptr) {
        if (!tryOpenOrCreate(mappingName)) {
            return false;
        }
    } else {
        if (!tryOpenOrCreate(kDefaultSharedMemoryNameW)) {
            if (!tryOpenOrCreate(kLocalFallbackSharedMemoryNameW)) {
                return false;
            }
        }
    }

    void* mapped = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, bytes);
    if (mapped == nullptr) {
        CloseHandle(hMap);
        return false;
    }

    auto* mem = static_cast<SharedDspMemory*>(mapped);
    if (createdNew || mem->magic != kSharedMemoryMagic || mem->version != kSharedMemoryVersion) {
        std::memset(mem, 0, sizeof(SharedDspMemory));
        mem->magic = kSharedMemoryMagic;
        mem->version = kSharedMemoryVersion;
        mem->structSize = sizeof(SharedDspMemory);
        initializeDefaultSharedConfig(mem->config);
        mem->configSeq.store(2, std::memory_order_release);
        mem->runtimeSeq.store(2, std::memory_order_release);
        mem->telemetrySeq.store(2, std::memory_order_release);
    }

    mappingHandle_ = hMap;
    view_ = mem;
    activeName_ = chosenName;
    return true;
}

void SharedMemoryTransport::close() {
    if (view_ != nullptr) {
        UnmapViewOfFile(view_);
        view_ = nullptr;
    }
    if (mappingHandle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(mappingHandle_));
        mappingHandle_ = nullptr;
    }
    activeName_.clear();
}

void SharedMemoryTransport::writeConfig(const SharedDspConfig& cfg) {
    if (view_ == nullptr) {
        return;
    }
    seqlockWrite(view_->configSeq, view_->config, cfg);
}

bool SharedMemoryTransport::readConfigIfChanged(uint64_t& lastSeq, SharedDspConfig& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic) {
        return false;
    }
    const uint64_t seq = view_->configSeq.load(std::memory_order_acquire);
    if (seq == lastSeq || (seq & 1ULL) != 0ULL) {
        return false;
    }
    uint64_t committedSeq = 0;
    if (seqlockRead(view_->configSeq, view_->config, out, committedSeq)) {
        lastSeq = committedSeq;
        return true;
    }
    return false;
}

bool SharedMemoryTransport::readConfig(SharedDspConfig& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic) {
        return false;
    }
    uint64_t seq = 0;
    return seqlockRead(view_->configSeq, view_->config, out, seq);
}

void SharedMemoryTransport::writeRuntimeInfo(const SharedRuntimeInfo& info) {
    if (view_ == nullptr) {
        return;
    }
    seqlockWrite(view_->runtimeSeq, view_->runtime, info);
}

bool SharedMemoryTransport::readRuntimeInfo(SharedRuntimeInfo& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic) {
        return false;
    }
    uint64_t seq = 0;
    return seqlockRead(view_->runtimeSeq, view_->runtime, out, seq);
}

void SharedMemoryTransport::writeTelemetry(const SharedTelemetry& telemetry) {
    if (view_ == nullptr) {
        return;
    }
    seqlockWrite(view_->telemetrySeq, view_->telemetry, telemetry);
}

bool SharedMemoryTransport::readTelemetry(SharedTelemetry& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic) {
        return false;
    }
    uint64_t seq = 0;
    return seqlockRead(view_->telemetrySeq, view_->telemetry, out, seq);
}

} // namespace undulate::ipc
