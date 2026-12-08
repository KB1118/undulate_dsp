#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <audiomediatype.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <new>

namespace undulate::apo {

// Pure C++20 IAudioMediaType implementation (avoids ATL / audiomediatypecrt.lib dependency).
class AudioMediaTypeImpl final : public IAudioMediaType {
public:
    explicit AudioMediaTypeImpl(const UNCOMPRESSEDAUDIOFORMAT& fmt) noexcept : fmt_(fmt) {
        std::memset(&wfx_, 0, sizeof(wfx_));
        wfx_.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wfx_.Format.nChannels = static_cast<WORD>(fmt.dwSamplesPerFrame);
        wfx_.Format.nSamplesPerSec = static_cast<DWORD>(std::lround(fmt.fFramesPerSecond));
        wfx_.Format.wBitsPerSample = static_cast<WORD>(fmt.dwBytesPerSampleContainer * 8);
        wfx_.Format.nBlockAlign = static_cast<WORD>(wfx_.Format.nChannels * fmt.dwBytesPerSampleContainer);
        wfx_.Format.nAvgBytesPerSec = wfx_.Format.nSamplesPerSec * wfx_.Format.nBlockAlign;
        wfx_.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        wfx_.Samples.wValidBitsPerSample = static_cast<WORD>(fmt.dwValidBitsPerSample);
        wfx_.dwChannelMask = fmt.dwChannelMask;
        wfx_.SubFormat = fmt.guidFormatType;
    }

    static HRESULT create(const UNCOMPRESSEDAUDIOFORMAT& fmt, IAudioMediaType** ppOut) noexcept {
        if (ppOut == nullptr) return E_POINTER;
        *ppOut = nullptr;
        auto* obj = new (std::nothrow) AudioMediaTypeImpl(fmt);
        if (obj == nullptr) return E_OUTOFMEMORY;
        *ppOut = obj;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (ppvObject == nullptr) return E_POINTER;
        *ppvObject = nullptr;
        if (IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(IAudioMediaType))) {
            *ppvObject = static_cast<IAudioMediaType*>(this);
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

    HRESULT STDMETHODCALLTYPE IsCompressedFormat(BOOL* pfCompressed) override {
        if (pfCompressed == nullptr) return E_POINTER;
        *pfCompressed = FALSE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE IsEqual(IAudioMediaType* pIAudioType, DWORD* pdwFlags) override {
        if (pIAudioType == nullptr || pdwFlags == nullptr) return E_POINTER;
        *pdwFlags = 0;
        UNCOMPRESSEDAUDIOFORMAT other{};
        if (FAILED(pIAudioType->GetUncompressedAudioFormat(&other))) {
            return S_FALSE;
        }
        DWORD flags = 0;
        if (IsEqualGUID(fmt_.guidFormatType, other.guidFormatType)) {
            flags |= AUDIOMEDIATYPE_EQUAL_FORMAT_TYPES;
        }
        if (fmt_.dwSamplesPerFrame == other.dwSamplesPerFrame &&
            fmt_.dwBytesPerSampleContainer == other.dwBytesPerSampleContainer &&
            fmt_.dwValidBitsPerSample == other.dwValidBitsPerSample &&
            std::abs(fmt_.fFramesPerSecond - other.fFramesPerSecond) < 1.0f &&
            fmt_.dwChannelMask == other.dwChannelMask) {
            flags |= AUDIOMEDIATYPE_EQUAL_FORMAT_DATA;
        }
        *pdwFlags = flags;
        return (flags == (AUDIOMEDIATYPE_EQUAL_FORMAT_TYPES | AUDIOMEDIATYPE_EQUAL_FORMAT_DATA)) ? S_OK : S_FALSE;
    }

    const WAVEFORMATEX* STDMETHODCALLTYPE GetAudioFormat() override {
        return &wfx_.Format;
    }

    HRESULT STDMETHODCALLTYPE GetUncompressedAudioFormat(UNCOMPRESSEDAUDIOFORMAT* pUncompressedAudioFormat) override {
        if (pUncompressedAudioFormat == nullptr) return E_POINTER;
        *pUncompressedAudioFormat = fmt_;
        return S_OK;
    }

private:
    ~AudioMediaTypeImpl() = default;

    std::atomic<ULONG> refCount_{1};
    UNCOMPRESSEDAUDIOFORMAT fmt_{};
    WAVEFORMATEXTENSIBLE wfx_{};
};

} // namespace undulate::apo
