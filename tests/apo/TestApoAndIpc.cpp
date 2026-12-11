#include "TestFramework.hpp"
#include "undulate/apo/AudioMediaTypeImpl.hpp"
#include "undulate/apo/UndulateApo.hpp"
#include "undulate/dsp/GraphicEqParser.hpp"
#include "undulate/ipc/SharedDspState.hpp"
#include "undulate/ipc/SharedMemoryTransport.hpp"
#include "undulate/service/EndpointMonitor.hpp"
#include "undulate/service/EndpointRegistryHook.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <audiomediatype.h>
#include <ks.h>
#include <ksmedia.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

using namespace undulate::dsp;
using namespace undulate::ipc;

UNDULATE_TEST(SharedMemoryTransportRoundTrip) {
    SharedMemoryTransport writer;
    SharedMemoryTransport reader;
    EXPECT_TRUE(writer.openOrCreate(L"Local\\UndulateUnitTestSharedMem", true));
    EXPECT_TRUE(reader.openOrCreate(L"Local\\UndulateUnitTestSharedMem", false));

    std::ifstream file("squig link example.txt");
    EXPECT_TRUE(file.is_open());
    std::ostringstream ss;
    ss << file.rdbuf();
    const auto parsed = GraphicEqParser::parse(ss.str(), true);
    EXPECT_TRUE(parsed.success);

    DspConfig cfg;
    cfg.masterEnabled = true;
    cfg.bufferSize = 1024;
    cfg.autoEq = {true, 0.85f, parsed.normalizedPoints};
    cfg.bassTuner = {true, BassType::SustainCompressor, 75.0f, 3.0f};
    cfg.channelBalance = {true, 0.0f, -4.5f};

    SharedDspConfig sCfg{};
    fromDspConfig(cfg, sCfg);
    writer.writeConfig(sCfg);

    uint64_t seq = 0;
    SharedDspConfig outCfg{};
    EXPECT_TRUE(reader.readConfigIfChanged(seq, outCfg));
    EXPECT_FALSE(reader.readConfigIfChanged(seq, outCfg)); // Unchanged on second read

    DspConfig roundTrip;
    toDspConfig(outCfg, roundTrip);
    EXPECT_TRUE(roundTrip.autoEq.enabled);
    EXPECT_NEAR(roundTrip.autoEq.strength, 0.85f, 1e-5);
    EXPECT_TRUE(roundTrip.autoEq.curve.size() == 127);
    EXPECT_TRUE(roundTrip.bassTuner.type == BassType::SustainCompressor);
    EXPECT_NEAR(roundTrip.channelBalance.rightGainDb, -4.5f, 1e-5);

    SharedTelemetry tel{};
    tel.sampleRate = 48000;
    tel.processedFrames = 9600;
    tel.active = 1;
    writer.writeTelemetry(tel);

    SharedTelemetry telOut{};
    EXPECT_TRUE(reader.readTelemetry(telOut));
    EXPECT_TRUE(telOut.sampleRate == 48000);
    EXPECT_TRUE(telOut.processedFrames == 9600);
    EXPECT_TRUE(telOut.active == 1);
}

UNDULATE_TEST(ApoComInstantiationFormatNegotiationAndProcessing) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    // Ensure shared memory exists and load a clean config before APO loads
    SharedMemoryTransport ctrl;
    EXPECT_TRUE(ctrl.openOrCreate(nullptr, true));

    HMODULE dll = LoadLibraryW(L"build\\apo\\UndulateAPO.dll");
    EXPECT_TRUE(dll != nullptr);

    using FnGetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*);
    using FnCanUnload = HRESULT(STDAPICALLTYPE*)(void);
    auto pGetClassObj = reinterpret_cast<FnGetClassObject>(GetProcAddress(dll, "DllGetClassObject"));
    auto pCanUnload = reinterpret_cast<FnCanUnload>(GetProcAddress(dll, "DllCanUnloadNow"));
    EXPECT_TRUE(pGetClassObj != nullptr);
    EXPECT_TRUE(pCanUnload != nullptr);

    {
        IClassFactory* factory = nullptr;
        EXPECT_TRUE(SUCCEEDED(pGetClassObj(undulate::apo::CLSID_UndulateAPO, __uuidof(IClassFactory),
                                           reinterpret_cast<void**>(&factory))));
        EXPECT_TRUE(factory != nullptr);

        IAudioProcessingObject* apo = nullptr;
        EXPECT_TRUE(SUCCEEDED(factory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject),
                                                      reinterpret_cast<void**>(&apo))));
        factory->Release();
        EXPECT_TRUE(apo != nullptr);

        IAudioProcessingObjectRT* apoRt = nullptr;
        IAudioProcessingObjectConfiguration* apoCfg = nullptr;
        IAudioSystemEffects2* sysFx = nullptr;
        EXPECT_TRUE(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectRT), reinterpret_cast<void**>(&apoRt))));
        EXPECT_TRUE(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration), reinterpret_cast<void**>(&apoCfg))));
        EXPECT_TRUE(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioSystemEffects2), reinterpret_cast<void**>(&sysFx))));

        APO_REG_PROPERTIES* props = nullptr;
        EXPECT_TRUE(SUCCEEDED(apo->GetRegistrationProperties(&props)));
        EXPECT_TRUE(props != nullptr);
        EXPECT_TRUE((props->Flags & APO_FLAG_INPLACE) != 0);
        EXPECT_TRUE(wcscmp(props->szFriendlyName, L"Undulate Audio Processor") == 0);
        CoTaskMemFree(props);

        APOInitSystemEffects2 initStruct{};
        initStruct.APOInit.cbSize = sizeof(APOInitSystemEffects2);
        initStruct.APOInit.clsid = undulate::apo::CLSID_UndulateAPO;
        EXPECT_TRUE(SUCCEEDED(apo->Initialize(sizeof(initStruct), reinterpret_cast<BYTE*>(&initStruct))));

        // Format negotiation: PCM16 should return S_FALSE and propose IEEE_FLOAT
        UNCOMPRESSEDAUDIOFORMAT pcm16{};
        pcm16.guidFormatType = KSDATAFORMAT_SUBTYPE_PCM;
        pcm16.dwSamplesPerFrame = 2;
        pcm16.dwBytesPerSampleContainer = 2;
        pcm16.dwValidBitsPerSample = 16;
        pcm16.fFramesPerSecond = 48000.0f;
        pcm16.dwChannelMask = KSAUDIO_SPEAKER_STEREO;

        IAudioMediaType* pcmType = nullptr;
        IAudioMediaType* proposedType = nullptr;
        EXPECT_TRUE(SUCCEEDED(undulate::apo::AudioMediaTypeImpl::create(pcm16, &pcmType)));
        const HRESULT hrPcm = apo->IsInputFormatSupported(nullptr, pcmType, &proposedType);
        EXPECT_TRUE(hrPcm == S_FALSE);
        EXPECT_TRUE(proposedType != nullptr);

        UNCOMPRESSEDAUDIOFORMAT propFmt{};
        EXPECT_TRUE(SUCCEEDED(proposedType->GetUncompressedAudioFormat(&propFmt)));
        EXPECT_TRUE(IsEqualGUID(propFmt.guidFormatType, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != FALSE);
        EXPECT_TRUE(propFmt.dwValidBitsPerSample == 32);

        // Float format should return S_OK
        IAudioMediaType* confirmedFloat = nullptr;
        EXPECT_TRUE(apo->IsInputFormatSupported(nullptr, proposedType, &confirmedFloat) == S_OK);
        EXPECT_TRUE(confirmedFloat != nullptr);

        // Lock for process
        APO_CONNECTION_DESCRIPTOR inDesc{};
        inDesc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
        inDesc.u32MaxFrameCount = 1024;
        inDesc.pFormat = proposedType;
        inDesc.u32Signature = APO_CONNECTION_DESCRIPTOR_SIGNATURE;

        APO_CONNECTION_DESCRIPTOR outDesc = inDesc;
        APO_CONNECTION_DESCRIPTOR* inPtrs[1] = {&inDesc};
        APO_CONNECTION_DESCRIPTOR* outPtrs[1] = {&outDesc};
        EXPECT_TRUE(SUCCEEDED(apoCfg->LockForProcess(1, inPtrs, 1, outPtrs)));

        // Push active config into shared memory: squig link AutoEq + Right channel -6 dB
        std::ifstream file("squig link example.txt");
        std::ostringstream ss;
        ss << file.rdbuf();
        const auto parsed = GraphicEqParser::parse(ss.str(), true);
        EXPECT_TRUE(parsed.success);

        DspConfig liveCfg;
        liveCfg.masterEnabled = true;
        liveCfg.bufferSize = 512;
        liveCfg.autoEq = {true, 1.0f, parsed.normalizedPoints};
        liveCfg.channelBalance = {true, 0.0f, -6.0f};
        SharedDspConfig liveShared{};
        fromDspConfig(liveCfg, liveShared);
        ctrl.writeConfig(liveShared);

        // Process 16 chunks of 480 frames (7680 frames) of 1 kHz stereo sine
        constexpr UINT32 chunkFrames = 480;
        std::vector<float> audioBuf(chunkFrames * 2, 0.0f);
        double lastRmsL = 0.0;
        double lastRmsR = 0.0;
        for (int blk = 0; blk < 16; ++blk) {
            for (UINT32 i = 0; i < chunkFrames; ++i) {
                const size_t sampleIdx = static_cast<size_t>(blk) * chunkFrames + i;
                const float s = 0.4f * static_cast<float>(std::sin(kTwoPi * 1000.0 * sampleIdx / 48000.0));
                audioBuf[i * 2] = s;
                audioBuf[i * 2 + 1] = s;
            }

            APO_CONNECTION_PROPERTY inProp{};
            inProp.pBuffer = reinterpret_cast<UINT_PTR>(audioBuf.data());
            inProp.u32ValidFrameCount = chunkFrames;
            inProp.u32BufferFlags = BUFFER_VALID;
            inProp.u32Signature = APO_CONNECTION_PROPERTY_SIGNATURE;

            APO_CONNECTION_PROPERTY outProp = inProp;
            APO_CONNECTION_PROPERTY* pIn[1] = {&inProp};
            APO_CONNECTION_PROPERTY* pOut[1] = {&outProp};

            apoRt->APOProcess(1, pIn, 1, pOut);
            EXPECT_TRUE(outProp.u32ValidFrameCount == chunkFrames);
            EXPECT_TRUE(outProp.u32BufferFlags == BUFFER_VALID);

            if (blk == 15) {
                double sumL = 0.0, sumR = 0.0;
                for (UINT32 i = 0; i < chunkFrames; ++i) {
                    sumL += audioBuf[i * 2] * audioBuf[i * 2];
                    sumR += audioBuf[i * 2 + 1] * audioBuf[i * 2 + 1];
                }
                lastRmsL = std::sqrt(sumL / chunkFrames);
                lastRmsR = std::sqrt(sumR / chunkFrames);
            }
        }

        // Right channel was attenuated by -6 dB relative to Left channel
        EXPECT_NEAR(lastRmsR / lastRmsL, dbToLinear(-6.0f), 0.05);

        SharedTelemetry tel{};
        EXPECT_TRUE(ctrl.readTelemetry(tel));
        EXPECT_TRUE(tel.sampleRate == 48000);
        EXPECT_TRUE(tel.processedFrames == 16 * 480);
        EXPECT_TRUE(tel.active == 1);

        LPGUID effects = nullptr;
        UINT fxCount = 0;
        EXPECT_TRUE(SUCCEEDED(sysFx->GetEffectsList(&effects, &fxCount, nullptr)));
        EXPECT_TRUE(fxCount == 1 && effects != nullptr);
        CoTaskMemFree(effects);

        EXPECT_TRUE(SUCCEEDED(apoCfg->UnlockForProcess()));

        confirmedFloat->Release();
        proposedType->Release();
        pcmType->Release();
        sysFx->Release();
        apoCfg->Release();
        apoRt->Release();
        apo->Release();

        // Also verify COM aggregation (pUnkOuter != nullptr, used by Windows Audio Engine)
        struct MockOuter final : public IUnknown {
            IUnknown* inner = nullptr;
            ULONG refs = 1;
            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
                if (IsEqualIID(riid, __uuidof(IUnknown))) {
                    *ppv = static_cast<IUnknown*>(this);
                    AddRef();
                    return S_OK;
                }
                return inner ? inner->QueryInterface(riid, ppv) : E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
            ULONG STDMETHODCALLTYPE Release() override { return --refs; }
        } mockOuter;

        IClassFactory* aggFactory = nullptr;
        EXPECT_TRUE(SUCCEEDED(pGetClassObj(undulate::apo::CLSID_UndulateAPO, __uuidof(IClassFactory),
                                           reinterpret_cast<void**>(&aggFactory))));
        EXPECT_TRUE(SUCCEEDED(aggFactory->CreateInstance(&mockOuter, __uuidof(IUnknown),
                                                         reinterpret_cast<void**>(&mockOuter.inner))));
        aggFactory->Release();
        EXPECT_TRUE(mockOuter.inner != nullptr);

        IAudioProcessingObject* aggApo = nullptr;
        EXPECT_TRUE(SUCCEEDED(mockOuter.QueryInterface(__uuidof(IAudioProcessingObject),
                                                       reinterpret_cast<void**>(&aggApo))));
        EXPECT_TRUE(aggApo != nullptr);
        EXPECT_TRUE(mockOuter.refs == 2);
        aggApo->Release();
        EXPECT_TRUE(mockOuter.refs == 1);
        mockOuter.inner->Release();
    }

    EXPECT_TRUE(pCanUnload() == S_OK);
    FreeLibrary(dll);
    CoUninitialize();
}

UNDULATE_TEST(EndpointUtilityAndWasapiEnumeration) {
    EXPECT_TRUE(undulate::service::EndpointRegistryHook::extractEndpointGuid(
                    L"{0.0.0.00000000}.{11223344-5566-7788-99AA-BBCCDDEEFF00}") ==
                L"{11223344-5566-7788-99AA-BBCCDDEEFF00}");

    auto* monitor = new undulate::service::EndpointMonitor(false);
    const auto endpoints = monitor->listActiveEndpoints();
    // Read-only enumeration succeeds cleanly (may be 0+ depending on audio hardware/VM)
    for (const auto& ep : endpoints) {
        EXPECT_FALSE(ep.id.empty());
        EXPECT_FALSE(ep.guid.empty());
    }
    monitor->Release();
}

UNDULATE_TEST(EndpointMonitorStartStopAndConcurrentPollStress) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (int cycle = 0; cycle < 3; ++cycle) {
        auto* monitor = new undulate::service::EndpointMonitor(false, false);
        EXPECT_TRUE(monitor->start());

        std::atomic<bool> stopWorker{false};
        std::thread poller([&]() {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            while (!stopWorker.load(std::memory_order_acquire)) {
                monitor->pollDefaultEndpoint();
                std::wstring id, name;
                float volDb = 0.0f, scalar = 1.0f;
                monitor->currentDefaultDevice(id, name, volDb, scalar);
                Sleep(15);
            }
            CoUninitialize();
        });

        Sleep(70);
        stopWorker.store(true, std::memory_order_release);
        poller.join();
        monitor->stop();
        monitor->Release();
    }
    CoUninitialize();
}

UNDULATE_TEST(SharedMemoryRuntimeVolumeSyncWithoutClobberingConfig) {
    SharedMemoryTransport writer;
    SharedMemoryTransport reader;
    EXPECT_TRUE(writer.openOrCreate(L"Local\\UndulateRuntimeSyncTestMem", true));
    EXPECT_TRUE(reader.openOrCreate(L"Local\\UndulateRuntimeSyncTestMem", false));

    SharedDspConfig cfg{};
    initializeDefaultSharedConfig(cfg);
    cfg.equalLoudnessEnabled = 1;
    cfg.equalLoudnessVolumeDb = -15.0f;
    writer.writeConfig(cfg);

    SharedRuntimeInfo rt{};
    rt.serviceRunning = 1;
    rt.windowsVolumeDb = -32.0f;
    rt.windowsVolumeScalar = 0.25f;
    writer.writeRuntimeInfo(rt);

    uint64_t rtSeq = 0;
    SharedRuntimeInfo outRt{};
    EXPECT_TRUE(reader.readRuntimeInfoIfChanged(rtSeq, outRt));
    EXPECT_FALSE(reader.readRuntimeInfoIfChanged(rtSeq, outRt));
    EXPECT_NEAR(outRt.windowsVolumeDb, -32.0f, 1e-4);

    // Config remains untouched by runtime updates
    SharedDspConfig outCfg{};
    EXPECT_TRUE(reader.readConfig(outCfg));
    EXPECT_NEAR(outCfg.equalLoudnessVolumeDb, -15.0f, 1e-4);
}
