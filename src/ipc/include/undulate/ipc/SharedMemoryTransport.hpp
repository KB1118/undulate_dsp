#pragma once

#include "undulate/ipc/SharedDspState.hpp"

#include <cstdint>
#include <string>

namespace undulate::ipc {

// Cross-process memory-mapped transport between UndulateService, UndulateTray, and UndulateAPO.
class SharedMemoryTransport {
public:
    SharedMemoryTransport() = default;
    ~SharedMemoryTransport();

    SharedMemoryTransport(const SharedMemoryTransport&) = delete;
    SharedMemoryTransport& operator=(const SharedMemoryTransport&) = delete;

    // Opens existing mapping or creates a new one.
    // If mappingName is nullptr, tries Global\UndulateDspSharedMemory then Local\UndulateDspSharedMemory.
    bool openOrCreate(const wchar_t* mappingName = nullptr, bool createIfMissing = true);
    void close();

    bool isOpen() const noexcept { return view_ != nullptr; }
    bool isGlobalMapping() const noexcept { return activeName_ == kDefaultSharedMemoryNameW; }
    const std::wstring& activeMappingName() const noexcept { return activeName_; }

    void writeConfig(const SharedDspConfig& cfg);
    void writeConfigTable(const SharedConfigTable& table);
    bool readConfigIfChanged(uint64_t& lastSeq, SharedDspConfig& out) const noexcept;
    bool readConfigForEndpoint(uint64_t& lastSeq, const char* endpointGuid,
                               SharedDspConfig& out, SharedConfigTable& scratch) const noexcept;
    bool readConfig(SharedDspConfig& out) const noexcept;
    bool readConfigTable(SharedConfigTable& out) const noexcept;

    void writeRuntimeInfo(const SharedRuntimeInfo& info);
    bool readRuntimeInfoIfChanged(uint64_t& lastSeq, SharedRuntimeInfo& out) const noexcept;
    bool readRuntimeInfo(SharedRuntimeInfo& out) const noexcept;

    void writeTelemetry(const SharedTelemetry& telemetry);
    bool readTelemetry(SharedTelemetry& out) const noexcept;

private:
    void* mappingHandle_ = nullptr;
    SharedDspMemory* view_ = nullptr;
    std::wstring activeName_;
};

} // namespace undulate::ipc
