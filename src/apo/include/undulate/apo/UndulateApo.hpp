#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <unknwn.h>
#include <audioenginebaseapo.h>
#include <audiomediatype.h>

#include "undulate/dsp/DspEngine.hpp"
#include "undulate/ipc/SharedDspState.hpp"
#include "undulate/ipc/SharedMemoryTransport.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace undulate::apo {

// {9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}
inline constexpr CLSID CLSID_UndulateAPO = {
    0x9C4B7E2A, 0x8F31, 0x4D62, {0xB9, 0xE4, 0x7A, 0x1C, 0x3F, 0x5D, 0x20, 0x48}
};

// {FC1CFC9B-B9D6-4CFA-B5E0-4BB2166878B2} - Windows Equalizer system effect GUID
inline constexpr GUID GUID_UndulateEqualizerEffect = {
    0xFC1CFC9B, 0xB9D6, 0x4CFA, {0xB5, 0xE0, 0x4B, 0xB2, 0x16, 0x68, 0x78, 0xB2}
};

extern std::atomic<long> g_moduleObjectCount;

class UndulateApo final
    : public IAudioProcessingObject,
      public IAudioProcessingObjectRT,
      public IAudioProcessingObjectConfiguration,
      public IAudioSystemEffects2 {
public:
    explicit UndulateApo(IUnknown* pUnkOuter = nullptr);
    ~UndulateApo();

    UndulateApo(const UndulateApo&) = delete;
    UndulateApo& operator=(const UndulateApo&) = delete;

    static HRESULT fillRegistrationProperties(APO_REG_PROPERTIES* props) noexcept;
    static void traceLog(const char* fmt, ...);

    // Non-delegating IUnknown for COM aggregation (used by ClassFactory::CreateInstance)
    HRESULT STDMETHODCALLTYPE nonDelegatingQueryInterface(REFIID riid, void** ppvObject);
    ULONG STDMETHODCALLTYPE nonDelegatingAddRef();
    ULONG STDMETHODCALLTYPE nonDelegatingRelease();

    // IUnknown (delegates to pUnkOuter_ when aggregated)
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IAudioProcessingObject
    HRESULT STDMETHODCALLTYPE Reset() override;
    HRESULT STDMETHODCALLTYPE GetLatency(HNSTIME* pTime) override;
    HRESULT STDMETHODCALLTYPE GetRegistrationProperties(APO_REG_PROPERTIES** ppRegProps) override;
    HRESULT STDMETHODCALLTYPE Initialize(UINT32 cbDataSize, BYTE* pbyData) override;
    HRESULT STDMETHODCALLTYPE IsInputFormatSupported(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedInputFormat,
        IAudioMediaType** ppSupportedInputFormat) override;
    HRESULT STDMETHODCALLTYPE IsOutputFormatSupported(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedOutputFormat,
        IAudioMediaType** ppSupportedOutputFormat) override;
    HRESULT STDMETHODCALLTYPE GetInputChannelCount(UINT32* pu32ChannelCount) override;

    // IAudioProcessingObjectConfiguration
    HRESULT STDMETHODCALLTYPE LockForProcess(
        UINT32 u32NumInputConnections,
        APO_CONNECTION_DESCRIPTOR** ppInputConnections,
        UINT32 u32NumOutputConnections,
        APO_CONNECTION_DESCRIPTOR** ppOutputConnections) override;
    HRESULT STDMETHODCALLTYPE UnlockForProcess() override;

    // IAudioProcessingObjectRT
    void STDMETHODCALLTYPE APOProcess(
        UINT32 u32NumInputConnections,
        APO_CONNECTION_PROPERTY** ppInputConnections,
        UINT32 u32NumOutputConnections,
        APO_CONNECTION_PROPERTY** ppOutputConnections) override;
    UINT32 STDMETHODCALLTYPE CalcInputFrames(UINT32 u32OutputFrameCount) override;
    UINT32 STDMETHODCALLTYPE CalcOutputFrames(UINT32 u32InputFrameCount) override;

    // IAudioSystemEffects2 (inherits IAudioSystemEffects)
    HRESULT STDMETHODCALLTYPE GetEffectsList(
        LPGUID* ppEffectsIds,
        UINT* pcEffects,
        HANDLE Event) override;

private:
    class InnerUnknown final : public IUnknown {
    public:
        explicit InnerUnknown(UndulateApo* owner) noexcept : owner_(owner) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
            return owner_->nonDelegatingQueryInterface(riid, ppvObject);
        }
        ULONG STDMETHODCALLTYPE AddRef() override {
            return owner_->nonDelegatingAddRef();
        }
        ULONG STDMETHODCALLTYPE Release() override {
            return owner_->nonDelegatingRelease();
        }
    private:
        UndulateApo* owner_;
    };

    HRESULT negotiateFormat(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedFormat,
        IAudioMediaType** ppSupportedFormat) const;
    void syncSharedConfigAndVolume() noexcept;

    InnerUnknown innerUnknown_{this};
    IUnknown* pUnkOuter_ = nullptr;
    std::atomic<ULONG> refCount_{1};
    bool initialized_ = false;
    bool locked_ = false;
    UINT32 numChannels_ = 2;
    double sampleRate_ = 48000.0;
    UINT32 maxFrameCount_ = 4096;

    undulate::dsp::DspEngine engine_;
    undulate::dsp::DspConfig stagingConfig_;
    undulate::ipc::SharedMemoryTransport sharedMem_;
    undulate::ipc::SharedDspConfig sharedCfg_{};
    undulate::ipc::SharedRuntimeInfo sharedRuntime_{};
    std::unique_ptr<undulate::ipc::SharedConfigTable> scratchTable_;
    std::string endpointGuid_;
    uint64_t lastConfigSeq_ = 0;
    uint64_t lastRuntimeSeq_ = 0;
    uint64_t totalProcessedFrames_ = 0;
    size_t silentTailFramesRemaining_ = 0;
    bool loggedFirstProcess_ = false;
};

} // namespace undulate::apo
