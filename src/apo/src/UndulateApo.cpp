#include "undulate/apo/UndulateApo.hpp"
#include "undulate/apo/AudioMediaTypeImpl.hpp"

#include <mmdeviceapi.h>
#include <ks.h>
#include <ksmedia.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace undulate::apo {

std::atomic<long> g_moduleObjectCount{0};

void UndulateApo::traceLog(const char* fmt, ...) {
    static std::mutex logMutex;
    std::lock_guard<std::mutex> lock(logMutex);

    CreateDirectoryW(L"C:\\ProgramData\\Undulate", nullptr);
    HANDLE hFile = CreateFileW(
        L"C:\\ProgramData\\Undulate\\apo.log",
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        wchar_t tempDir[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, tempDir) > 0) {
            std::wstring p = std::wstring(tempDir) + L"UndulateAPO.log";
            hFile = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        }
    }
    if (hFile == INVALID_HANDLE_VALUE) return;

    LARGE_INTEGER sz{};
    if (GetFileSizeEx(hFile, &sz) && sz.QuadPart > 65536) {
        CloseHandle(hFile);
        return;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    char line[512]{};
    const int prefixLen = std::snprintf(
        line, sizeof(line), "[%02u:%02u:%02u.%03u pid=%lu tid=%lu] ",
        st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
        GetCurrentProcessId(), GetCurrentThreadId());

    va_list args;
    va_start(args, fmt);
    const int bodyLen = std::vsnprintf(
        line + std::max(0, prefixLen),
        sizeof(line) - static_cast<size_t>(std::max(0, prefixLen)) - 2,
        fmt, args);
    va_end(args);

    const int total = std::max(0, prefixLen) + std::max(0, bodyLen);
    line[total] = '\r';
    line[total + 1] = '\n';
    DWORD written = 0;
    WriteFile(hFile, line, static_cast<DWORD>(total + 2), &written, nullptr);
    CloseHandle(hFile);
}

namespace {

constexpr PROPERTYKEY kPkeyAudioEndpointGuid = {
    {0x1DA5D803, 0xD492, 0x4EDD, {0x8C, 0x23, 0xE0, 0xC0, 0xFF, 0xEE, 0x7F, 0x0E}},
    4
};

bool isSupportedFloatFormat(const UNCOMPRESSEDAUDIOFORMAT& fmt) noexcept {
    return IsEqualGUID(fmt.guidFormatType, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) &&
           fmt.dwBytesPerSampleContainer == 4 &&
           fmt.dwValidBitsPerSample == 32 &&
           fmt.dwSamplesPerFrame >= 1 &&
           fmt.dwSamplesPerFrame <= 8 &&
           fmt.fFramesPerSecond >= 8000.0f &&
           fmt.fFramesPerSecond <= 384000.0f;
}

DWORD defaultChannelMask(DWORD channels) noexcept {
    switch (channels) {
    case 1: return KSAUDIO_SPEAKER_MONO;
    case 2: return KSAUDIO_SPEAKER_STEREO;
    case 4: return KSAUDIO_SPEAKER_QUAD;
    case 6: return KSAUDIO_SPEAKER_5POINT1;
    case 8: return KSAUDIO_SPEAKER_7POINT1_SURROUND;
    default: return 0;
    }
}

} // namespace

UndulateApo::UndulateApo(IUnknown* pUnkOuter)
    : pUnkOuter_(pUnkOuter != nullptr ? pUnkOuter : static_cast<IUnknown*>(&innerUnknown_)),
      scratchTable_(std::make_unique<undulate::ipc::SharedConfigTable>()) {
    g_moduleObjectCount.fetch_add(1, std::memory_order_relaxed);
    stagingConfig_.autoEq.curve.reserve(undulate::ipc::kMaxSharedCurvePoints);
    undulate::ipc::initializeDefaultSharedConfig(sharedCfg_);
    sharedMem_.openOrCreate(nullptr, true);
}

UndulateApo::~UndulateApo() {
    sharedMem_.close();
    g_moduleObjectCount.fetch_sub(1, std::memory_order_relaxed);
}

HRESULT UndulateApo::fillRegistrationProperties(APO_REG_PROPERTIES* props) noexcept {
    if (props == nullptr) {
        return E_POINTER;
    }
    props->clsid = CLSID_UndulateAPO;
    props->Flags = static_cast<APO_FLAG>(
        APO_FLAG_INPLACE |
        APO_FLAG_SAMPLESPERFRAME_MUST_MATCH |
        APO_FLAG_FRAMESPERSECOND_MUST_MATCH |
        APO_FLAG_BITSPERSAMPLE_MUST_MATCH);
    wcscpy_s(props->szFriendlyName, L"Undulate Audio Processor");
    wcscpy_s(props->szCopyrightInfo, L"Undulate");
    props->u32MajorVersion = 1;
    props->u32MinorVersion = 0;
    props->u32MinInputConnections = 1;
    props->u32MaxInputConnections = 1;
    props->u32MinOutputConnections = 1;
    props->u32MaxOutputConnections = 1;
    props->u32MaxInstances = 64;
    props->u32NumAPOInterfaces = 4;
    props->iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
    props->iidAPOInterfaceList[1] = __uuidof(IAudioProcessingObjectRT);
    props->iidAPOInterfaceList[2] = __uuidof(IAudioProcessingObjectConfiguration);
    props->iidAPOInterfaceList[3] = __uuidof(IAudioSystemEffects2);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE UndulateApo::nonDelegatingQueryInterface(REFIID riid, void** ppvObject) {
    if (ppvObject == nullptr) {
        return E_POINTER;
    }
    *ppvObject = nullptr;

    if (IsEqualIID(riid, __uuidof(IUnknown))) {
        *ppvObject = static_cast<IUnknown*>(&innerUnknown_);
        nonDelegatingAddRef();
        return S_OK;
    } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObject))) {
        *ppvObject = static_cast<IAudioProcessingObject*>(this);
    } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectRT))) {
        *ppvObject = static_cast<IAudioProcessingObjectRT*>(this);
    } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectConfiguration))) {
        *ppvObject = static_cast<IAudioProcessingObjectConfiguration*>(this);
    } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects)) ||
               IsEqualIID(riid, __uuidof(IAudioSystemEffects2))) {
        *ppvObject = static_cast<IAudioSystemEffects2*>(this);
    } else {
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

ULONG STDMETHODCALLTYPE UndulateApo::nonDelegatingAddRef() {
    return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG STDMETHODCALLTYPE UndulateApo::nonDelegatingRelease() {
    const ULONG next = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (next == 0) {
        delete this;
    }
    return next;
}

HRESULT STDMETHODCALLTYPE UndulateApo::QueryInterface(REFIID riid, void** ppvObject) {
    return pUnkOuter_->QueryInterface(riid, ppvObject);
}

ULONG STDMETHODCALLTYPE UndulateApo::AddRef() {
    return pUnkOuter_->AddRef();
}

ULONG STDMETHODCALLTYPE UndulateApo::Release() {
    return pUnkOuter_->Release();
}

HRESULT STDMETHODCALLTYPE UndulateApo::Reset() {
    if (locked_) {
        engine_.reset();
    }
    silentTailFramesRemaining_ = 0;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE UndulateApo::GetLatency(HNSTIME* pTime) {
    if (pTime == nullptr) {
        return E_POINTER;
    }
    const size_t latencySamples = engine_.autoEq().latencySamples();
    const double rate = std::max(sampleRate_, 8000.0);
    *pTime = static_cast<HNSTIME>((static_cast<double>(latencySamples) * 10000000.0) / rate);
    return S_OK;
}

HRESULT STDMETHODCALLTYPE UndulateApo::GetRegistrationProperties(APO_REG_PROPERTIES** ppRegProps) {
    if (ppRegProps == nullptr) {
        return E_POINTER;
    }
    *ppRegProps = nullptr;

    const size_t allocBytes = sizeof(APO_REG_PROPERTIES) + 3 * sizeof(IID);
    auto* props = static_cast<APO_REG_PROPERTIES*>(CoTaskMemAlloc(allocBytes));
    if (props == nullptr) {
        return E_OUTOFMEMORY;
    }
    std::memset(props, 0, allocBytes);
    fillRegistrationProperties(props);
    *ppRegProps = props;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE UndulateApo::Initialize(UINT32 cbDataSize, BYTE* pbyData) {
    if (initialized_) {
        return APOERR_ALREADY_INITIALIZED;
    }

    if (pbyData != nullptr) {
        if (cbDataSize < sizeof(APOInitBaseStruct)) {
            traceLog("Initialize E_INVALIDARG cb=%u", cbDataSize);
            return E_INVALIDARG;
        }
        const auto* base = reinterpret_cast<const APOInitBaseStruct*>(pbyData);
        if (!IsEqualCLSID(base->clsid, CLSID_UndulateAPO)) {
            wchar_t gotClsid[64]{};
            StringFromGUID2(base->clsid, gotClsid, 64);
            traceLog("Initialize CLSID mismatch cb=%u got=%ls", cbDataSize, gotClsid);
            return APOERR_INVALID_APO_CLSID;
        }

        endpointGuid_.clear();
        auto setGuidFromWide = [this](const wchar_t* wideStr) {
            if (!wideStr || wideStr[0] == L'\0') return;
            char utf8[undulate::ipc::kMaxEndpointStrLen]{};
            if (WideCharToMultiByte(CP_UTF8, 0, wideStr, -1, utf8, sizeof(utf8), nullptr, nullptr) > 1) {
                char norm[undulate::ipc::kMaxEndpointGuidLen]{};
                undulate::ipc::extractNormalizedEndpointGuid(utf8, norm, sizeof(norm));
                if (norm[0] != '\0') {
                    endpointGuid_ = norm;
                }
            }
        };

        if (cbDataSize >= sizeof(APOInitSystemEffects)) {
            const auto* sysFx = reinterpret_cast<const APOInitSystemEffects*>(pbyData);
            if (sysFx->pAPOEndpointProperties != nullptr) {
                PROPVARIANT var{};
                PropVariantInit(&var);
                if (SUCCEEDED(sysFx->pAPOEndpointProperties->GetValue(kPkeyAudioEndpointGuid, &var)) &&
                    var.vt == VT_LPWSTR && var.pwszVal != nullptr) {
                    setGuidFromWide(var.pwszVal);
                }
                PropVariantClear(&var);
            }
            if (endpointGuid_.empty() && sysFx->pDeviceCollection != nullptr) {
                UINT devIdx = 0;
                if (cbDataSize >= sizeof(APOInitSystemEffects2)) {
                    devIdx = reinterpret_cast<const APOInitSystemEffects2*>(pbyData)->nSoftwareIoDeviceInCollection;
                }
                IMMDevice* dev = nullptr;
                if (SUCCEEDED(sysFx->pDeviceCollection->Item(devIdx, &dev)) && dev != nullptr) {
                    LPWSTR rawId = nullptr;
                    if (SUCCEEDED(dev->GetId(&rawId)) && rawId != nullptr) {
                        setGuidFromWide(rawId);
                        CoTaskMemFree(rawId);
                    }
                    dev->Release();
                }
            }
        }
    }

    if (!sharedMem_.isOpen()) {
        sharedMem_.openOrCreate(nullptr, true);
    }
    initialized_ = true;
    return S_OK;
}

HRESULT UndulateApo::negotiateFormat(
    IAudioMediaType* pOppositeFormat,
    IAudioMediaType* pRequestedFormat,
    IAudioMediaType** ppSupportedFormat) const {
    if (pRequestedFormat == nullptr || ppSupportedFormat == nullptr) {
        return E_POINTER;
    }
    *ppSupportedFormat = nullptr;

    UNCOMPRESSEDAUDIOFORMAT req{};
    HRESULT hr = pRequestedFormat->GetUncompressedAudioFormat(&req);
    if (FAILED(hr)) {
        return APOERR_FORMAT_NOT_SUPPORTED;
    }

    UNCOMPRESSEDAUDIOFORMAT opp{};
    bool hasOpposite = false;
    if (pOppositeFormat != nullptr) {
        if (FAILED(pOppositeFormat->GetUncompressedAudioFormat(&opp))) {
            return APOERR_FORMAT_NOT_SUPPORTED;
        }
        hasOpposite = true;
    }

    const DWORD targetChannels = hasOpposite ? opp.dwSamplesPerFrame : std::clamp<DWORD>(req.dwSamplesPerFrame, 1, 8);
    const float targetRate = hasOpposite ? opp.fFramesPerSecond : std::clamp(req.fFramesPerSecond, 8000.0f, 384000.0f);
    const DWORD targetMask = hasOpposite ? opp.dwChannelMask : (req.dwChannelMask != 0 ? req.dwChannelMask : defaultChannelMask(targetChannels));

    if (targetChannels < 1 || targetChannels > 8 || targetRate < 8000.0f || targetRate > 384000.0f) {
        return APOERR_FORMAT_NOT_SUPPORTED;
    }

    const bool matchesTarget =
        isSupportedFloatFormat(req) &&
        req.dwSamplesPerFrame == targetChannels &&
        std::abs(req.fFramesPerSecond - targetRate) < 1.0f;

    if (matchesTarget) {
        *ppSupportedFormat = pRequestedFormat;
        pRequestedFormat->AddRef();
        return S_OK;
    }

    UNCOMPRESSEDAUDIOFORMAT proposed{};
    proposed.guidFormatType = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    proposed.dwSamplesPerFrame = targetChannels;
    proposed.dwBytesPerSampleContainer = 4;
    proposed.dwValidBitsPerSample = 32;
    proposed.fFramesPerSecond = targetRate;
    proposed.dwChannelMask = targetMask;

    hr = AudioMediaTypeImpl::create(proposed, ppSupportedFormat);
    if (FAILED(hr)) {
        traceLog("negotiateFormat FAILED create");
        return APOERR_FORMAT_NOT_SUPPORTED;
    }
    return S_FALSE;
}

HRESULT STDMETHODCALLTYPE UndulateApo::IsInputFormatSupported(
    IAudioMediaType* pOppositeFormat,
    IAudioMediaType* pRequestedInputFormat,
    IAudioMediaType** ppSupportedInputFormat) {
    return negotiateFormat(pOppositeFormat, pRequestedInputFormat, ppSupportedInputFormat);
}

HRESULT STDMETHODCALLTYPE UndulateApo::IsOutputFormatSupported(
    IAudioMediaType* pOppositeFormat,
    IAudioMediaType* pRequestedOutputFormat,
    IAudioMediaType** ppSupportedOutputFormat) {
    return negotiateFormat(pOppositeFormat, pRequestedOutputFormat, ppSupportedOutputFormat);
}

HRESULT STDMETHODCALLTYPE UndulateApo::GetInputChannelCount(UINT32* pu32ChannelCount) {
    if (pu32ChannelCount == nullptr) {
        return E_POINTER;
    }
    *pu32ChannelCount = numChannels_;
    return S_OK;
}

void UndulateApo::syncSharedConfigAndVolume() noexcept {
    const auto computeRuntimeVolumeDb = [this]() noexcept {
        return (sharedRuntime_.windowsVolumeScalar <= 0.001f)
            ? -60.0f
            : std::clamp(sharedRuntime_.windowsVolumeDb, -60.0f, 0.0f);
    };

    const bool runtimeUpdated = sharedMem_.readRuntimeInfoIfChanged(lastRuntimeSeq_, sharedRuntime_);
    const bool configUpdated = (scratchTable_ != nullptr)
        ? sharedMem_.readConfigForEndpoint(lastConfigSeq_, endpointGuid_.c_str(), sharedCfg_, *scratchTable_)
        : sharedMem_.readConfigIfChanged(lastConfigSeq_, sharedCfg_);

    if (configUpdated) {
        undulate::ipc::toDspConfig(sharedCfg_, stagingConfig_);
        if (sharedRuntime_.serviceRunning != 0) {
            stagingConfig_.equalLoudness.currentVolumeDb = computeRuntimeVolumeDb();
        }
        engine_.setConfig(stagingConfig_);
    } else if (runtimeUpdated && sharedRuntime_.serviceRunning != 0) {
        const float mappedDb = computeRuntimeVolumeDb();
        if (std::abs(stagingConfig_.equalLoudness.currentVolumeDb - mappedDb) > 0.05f) {
            stagingConfig_.equalLoudness.currentVolumeDb = mappedDb;
            engine_.updateEqualLoudnessVolume(mappedDb);
        }
    }
}

HRESULT STDMETHODCALLTYPE UndulateApo::LockForProcess(
    UINT32 u32NumInputConnections,
    APO_CONNECTION_DESCRIPTOR** ppInputConnections,
    UINT32 u32NumOutputConnections,
    APO_CONNECTION_DESCRIPTOR** ppOutputConnections) {
    if (locked_) {
        return APOERR_APO_LOCKED;
    }
    if (u32NumInputConnections != 1 || u32NumOutputConnections != 1) {
        return APOERR_NUM_CONNECTIONS_INVALID;
    }
    if (ppInputConnections == nullptr || ppOutputConnections == nullptr ||
        ppInputConnections[0] == nullptr || ppOutputConnections[0] == nullptr ||
        ppInputConnections[0]->pFormat == nullptr || ppOutputConnections[0]->pFormat == nullptr) {
        return E_POINTER;
    }

    UNCOMPRESSEDAUDIOFORMAT inFmt{};
    UNCOMPRESSEDAUDIOFORMAT outFmt{};
    if (FAILED(ppInputConnections[0]->pFormat->GetUncompressedAudioFormat(&inFmt)) ||
        FAILED(ppOutputConnections[0]->pFormat->GetUncompressedAudioFormat(&outFmt))) {
        return APOERR_INVALID_CONNECTION_FORMAT;
    }

    if (!isSupportedFloatFormat(inFmt) || !isSupportedFloatFormat(outFmt) ||
        inFmt.dwSamplesPerFrame != outFmt.dwSamplesPerFrame ||
        std::abs(inFmt.fFramesPerSecond - outFmt.fFramesPerSecond) >= 1.0f) {
        return APOERR_INVALID_CONNECTION_FORMAT;
    }

    numChannels_ = static_cast<UINT32>(inFmt.dwSamplesPerFrame);
    sampleRate_ = static_cast<double>(inFmt.fFramesPerSecond);
    maxFrameCount_ = std::max<UINT32>(
        ppInputConnections[0]->u32MaxFrameCount,
        ppOutputConnections[0]->u32MaxFrameCount);
    maxFrameCount_ = std::max<UINT32>(maxFrameCount_, 256);

    engine_.prepare(sampleRate_, maxFrameCount_);
    lastConfigSeq_ = 0;
    lastRuntimeSeq_ = 0;
    syncSharedConfigAndVolume();

    locked_ = true;
    silentTailFramesRemaining_ = 0;
    loggedFirstProcess_ = false;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE UndulateApo::UnlockForProcess() {
    if (!locked_) {
        return APOERR_ALREADY_UNLOCKED;
    }
    locked_ = false;
    silentTailFramesRemaining_ = 0;
    engine_.reset();
    return S_OK;
}

void STDMETHODCALLTYPE UndulateApo::APOProcess(
    UINT32 u32NumInputConnections,
    APO_CONNECTION_PROPERTY** ppInputConnections,
    UINT32 u32NumOutputConnections,
    APO_CONNECTION_PROPERTY** ppOutputConnections) {
    if (!locked_ || u32NumInputConnections != 1 || u32NumOutputConnections != 1 ||
        ppInputConnections == nullptr || ppOutputConnections == nullptr ||
        ppInputConnections[0] == nullptr || ppOutputConnections[0] == nullptr) {
        return;
    }

    APO_CONNECTION_PROPERTY* inConn = ppInputConnections[0];
    APO_CONNECTION_PROPERTY* outConn = ppOutputConnections[0];
    const UINT32 frameCount = inConn->u32ValidFrameCount;

    syncSharedConfigAndVolume();

    if (!loggedFirstProcess_) {
        loggedFirstProcess_ = true;
    }

    auto* inBuf = reinterpret_cast<float*>(inConn->pBuffer);
    auto* outBuf = reinterpret_cast<float*>(outConn->pBuffer);

    if (frameCount == 0 || inBuf == nullptr || outBuf == nullptr) {
        outConn->u32ValidFrameCount = 0;
        outConn->u32BufferFlags = BUFFER_SILENT;
        return;
    }

    if (inConn->u32BufferFlags == BUFFER_SILENT) {
        const bool reverbNeedsTail = engine_.config().masterEnabled && engine_.config().reverberation.enabled;
        const bool needsDrain = reverbNeedsTail || engine_.isMasterSmoothing() || (silentTailFramesRemaining_ > 0);
        if (!needsDrain) {
            if (outBuf != inBuf) {
                std::memset(outBuf, 0, static_cast<size_t>(frameCount) * numChannels_ * sizeof(float));
            }
            outConn->u32ValidFrameCount = frameCount;
            outConn->u32BufferFlags = BUFFER_SILENT;
            return;
        }
        if (silentTailFramesRemaining_ > frameCount) {
            silentTailFramesRemaining_ -= frameCount;
        } else {
            silentTailFramesRemaining_ = 0;
        }
        std::memset(outBuf, 0, static_cast<size_t>(frameCount) * numChannels_ * sizeof(float));
    } else {
        if (outBuf != inBuf) {
            std::memcpy(outBuf, inBuf, static_cast<size_t>(frameCount) * numChannels_ * sizeof(float));
        }
        const size_t autoEqLat = engine_.config().masterEnabled ? engine_.autoEq().latencySamples() : 0;
        silentTailFramesRemaining_ = (autoEqLat > 0) ? (autoEqLat * 4) : 0;
    }

    engine_.processInterleaved(outBuf, frameCount, numChannels_);

    outConn->u32ValidFrameCount = frameCount;
    outConn->u32BufferFlags = BUFFER_VALID;
    totalProcessedFrames_ += frameCount;

    const bool isValidAudio = (inConn->u32BufferFlags != BUFFER_SILENT);
    const uint64_t nowMs = GetTickCount64();
    bool shouldPublishTelemetry = isValidAudio;
    if (!shouldPublishTelemetry) {
        char runtimeGuid[undulate::ipc::kMaxEndpointGuidLen]{};
        undulate::ipc::extractNormalizedEndpointGuid(sharedRuntime_.activeEndpointId, runtimeGuid, sizeof(runtimeGuid));
        if (endpointGuid_.empty() || (runtimeGuid[0] != '\0' && endpointGuid_ == runtimeGuid)) {
            shouldPublishTelemetry = true;
        } else {
            undulate::ipc::SharedTelemetry curTel{};
            if (!sharedMem_.readTelemetry(curTel) ||
                curTel.activeEndpointGuid[0] == '\0' ||
                endpointGuid_ == curTel.activeEndpointGuid ||
                (nowMs - curTel.lastAudioTickMs) > 1500) {
                shouldPublishTelemetry = true;
            }
        }
    }

    if (shouldPublishTelemetry) {
        const auto dspTel = engine_.telemetry();
        undulate::ipc::SharedTelemetry tel{};
        tel.inputPeakDb = dspTel.inputPeakDb;
        tel.outputPeakDb = dspTel.outputPeakDb;
        tel.limiterGainReductionDb = dspTel.limiterGainReductionDb;
        tel.computedAutoInputGainDb = dspTel.computedAutoInputGainDb;
        tel.sampleRate = dspTel.sampleRate;
        tel.bufferSize = dspTel.bufferSize;
        tel.processedFrames = totalProcessedFrames_;
        tel.lastAudioTickMs = isValidAudio ? nowMs : 0;
        if (!endpointGuid_.empty()) {
            strncpy_s(tel.activeEndpointGuid, endpointGuid_.c_str(), _TRUNCATE);
        }
        tel.active = dspTel.active ? 1 : 0;
        sharedMem_.writeTelemetry(tel);
    }
}

UINT32 STDMETHODCALLTYPE UndulateApo::CalcInputFrames(UINT32 u32OutputFrameCount) {
    return u32OutputFrameCount;
}

UINT32 STDMETHODCALLTYPE UndulateApo::CalcOutputFrames(UINT32 u32InputFrameCount) {
    return u32InputFrameCount;
}

HRESULT STDMETHODCALLTYPE UndulateApo::GetEffectsList(
    LPGUID* ppEffectsIds,
    UINT* pcEffects,
    HANDLE /*Event*/) {
    if (ppEffectsIds == nullptr || pcEffects == nullptr) {
        return E_POINTER;
    }
    *ppEffectsIds = nullptr;
    *pcEffects = 0;

    if (!engine_.config().masterEnabled) {
        return S_OK;
    }

    auto* guids = static_cast<LPGUID>(CoTaskMemAlloc(sizeof(GUID)));
    if (guids == nullptr) {
        return E_OUTOFMEMORY;
    }
    guids[0] = GUID_UndulateEqualizerEffect;
    *ppEffectsIds = guids;
    *pcEffects = 1;
    return S_OK;
}

} // namespace undulate::apo
