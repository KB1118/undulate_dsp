#include "undulate/ipc/SharedMemoryTransport.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <cstring>
#include <vector>

namespace undulate::ipc {

namespace {

HANDLE createSharedMappingWithDacl(const wchar_t* name, DWORD size, bool& createdNew) {
    // Allow SYSTEM (SY), Local Service (LS), Authenticated Users (AU), Everyone (WD),
    // ALL APPLICATION PACKAGES (AC), and NT SERVICE\Audiosrv so Tray, Service,
    // and audiodg.exe (Session 0 restricted service token) share the mapping seamlessly.
    PSECURITY_DESCRIPTOR pBaseSd = nullptr;
    PACL pFinalAcl = nullptr;
    SECURITY_DESCRIPTOR finalSd{};
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;

    const BOOL sddlOk = ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;AU)(A;;GA;;;WD)(A;;GA;;;AC)",
        SDDL_REVISION_1,
        &pBaseSd,
        nullptr);

    if (sddlOk && pBaseSd != nullptr) {
        BOOL daclPresent = FALSE;
        BOOL daclDefaulted = FALSE;
        PACL pBaseDacl = nullptr;
        if (GetSecurityDescriptorDacl(pBaseSd, &daclPresent, &pBaseDacl, &daclDefaulted) && daclPresent) {
            BYTE sidBuf[SECURITY_MAX_SID_SIZE]{};
            DWORD sidSize = sizeof(sidBuf);
            wchar_t domainBuf[128]{};
            DWORD domainSize = 128;
            SID_NAME_USE snu{};
            if (LookupAccountNameW(nullptr, L"NT SERVICE\\Audiosrv", sidBuf, &sidSize,
                                   domainBuf, &domainSize, &snu)) {
                EXPLICIT_ACCESSW ea{};
                ea.grfAccessPermissions = GENERIC_ALL;
                ea.grfAccessMode = GRANT_ACCESS;
                ea.grfInheritance = NO_INHERITANCE;
                ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
                ea.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
                ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(sidBuf);
                SetEntriesInAclW(1, &ea, pBaseDacl, &pFinalAcl);
            }
            if (InitializeSecurityDescriptor(&finalSd, SECURITY_DESCRIPTOR_REVISION)) {
                SetSecurityDescriptorDacl(&finalSd, TRUE, pFinalAcl ? pFinalAcl : pBaseDacl, FALSE);
                sa.lpSecurityDescriptor = &finalSd;
            }
        }
        if (sa.lpSecurityDescriptor == nullptr) {
            sa.lpSecurityDescriptor = pBaseSd;
        }
    }

    SetLastError(0);
    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        sa.lpSecurityDescriptor ? &sa : nullptr,
        PAGE_READWRITE,
        0,
        size,
        name);
    const DWORD err = GetLastError();
    createdNew = (hMap != nullptr && err != ERROR_ALREADY_EXISTS);

    if (pFinalAcl != nullptr) {
        LocalFree(pFinalAcl);
    }
    if (pBaseSd != nullptr) {
        LocalFree(pBaseSd);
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
    void* mapped = nullptr;
    bool createdNew = false;
    std::wstring chosenName;

    auto tryOpenOrCreate = [&](const wchar_t* candidate) -> bool {
        HANDLE candidateHandle = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, candidate);
        bool candidateCreated = false;
        if (candidateHandle == nullptr && createIfMissing) {
            candidateHandle = createSharedMappingWithDacl(candidate, bytes, candidateCreated);
        }
        if (candidateHandle == nullptr) {
            return false;
        }
        void* candidateView = MapViewOfFile(candidateHandle, FILE_MAP_ALL_ACCESS, 0, 0, bytes);
        if (candidateView == nullptr) {
            CloseHandle(candidateHandle);
            return false;
        }
        hMap = candidateHandle;
        mapped = candidateView;
        createdNew = candidateCreated;
        chosenName = candidate;
        return true;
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

    auto* mem = static_cast<SharedDspMemory*>(mapped);
    if (createdNew || mem->magic != kSharedMemoryMagic ||
        mem->version != kSharedMemoryVersion || mem->structSize != sizeof(SharedDspMemory)) {
        std::memset(mem, 0, sizeof(SharedDspMemory));
        mem->magic = kSharedMemoryMagic;
        mem->version = kSharedMemoryVersion;
        mem->structSize = sizeof(SharedDspMemory);
        initializeDefaultSharedConfig(mem->configTable.fallbackConfig);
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
    auto* scratch = new SharedConfigTable{};
    scratch->fallbackConfig = cfg;
    scratch->slotCount = 0;
    seqlockWrite(view_->configSeq, view_->configTable, *scratch);
    delete scratch;
}

void SharedMemoryTransport::writeConfigTable(const SharedConfigTable& table) {
    if (view_ == nullptr) {
        return;
    }
    seqlockWrite(view_->configSeq, view_->configTable, table);
}

bool SharedMemoryTransport::readConfigIfChanged(uint64_t& lastSeq, SharedDspConfig& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic || view_->version != kSharedMemoryVersion) {
        return false;
    }
    const uint64_t seq = view_->configSeq.load(std::memory_order_acquire);
    if (seq == lastSeq || (seq & 1ULL) != 0ULL) {
        return false;
    }
    auto* scratch = new (std::nothrow) SharedConfigTable{};
    if (scratch == nullptr) return false;
    uint64_t committedSeq = 0;
    const bool ok = seqlockRead(view_->configSeq, view_->configTable, *scratch, committedSeq);
    if (ok) {
        lastSeq = committedSeq;
        out = scratch->fallbackConfig;
    }
    delete scratch;
    return ok;
}

bool SharedMemoryTransport::readConfigForEndpoint(
    uint64_t& lastSeq,
    const char* endpointGuid,
    SharedDspConfig& out,
    SharedConfigTable& scratch) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic || view_->version != kSharedMemoryVersion) {
        return false;
    }
    const uint64_t seq = view_->configSeq.load(std::memory_order_acquire);
    if (seq == lastSeq || (seq & 1ULL) != 0ULL) {
        return false;
    }
    uint64_t committedSeq = 0;
    if (!seqlockRead(view_->configSeq, view_->configTable, scratch, committedSeq)) {
        return false;
    }
    lastSeq = committedSeq;

    if (endpointGuid != nullptr && endpointGuid[0] != '\0') {
        char targetGuid[kMaxEndpointGuidLen]{};
        extractNormalizedEndpointGuid(endpointGuid, targetGuid, sizeof(targetGuid));
        const uint32_t count = std::min<uint32_t>(scratch.slotCount, kMaxSharedEndpoints);
        for (uint32_t i = 0; i < count; ++i) {
            if (scratch.slots[i].valid != 0 &&
                std::strcmp(scratch.slots[i].endpointGuid, targetGuid) == 0) {
                out = scratch.slots[i].config;
                return true;
            }
        }
    }

    out = scratch.fallbackConfig;
    return true;
}

bool SharedMemoryTransport::readConfig(SharedDspConfig& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic || view_->version != kSharedMemoryVersion) {
        return false;
    }
    auto* scratch = new (std::nothrow) SharedConfigTable{};
    if (scratch == nullptr) return false;
    uint64_t seq = 0;
    const bool ok = seqlockRead(view_->configSeq, view_->configTable, *scratch, seq);
    if (ok) {
        out = scratch->fallbackConfig;
    }
    delete scratch;
    return ok;
}

bool SharedMemoryTransport::readConfigTable(SharedConfigTable& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic || view_->version != kSharedMemoryVersion) {
        return false;
    }
    uint64_t seq = 0;
    return seqlockRead(view_->configSeq, view_->configTable, out, seq);
}

void SharedMemoryTransport::writeRuntimeInfo(const SharedRuntimeInfo& info) {
    if (view_ == nullptr) {
        return;
    }
    seqlockWrite(view_->runtimeSeq, view_->runtime, info);
}

bool SharedMemoryTransport::readRuntimeInfoIfChanged(uint64_t& lastSeq, SharedRuntimeInfo& out) const noexcept {
    if (view_ == nullptr || view_->magic != kSharedMemoryMagic) {
        return false;
    }
    const uint64_t seq = view_->runtimeSeq.load(std::memory_order_acquire);
    if (seq == lastSeq || (seq & 1ULL) != 0ULL) {
        return false;
    }
    uint64_t committedSeq = 0;
    if (seqlockRead(view_->runtimeSeq, view_->runtime, out, committedSeq)) {
        lastSeq = committedSeq;
        return true;
    }
    return false;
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
