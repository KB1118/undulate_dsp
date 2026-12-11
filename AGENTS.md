# AGENTS.md — Undulate Coding Agent Guide

This document is the authoritative technical reference for working in the Undulate (`win_wavelet`) repository. Every file path, symbol, GUID, registry key, IPC struct, API route, and invariant listed here reflects the current codebase.

---

## 1. Project Overview & High-Level Architecture

Undulate is a system-wide Windows 10/11 (x64) audio equalizer and real-time DSP suite written in C++20 with a React/TypeScript Material 3 Web UI. It runs across four cooperating execution contexts:

```
┌────────────────────────────────────────────────────────────────────────────┐
│ Windows Audio Engine (audiodg.exe — Session 0, LOCAL SERVICE / Audiosrv)   │
│   └─ UndulateAPO.dll (undulate::apo::UndulateApo)                          │
│        • COM in-proc APO (IAudioProcessingObject / RT / Configuration /    │
│          IAudioSystemEffects2)                                             │
│        • Hosts undulate::dsp::DspEngine on real-time audio threads         │
│        • Reads SharedDspConfig + SharedRuntimeInfo via seqlock             │
│        • Writes SharedTelemetry via seqlock                                │
└───────────────────────────────▲───────────────────────▲────────────────────┘
                                │ Shared Memory         │ Shared Memory
                 config (W)     │ (Global\... / Local\) │ runtime (W)
┌───────────────────────────────┴──────────┐  ┌─────────┴────────────────────┐
│ User Session (non-elevated)              │  │ Session 0 (SYSTEM)           │
│ UndulateTray.exe                         │  │ UndulateService.exe          │
│   • TrayApp (Win32 tray icon & menus)    │  │   • EndpointMonitor (MTA COM)│
│   • ProfileManager (config owner, JSON   │  │   • EndpointRegistryHook     │
│     persistence, AutoEqDB, preview)      │  │   • Pipe server:             │
│   • HttpWsServer (127.0.0.1:48123 HTTP   │  │     \\.\pipe\                │
│     REST + RFC 6455 WebSocket /ws)       │  │     UndulateServiceControl   │
│   • Local EndpointMonitor (autoHook=false│  │   • Auto-hooks new render    │
│     publishSharedMemory=false)           │  │     endpoints & syncs volume │
└───────────────────────────────▲──────────┘  └──────────────────────────────┘
                                │ HTTP + WS (127.0.0.1:48123)
┌───────────────────────────────┴────────────────────────────────────────────┐
│ Material 3 Web UI (src/web -> compiled to web/)                            │
│   • React 18 + Vite 5 + TypeScript (served statically or via Vite proxy)   │
└────────────────────────────────────────────────────────────────────────────┘
```

Key architectural boundaries:
1. **`UndulateAPO.dll` (`audiodg.exe`)** never touches disk config, COM endpoints, or HTTP. It only communicates over memory-mapped shared memory (`Global\UndulateDspSharedMemory`, with `Local\UndulateDspSharedMemory` fallback in isolated test scenarios) and optionally logs diagnostic errors to `C:\ProgramData\Undulate\apo.log` (or `%TEMP%\UndulateAPO.log`).
2. **`UndulateService.exe` (Session 0 Windows Service)** runs as `LocalSystem`, monitors WASAPI render endpoints and master volume, auto-hooks newly connected render endpoints into Windows `FxProperties`, creates/populates `Global\UndulateDspSharedMemory` with `SharedRuntimeInfo`, and listens on `\\.\pipe\UndulateServiceControl` so the non-elevated tray can request `PING`, `RESCAN`, `RESTORE`, or `SHUTDOWN`.
3. **`UndulateTray.exe` (User Session)** is a non-elevated `WIN32` subsystem executable that manages per-device profiles in `%APPDATA%\Undulate\`, owns `SharedDspConfig` writes to shared memory, runs an in-process `EndpointMonitor(false, false)` for instant UI/tray responsiveness, hosts `HttpWsServer` on `127.0.0.1:48123`, and cleanly coordinates startup/shutdown with `UndulateService`.
4. **Web UI (`src/web` → `web/`)** is a static SPA served by `HttpWsServer` (or via Vite dev server on port `5173` proxying `/api` and `/ws` to `127.0.0.1:48123`).

---

## 2. Complete Directory & File Map

### Root
- `CMakeLists.txt` — CMake 3.20+ (C++20) build definitions for `undulate_dsp`, `undulate_ipc`, `UndulateAPO`, `UndulateService`, `undulate_tray_core`, `UndulateTray`, `undulate_dsp_tests`, `undulate_apo_tests`, `undulate_tray_tests`.
- `README.md` — Project overview and top-level PowerShell commands.
- `.gitignore` — Excludes `build/`, `out/`, `bin/`, `obj/`, `node_modules/`, `dist/`, `.vite/`, `/web/`, `tests/output/`, `*.wav`, `android_references/`, `squig link example.txt`.
- `squig link example.txt` — Sample 127-band `GraphicEQ:` test fixture (gitignored; used by unit/integration tests when present in repo root).

### `src/dsp/` — Dependency-Free C++20 DSP Core (`undulate_dsp`)
- `src/dsp/include/undulate/dsp/Types.hpp` — Core constants (`kPi`, `kTwoPi`, `kGraphicEqBandCount = 9`, `kAutoEqStandardBandCount = 127`, `kGraphicEqCenterFrequencies`), `dbToLinear`/`linearToDb`, `SmoothedValue`, config structs (`AutoEqConfig`, `GraphicEqConfig`, `EqualLoudnessConfig`, `BassTunerConfig`, `VirtualizerConfig`, `ReverberationConfig`, `InputGainConfig`, `LimiterConfig`, `ChannelBalanceConfig`, `DspConfig`), enums (`GraphicEqPreset`, `BassType`, `ReverbPreset`), `DspTelemetry`.
- `src/dsp/include/undulate/dsp/Fft.hpp` & `src/dsp/src/Fft.cpp` — Iterative radix-2 Cooley-Tukey `Fft` with precomputed bit-reversal & twiddle tables (`forward`, `inverse`, `forwardReal`, `inverseReal`, `nextPowerOfTwo`).
- `src/dsp/include/undulate/dsp/Biquad.hpp` & `src/dsp/src/Biquad.cpp` — `BiquadCoefficients` (`peaking`, `lowShelf`, `highShelf`, `lowPassButterworth`, `highPassButterworth`, `magnitudeResponseDb`, `frequencyResponse`) and double-precision Direct Form II Transposed `BiquadFilter`.
- `src/dsp/include/undulate/dsp/GraphicEqParser.hpp` & `src/dsp/src/GraphicEqParser.cpp` — Parses `GraphicEQ: freq gain; ...` exports (BOM-tolerant, `std::clamp(gain, -40.0, 40.0)`, optional strict 127-band check via `standardFrequencies()`, mean-centering normalization clamped to `[-24, +24]` dB, log-frequency `evaluateInterpolatedDb`).
- `src/dsp/include/undulate/dsp/AutoEqConvolver.hpp` & `src/dsp/src/AutoEqConvolver.cpp` — Cepstral minimum-phase FIR generator + uniform partitioned overlap-add FFT `AutoEqConvolver`.
- `src/dsp/include/undulate/dsp/GraphicEqualizer.hpp` & `src/dsp/src/GraphicEqualizer.cpp` — 9-band octave `GraphicEqualizer` (`Q = sqrt(2)`), 13 `GraphicEqPreset` curves, `magnitudeResponseDb`, `maxPositiveGainDb`.
- `src/dsp/include/undulate/dsp/EqualLoudness.hpp` & `src/dsp/src/EqualLoudness.cpp` — ISO 226:2003 `EqualLoudness` table (29 points, 20 Hz–12.5 kHz), 5-band biquad approximation + peak-normalized negative trim.
- `src/dsp/include/undulate/dsp/BassTuner.hpp` & `src/dsp/src/BassTuner.cpp` — 4th-order Linkwitz-Riley crossover (`20..200 Hz`) with `Natural`, `TransientCompressor`, and `SustainCompressor` modes + post-gain (`-15..+15 dB`).
- `src/dsp/include/undulate/dsp/Virtualizer.hpp` & `src/dsp/src/Virtualizer.cpp` — Mid/Side stereo widener + 320 Hz high-passed ~0.28 ms Haas crossfeed delay.
- `src/dsp/include/undulate/dsp/Reverberation.hpp` & `src/dsp/src/Reverberation.cpp` — Stereo Freeverb-style 8-comb + 4-allpass `Reverberation` with 6 presets (`SmallRoom`, `MediumRoom`, `LargeRoom`, `MediumHall`, `LargeHall`, `Plate`).
- `src/dsp/include/undulate/dsp/Limiter.hpp` & `src/dsp/src/Limiter.cpp` — Stereo-linked peak `Limiter` (attack, release, ratio, threshold, post-gain, gain-reduction reporting).
- `src/dsp/include/undulate/dsp/GainControls.hpp` & `src/dsp/src/GainControls.cpp` — `InputGain` (auto headroom or `-30..0 dB` manual) and `ChannelBalance` (`-24..0 dB` per L/R).
- `src/dsp/include/undulate/dsp/DspEngine.hpp` & `src/dsp/src/DspEngine.cpp` — Top-level `DspEngine` orchestrating prepare/reset/config/volume updates, auto-attenuation computation, chunked processing, and mono/stereo/multichannel interleaved routing.

### `src/ipc/` — Shared Memory IPC (`undulate_ipc`)
- `src/ipc/include/undulate/ipc/SharedDspState.hpp` — Shared constants (`kSharedMemoryMagic`, `kSharedMemoryVersion = 2`, `kMaxSharedCurvePoints = 256`, `kMaxEndpointStrLen = 128`, `kMaxEndpointGuidLen = 64`, `kMaxSharedEndpoints = 16`, `kUndulateApoClsidStrA/W`, `kDefaultSharedMemoryNameW`, `kLocalFallbackSharedMemoryNameW`, `kServiceControlPipeNameW`), `#pragma pack(push, 8)` POD structs (`SharedCurvePoint`, `SharedDspConfig`, `SharedEndpointConfigSlot`, `SharedConfigTable`, `SharedRuntimeInfo`, `SharedTelemetry`, `SharedDspMemory`), `extractNormalizedEndpointGuid`, `initializeDefaultSharedConfig`, `fromDspConfig`, `toDspConfig`.
- `src/ipc/include/undulate/ipc/SharedMemoryTransport.hpp` & `src/ipc/src/SharedMemoryTransport.cpp` — Cross-process `CreateFileMappingW`/`OpenFileMappingW` wrapper with custom SDDL + `NT SERVICE\Audiosrv` DACL and seqlock read/write primitives (`writeConfigTable`, `readConfigForEndpoint`, etc.).

### `src/apo/` — Windows Audio Processing Object (`UndulateAPO.dll`)
- `src/apo/include/undulate/apo/AudioMediaTypeImpl.hpp` — Pure C++20 `IAudioMediaType` COM implementation (avoids ATL / `audiomediatypecrt.lib`).
- `src/apo/include/undulate/apo/UndulateApo.hpp` & `src/apo/src/UndulateApo.cpp` — `CLSID_UndulateAPO`, `GUID_UndulateEqualizerEffect`, and `UndulateApo` implementing COM aggregation (`InnerUnknown`), `IAudioProcessingObject`, `IAudioProcessingObjectRT`, `IAudioProcessingObjectConfiguration`, and `IAudioSystemEffects2`.
- `src/apo/src/DllMain.cpp` — `UndulateClassFactory`, `DllMain`, `DllCanUnloadNow`, `DllGetClassObject`, `DllRegisterServer`, `DllUnregisterServer`.
- `src/apo/src/UndulateAPO.def` — Module export definitions (`PRIVATE` exports for the 4 COM DLL entry points).

### `src/service/` — Endpoint Monitoring & Windows Service (`UndulateService.exe`)
- `src/service/include/undulate/service/EndpointMonitor.hpp` & `src/service/src/EndpointMonitor.cpp` — `EndpointMonitor` (`IMMNotificationClient`, `IAudioEndpointVolumeCallback`), `AudioEndpointInfo`, default-endpoint resolution, `IPolicyConfig::SetDefaultEndpoint`, and `SharedRuntimeInfo` publishing.
- `src/service/include/undulate/service/EndpointRegistryHook.hpp` & `src/service/src/EndpointRegistryHook.cpp` — `EndpointRegistryHook` managing `FxProperties` backup/attach/restore, `DisableProtectedAudioDG`, registry ACL takeover (`grantFxKeyWriteAccess`), and `Audiosrv` restart.
- `src/service/src/main.cpp` — Windows Service (`--service`), interactive console (`--console`), CLI utilities (`--list-endpoints`, `--hook-all`, `--restore-all`, `--install-service`, `--uninstall-service`), and named pipe control server.
- `src/service/UndulateService.rc` — Embeds `../../assets/undulate.ico`.

### `src/tray/` — System Tray Resident App & Backend (`undulate_tray_core`, `UndulateTray.exe`)
- `src/tray/include/undulate/tray/Json.hpp` & `src/tray/src/Json.cpp` — Minimal dependency-free JSON parser/serializer (`undulate::tray::json::Value`).
- `src/tray/include/undulate/tray/AutoEqDatabase.hpp` & `src/tray/src/AutoEqDatabase.cpp` — Loads `assets/autoeq_index.tsv` + `assets/autoeq_bundled.tsv`, tokenized scoring search, WinHTTP remote fetch + FNV-1a `.txt` disk caching.
- `src/tray/include/undulate/tray/ProfileManager.hpp` & `src/tray/src/ProfileManager.cpp` — Thread-safe persistence under `%APPDATA%\Undulate\`, JSON ↔ `DspConfig` serialization, per-device switching, `previewEngine_` curve generation, and `SharedDspConfig` sync.
- `src/tray/include/undulate/tray/HttpWsServer.hpp` & `src/tray/src/HttpWsServer.cpp` — Winsock2 HTTP/1.1 + RFC 6455 WebSocket (`BCrypt` SHA-1) server on `127.0.0.1`, REST endpoints, static file serving, and clean socket teardown.
- `src/tray/include/undulate/tray/TrayApp.hpp` & `src/tray/src/TrayApp.cpp` — Message-only Win32 window (`HWND_MESSAGE`), dynamically rendered GDI wave tray icons, hover submenus, `monitorThreadMain` background polling, and service lifecycle coordination.
- `src/tray/src/main.cpp` — `wWinMain` entry point, `Local\UndulateTraySingleInstance` mutex, `--headless` mode, and directory resolution.
- `src/tray/UndulateTray.rc` — Embeds `../../assets/undulate.ico`.

### `src/web/` & `web/` — Material 3 Web UI
- `src/web/package.json`, `src/web/tsconfig.json`, `src/web/vite.config.ts`, `src/web/index.html` — React 18 + Vite 5 + TS 5.6 project configured to build directly into `../../web` (`web/`).
- `src/web/src/main.tsx`, `src/web/src/App.tsx`, `src/web/src/api.ts`, `src/web/src/types.ts`, `src/web/src/styles.css` — App shell, REST client, WebSocket live updates, Material 3 dark/light theme tokens.
- `src/web/src/components/Controls.tsx` — `M3Switch`, `M3Slider`.
- `src/web/src/components/FrequencyGraph.tsx` — `FrequencyGraph` SVG response plotter.
- `src/web/src/components/Icons.tsx` — Inline SVG icons.
- `src/web/src/components/Modals.tsx` — `HeadphoneModelModal`, `GeqPresetsModal`, `SettingsModal`, `HelpModal`.
- `src/web/src/components/ModuleViews.tsx` — `ModuleDetailView` for all 9 DSP modules.
- `web/` — Built Vite output (`web/index.html`, `web/assets/index-*.js`, `web/assets/index-*.css`).

### `src/installer/` & `installer/` — Packaging & Setup
- `src/installer/main.cpp`, `src/installer/resource.h`, `src/installer/UndulateSetup.rc`, `src/installer/UndulateSetup.manifest` — Native Win32 GUI single-file installer (`UndulateSetup-x64.exe`, `requireAdministrator`, PerMonitorV2 DPI-aware) embedding `undulate_payload.zip` as `RT_RCDATA` (`IDR_PAYLOAD_ZIP`) and extracting via `C:\Windows\System32\tar.exe`.
- `installer/UndulateSetup.iss` — Optional Inno Setup script targeting `dist\UndulateSetup-x64.exe`.

### `assets/`, `scripts/`, `tools/`, `tests/`
- `assets/autoeq_index.tsv` — 6,290-entry tab-separated AutoEq model index (`name\tsource\trelativeUrl`).
- `assets/autoeq_bundled.tsv` — 18 bundled offline profiles (`name\tsource\trelativeUrl\tGraphicEQ:...`).
- `assets/undulate-logo.png`, `assets/undulate.ico` — Application logo and Win32 icon.
- `tools/device_probe.cpp` — Standalone Windows audio endpoint detection diagnostic CLI (`build\tools\device_probe.exe`, supports `--once`).
- `scripts/build_and_test.ps1` — Builds all C++ targets via MSVC `cl.exe`/`rc.exe`, builds `src/web`, runs all 3 test executables, and runs `UndulateService.exe --list-endpoints`.
- `scripts/build_dist.ps1` — Calls `build_and_test.ps1`, stages `dist\Undulate\`, and compiles `dist\UndulateSetup-x64.exe`.
- `scripts/install_undulate.ps1`, `scripts/uninstall_undulate.ps1`, `scripts/verify_system.ps1` — Elevated PowerShell system install, uninstall/restore, and diagnostic verification scripts.
- `tests/dsp/` — `TestFramework.hpp`, `TestMain.cpp`, `WavIo.hpp`, `TestParser.cpp`, `TestFftAndBiquad.cpp`, `TestAutoEqAndGeq.cpp`, `TestEffectsAndGain.cpp`, `TestDspEngine.cpp`.
- `tests/apo/TestApoAndIpc.cpp` — APO COM, aggregation, format negotiation, IPC, and endpoint enumeration/polling tests.
- `tests/tray/TestTrayBackend.cpp` — JSON, `AutoEqDatabase`, `ProfileManager`, and `HttpWsServer` tests.

---

## 3. Build, Test, and Packaging Commands

### Primary Automated Build + Test (Recommended)
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_and_test.ps1
```
Builds into `build\dsp\`, `build\apo\`, `build\service\`, `build\tray\`, `build\tests\`, builds `src\web` into `web\`, then executes:
1. `build\dsp\undulate_dsp_tests.exe`
2. `build\tests\undulate_apo_tests.exe`
3. `build\tests\undulate_tray_tests.exe`
4. `build\service\UndulateService.exe --list-endpoints`

### Full Distribution & Single-File Installer Packaging
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_dist.ps1
```
Runs `build_and_test.ps1`, populates `dist\Undulate\` (binaries, `assets/`, `web/`, `scripts/`, `Install-Undulate.cmd`, `Uninstall-Undulate.cmd`), zips it to `build\installer\undulate_payload.zip`, and compiles `dist\UndulateSetup-x64.exe`.

### CMake Build (Alternative)
```powershell
cmake -S . -B build-cmake -A x64
cmake --build build-cmake --config Release
ctest --test-dir build-cmake -C Release --output-on-failure
```
Note: `CMakeLists.txt` builds `undulate_dsp`, `undulate_ipc`, `UndulateAPO`, `UndulateService`, `undulate_tray_core`, `UndulateTray`, and the 3 test targets, but does **not** invoke `npm run build` for `src/web` or build `UndulateSetup-x64.exe`. Run `undulate_apo_tests` and `undulate_tray_tests` with the **repository root** as the working directory (they read `"squig link example.txt"`, `"build\\apo\\UndulateAPO.dll"`, `"assets"`, and `"web"` via relative paths; in a CMake build, `"build\\apo\\UndulateAPO.dll"` in `TestApoAndIpc.cpp` expects the DLL at that relative path!).

### Web UI npm Scripts (`src/web/`)
```powershell
cd src\web
npm install
npm run typecheck   # tsc --noEmit
npm run build       # tsc --noEmit && vite build -> outputs to ../../web
npm run dev         # Vite dev server on :5173 proxying /api and /ws -> 127.0.0.1:48123
```

### Install / Verify / Uninstall Commands (Run Elevated when Installing/Uninstalling)
```powershell
# GUI installer (elevates via manifest):
.\dist\UndulateSetup-x64.exe
# Silent/scripted install:
powershell -ExecutionPolicy Bypass -File scripts/install_undulate.ps1
# Diagnostic check (non-elevated OK):
powershell -ExecutionPolicy Bypass -File scripts/verify_system.ps1
# Uninstall and restore original Windows FxProperties:
powershell -ExecutionPolicy Bypass -File scripts/uninstall_undulate.ps1
```

### Windows MSVC / RC / PowerShell Gotchas
- **Hardcoded `vcvars64.bat` path**: `scripts/build_and_test.ps1` and `scripts/build_dist.ps1` expect VS 2022 Community at `C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat`.
- **Static CRT (`/MT`) is mandatory**: Both `CMakeLists.txt` (`MultiThreaded$<$<CONFIG:Debug>:Debug>`) and `build_and_test.ps1` (`/MT`) link the static CRT so `UndulateAPO.dll` loads inside `audiodg.exe` and `UndulateService.exe` runs in Session 0 without external VC++ redistributable DLL dependencies.
- **Required compile flags**: `/std:c++20 /EHsc /W4 /WX- /D_UNICODE /DUNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN`.
- **Header include order**: In `HttpWsServer.cpp` and `TestTrayBackend.cpp`, `<winsock2.h>` and `<ws2tcpip.h>` **must** be included before `<windows.h>` to avoid `winsock.h` redefinition errors.
- **DLL exports**: `UndulateAPO.dll` requires `/DEF:"src\apo\src\UndulateAPO.def"` so the 4 COM exports (`DllCanUnloadNow`, `DllGetClassObject`, `DllRegisterServer`, `DllUnregisterServer`) have undecorated `PRIVATE` linkage.
- **Resource (`rc.exe`) relative paths**:
  - `src/service/UndulateService.rc` and `src/tray/UndulateTray.rc` reference `../../assets/undulate.ico` relative to the `.rc` directory.
  - `src/installer/UndulateSetup.rc` references `undulate.ico`, `UndulateSetup.manifest`, and `undulate_payload.zip` in the **same directory** as the `.rc` file—that is why `build_dist.ps1` copies all three into `build\installer\` before invoking `rc.exe`.
- **Tray & Installer subsystem**: `UndulateTray.exe` (`wWinMain`) links `/SUBSYSTEM:WINDOWS` (via `WIN32` in CMake or explicit `/SUBSYSTEM:WINDOWS` in `build_and_test.ps1`); `UndulateSetup-x64.exe` sets `#pragma comment(linker, "/SUBSYSTEM:WINDOWS")` in `src/installer/main.cpp`.
- **Windows PowerShell 5.1 syntax**: Do not use `&&` or `||` in PowerShell 5.1 command lines; use `;` and check `$LASTEXITCODE`.
- **Installer extraction relies on inbox `tar.exe`**: `src/installer/main.cpp` extracts `undulate_payload.zip` using `C:\Windows\System32\tar.exe -xf ... -C ...` and creates `C:\Program Files\Undulate\UndulateSetup.exe` as a copy of itself for Apps & Features `--uninstall`.
- **Executable permissions**: `install_undulate.ps1`, `UndulateSetup.iss`, and `src/installer/main.cpp` grant `RX` on `C:\Program Files\Undulate` to `*S-1-5-19` (`LOCAL SERVICE`), `BUILTIN\Users`, and `*S-1-15-2-1` (`ALL APPLICATION PACKAGES`), and `M` (modify) on `C:\ProgramData\Undulate` to `*S-1-5-19`, `NT SERVICE\Audiosrv`, and `BUILTIN\Users`.

---

## 4. Real-Time DSP Pipeline Invariants

### Signal Chain Order (`DspEngine::process`)
`DspEngine::process(float* left, float* right, size_t numFrames)` processes in chunks of at most `maxBlockSize_` using pre-allocated `dryLeft_`, `dryRight_`, `workLeft_`, `workRight_` buffers in the following exact order:
1. **`InputGain`** (`inputGain_`) — Applies automatic headroom attenuation (`computeRequiredAutoAttenuationDb()`, clamped `[-30, 0]` dB) or manual pre-attenuation (`[-30, 0]` dB), smoothed over 15 ms.
2. **`AutoEqConvolver`** (`autoEq_`) — Minimum-phase partitioned FFT convolution of the active `AutoEqConfig::curve` scaled by `strength` (`0..1`).
3. **`GraphicEqualizer`** (`graphicEq_`) — 9-band octave peaking biquads (`63, 125, 250, 500, 1k, 2k, 4k, 8k, 16k` Hz, `Q = 1.414213562373095`, gain clamped `[-12, +12]` dB, 12 ms wet/dry mix).
4. **`EqualLoudness`** (`equalLoudness_`) — 5-band ISO 226:2003 biquad contour (`95 Hz` low shelf, `320 Hz`, `1350 Hz`, `3600 Hz` peaking, `10500 Hz` high shelf) + peak-normalized negative `trimGain_` (`<= 0 dB` max gain) + 20 ms `wetMix_`.
5. **`BassTuner`** (`bassTuner_`) — 4th-order Linkwitz-Riley crossover (`20..200 Hz`, two cascaded 2nd-order Butterworth LP/HP filters summed directly since LR4 `LP4 + HP4` has flat unit magnitude across all frequencies). Modes: `Natural`, `TransientCompressor` (reduces fast envelope excess over slow envelope), `SustainCompressor` (compresses sustained low-end rumble when not transient), plus smoothed `postGainDb` (`[-15, +15]` dB).
6. **`Virtualizer`** (`virtualizer_`) — Mid/Side width expansion (`width = 1 + 0.75 * s`, loudness compensation `1 / (1 + 0.15 * s)`) minus 320 Hz high-passed cross-channel ~0.28 ms Haas delay (`0.14 * s`).
7. **`Reverberation`** (`reverberation_`) — 8 parallel damped comb filters + 4 series allpass filters per channel scaled to `sampleRate_`, with 6 room presets (`SmallRoom`, `MediumRoom`, `LargeRoom`, `MediumHall`, `LargeHall`, `Plate`).
8. **`Limiter`** (`limiter_`) — Stereo-linked peak envelope follower (`attackMs` `[0.1, 50]`, `releaseMs` `[5, 500]`, `ratio` `[1, 20]`, `thresholdDb` `[-30, 0]`, `postGainDb` `[-12, +12]`). Updates `lastGainReductionDb_`.
9. **`ChannelBalance`** (`channelBalance_`) — Independent L/R smoothed gain (`[-24, 0]` dB).
10. **Master Wet/Dry Crossfade** (`masterMix_`, 15 ms ramp) — Blends `dryLeft_`/`dryRight_` with processed output so toggling master bypass is click-free. When `!config_.masterEnabled && !masterMix_.isSmoothing()`, processing is short-circuited cleanly.

### Multichannel Interleaved Routing (`DspEngine::processInterleaved`)
- `numChannels == 1`: duplicates mono sample to L/R `workLeft_`/`workRight_`, runs `process()`, writes `0.5f * (L + R)` back.
- `numChannels >= 2`: extracts channels `0` and `1` into `workLeft_`/`workRight_`, runs `process()`, writes back to channels `0` and `1` (leaving surround/LFE channels untouched).

### Allocation-Free Real-Time Constraints
- All heap allocations (scratch vectors, FFT twiddles, FDL slots, delay lines, comb/allpass buffers) occur in `prepare(sampleRate, maxBlockSize)`.
- `setConfig`, `updateEqualLoudnessVolume`, `process`, and `processInterleaved` must **never** allocate on the audio thread during steady-state operation:
  - Note: `UndulateApo::UndulateApo` pre-reserves `stagingConfig_.autoEq.curve.reserve(undulate::ipc::kMaxSharedCurvePoints)` (256), and `AutoEqConvolver::prepare` reserves `config_.curve.reserve(256)` so `toDspConfig` and `config_.curve.assign(...)` never reallocate when `autoEqPointCount <= 256`.
  - Keep `config_.bufferSize` rounded to a power of two in `[256, 4096]`; `DspEngine::setConfig` only re-calls `autoEq_.prepare(...)` when `bufferSize` actually changes.

### `AutoEqConvolver` Caching & Tail Draining
- **Caching**: `AutoEqConvolver::setConfig` checks `(enabled, strength within 1e-6f, exact curve equality)` and returns immediately without rebuilding the cepstral minimum-phase impulse response if unchanged.
- **Latency**: `AutoEqConvolver::latencySamples()` returns `partitionSize_` when active (`0` when inactive), reported via `UndulateApo::GetLatency` in `HNSTIME` (`100 ns` units).
- **Silent-buffer tail draining (`UndulateApo::APOProcess`)**: When `inConn->u32BufferFlags == BUFFER_SILENT`, `UndulateApo` does **not** blindly zero/bypass if `reverbNeedsTail` (`masterEnabled && reverberation.enabled`), `engine_.isMasterSmoothing()`, or `silentTailFramesRemaining_ > 0` (set to `4 * autoEq.latencySamples()` on valid audio). Instead, it zeroes the buffer and runs `engine_.processInterleaved(...)` so convolution & reverb tails drain cleanly without clicks or truncation.

### `EqualLoudness` Lightweight Volume Updates
- Changing Windows master volume must **not** trigger a full `DspEngine::setConfig` or `AutoEqConvolver::rebuildImpulseResponse()`.
- Instead, `UndulateApo::syncSharedConfigAndVolume()` calls `engine_.updateEqualLoudnessVolume(mappedDb)` when only `SharedRuntimeInfo` changed (`serviceRunning != 0` and `abs(delta) > 0.05f`). That updates only `equalLoudness_` biquads/trim and (if `inputGain.enabled && inputGain.automatic`) `inputGain_`.

---

## 5. IPC & Shared Memory Contract

Defined in `src/ipc/include/undulate/ipc/SharedDspState.hpp` and `SharedMemoryTransport.cpp`.

### Mapping Names & Permissions
- **Primary mapping**: `Global\UndulateDspSharedMemoryV2` (`kDefaultSharedMemoryNameW`).
- **Fallback mapping**: `Local\UndulateDspSharedMemoryV2` (`kLocalFallbackSharedMemoryNameW`), tried when `mappingName == nullptr` and `Global\` creation/mapping fails (e.g., if `Global\` cannot be created in an unprivileged environment before the service creates it).
- **DACL (`createSharedMappingWithDacl`)**: SDDL `D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;AU)(A;;GA;;;WD)(A;;GA;;;AC)` plus explicit `GENERIC_ALL` ACE for `NT SERVICE\Audiosrv` via `LookupAccountNameW` + `SetEntriesInAclW`. This allows `LocalSystem` (`UndulateService`), `LOCAL SERVICE`/`Audiosrv` (`audiodg.exe`), `Authenticated Users` (`UndulateTray`), `Everyone`, and `ALL APPLICATION PACKAGES` to share the mapping across Session 0 and user sessions.
- **Tray self-healing**: When `UndulateTray` starts before `UndulateService` creates the `Global\` mapping, `ProfileManager` may initially land on `Local\`. Both `TrayApp::createAndRun` and `TrayApp::syncDeviceAndVolume` call `profiles_.ensureGlobalSharedMemorySynced()` to upgrade to `Global\UndulateDspSharedMemoryV2` once available and re-push active config.

### Layout & Single-Writer Seqlock Rules (`#pragma pack(push, 8)`)
`SharedDspMemory` has `magic = 0x554E44554C415445ULL` (`"UNDULATE"`), `version = 2`, `structSize = sizeof(SharedDspMemory)`, and **three independent seqlock-protected regions** (odd sequence = writer active, even = consistent snapshot committed; readers retry up to 8 times):

| Region | Sequence Field | Struct | Single Designated Writer | Readers |
|---|---|---|---|---|
| **Config** | `configSeq` | `SharedConfigTable` (`fallbackConfig`, `slotCount`, `slots[16]` keyed by normalized `endpointGuid[64]`) | **`ProfileManager`** (`UndulateTray.exe`) | `UndulateApo` (`readConfigForEndpoint`) |
| **Runtime** | `runtimeSeq` | `SharedRuntimeInfo` (`activeEndpointId[128]`, `activeEndpointName[128]`, `windowsVolumeDb`, `windowsVolumeScalar`, `attachedEndpointCount`, `serviceRunning`) | **`EndpointMonitor`** when `publishSharedMemory == true` (`UndulateService.exe`) | `UndulateApo` (`readRuntimeInfoIfChanged`), `ProfileManager` fallback |
| **Telemetry** | `telemetrySeq` | `SharedTelemetry` (`inputPeakDb`, `outputPeakDb`, `limiterGainReductionDb`, `computedAutoInputGainDb`, `sampleRate`, `bufferSize`, `processedFrames`, `lastAudioTickMs`, `activeEndpointGuid[64]`, `active`) | **`UndulateApo`** (`audiodg.exe`) | `ProfileManager` (`buildStateJson`, `readTelemetry`) |

**Invariant**: Never have two components write to the same seqlock region. In particular, `EndpointMonitor` inside `UndulateTray.exe` is constructed with `EndpointMonitor(false, false)` so it **never** writes `runtimeSeq`, and `EndpointMonitor` **never** writes `configSeq`. Also, idle `UndulateApo` instances only write `SharedTelemetry` when processing valid audio or when matching the active runtime/non-stale stream.

### `bypassSharedMemoryForExit()` Semantics
- Called by `TrayApp` on `kCmdExit` before shutting down the tray and `UndulateService`.
- Writes `SharedConfigTable` with `masterEnabled = 0` on `fallbackConfig` and every valid slot directly to shared memory **without** modifying `deviceStates_` in memory or `devices.json` on disk.
- Result: `UndulateAPO` inside `audiodg.exe` immediately crossfades to clean dry audio (`masterEnabled == 0`), while the user's saved `masterEnabled` preference and per-device settings are preserved for the next launch.

---

## 6. Windows APO, COM, & Endpoint Monitoring Rules

### CLSID & Effect GUIDs
- `CLSID_UndulateAPO`: `{9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}` (`kUndulateApoClsidStrA/W`).
- `GUID_UndulateEqualizerEffect`: `{FC1CFC9B-B9D6-4CFA-B5E0-4BB2166878B2}` (returned by `UndulateApo::GetEffectsList` when `masterEnabled` is true; returns `0` effects when bypassed).
- Registered by `DllRegisterServer` under:
  - `HKLM\SOFTWARE\Classes\CLSID\{9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}` (`InprocServer32`, `ThreadingModel = "Both"`)
  - `HKLM\SOFTWARE\Classes\AudioEngine\AudioProcessingObjects\{9C4B7E2A-8F31-4D62-B9E4-7A1C3F5D2048}` (`Flags = APO_FLAG_INPLACE | APO_FLAG_SAMPLESPERFRAME_MUST_MATCH | APO_FLAG_FRAMESPERSECOND_MUST_MATCH | APO_FLAG_BITSPERSAMPLE_MUST_MATCH`, `MaxInstances = 64`, `NumAPOInterfaces = 4` for `IAudioProcessingObject`, `IAudioProcessingObjectRT`, `IAudioProcessingObjectConfiguration`, `IAudioSystemEffects2`).

### COM Aggregation & Format Negotiation
- Windows Audio Engine instantiates APOs via COM aggregation (`CreateInstance(pUnkOuter, IID_IUnknown, ...)`). `UndulateApo` uses an `InnerUnknown` pattern: `nonDelegatingQueryInterface` returns `&innerUnknown_` for `IID_IUnknown` without delegating, while `QueryInterface`/`AddRef`/`Release` delegate to `pUnkOuter_`.
- Only 32-bit IEEE float (`KSDATAFORMAT_SUBTYPE_IEEE_FLOAT`, `1..8` channels, `8000..384000 Hz`) is accepted (`S_OK`). Other uncompressed formats (e.g., PCM16) return `S_FALSE` with a proposed IEEE float `AudioMediaTypeImpl` matching the opposite format's channel count, sample rate, and channel mask.
- `Initialize()` validates `APOInitBaseStruct::clsid == CLSID_UndulateAPO` (when `pbyData != nullptr`), extracts the endpoint GUID (`endpointGuid_`) from `APOInitSystemEffects::pAPOEndpointProperties` (`PKEY_AudioEndpoint_GUID`) or `pDeviceCollection` so each APO instance selects its own endpoint's config slot from `SharedConfigTable`, returns `APOERR_ALREADY_INITIALIZED` on repeat calls, and returns `APOERR_INVALID_APO_CLSID` on mismatch.

### Endpoint Monitoring Threading & Lock Rules (`EndpointMonitor`)
- **MTA COM**: `EndpointMonitor::start()` initializes `COINIT_MULTITHREADED`. Worker threads calling `EndpointMonitor` methods must also be COM-initialized (e.g., `HttpWsServer::handleClient` and `TrayApp::monitorThreadMain` call `CoInitializeEx(nullptr, COINIT_MULTITHREADED)`).
- **Never hold `mutex_` or `bindMutex_` across COM calls that can block or re-enter**:
  - In `bindDefaultEndpoint()`, `pollDefaultEndpoint()`, `recreateEnumerator()`, `listActiveEndpoints()`, `unbindVolumeCallback()`, and `OnNotify()`, `EndpointMonitor` copies/AddRefs COM interface pointers under `mutex_`, releases `mutex_`, executes COM calls (`GetDefaultAudioEndpoint`, `Activate`, `GetMasterVolumeLevel`, `RegisterControlChangeNotify`, `Release`), and re-acquires `mutex_` only to swap pointers/fields.
  - `bindMutex_` serializes lifecycle transitions (`stop()`, `recreateEnumerator()`, `bindDefaultEndpoint()`).
- **Live-playback, jack-aware, and `eMultimedia`-first endpoint resolution**: `resolveSelectedRenderDevice` inspects all `DEVICE_STATE_ACTIVE` render endpoints via `IAudioMeterInformation::GetPeakValue()` and `IDeviceTopology` (`IKsJackDescription` / `IConnector::IsConnected`), preferring a single actively playing endpoint (`peak > 0.0005f` with `jack != 0`), then Windows `eMultimedia` default (`jack != 0`), then `eConsole` default (`jack != 0`), then `eMultimedia` fallback.
- **Audiosrv disconnect recovery**: `pollDefaultEndpoint()` checks `isComDisconnectedError(hr)` (`RPC_E_DISCONNECTED`, `RPC_S_SERVER_UNAVAILABLE`, `RPC_S_CALL_FAILED`, `AUDCLNT_E_SERVICE_NOT_RUNNING`) and calls `recreateEnumerator()` + `bindDefaultEndpoint()` when `Audiosrv` restarts.
- **Deferred registry hooking & `Audiosrv` restart**: `OnDeviceStateChanged` / `OnDeviceAdded` must **never** restart `Audiosrv` inside the WASAPI COM callback! Instead, they set `rescanNeeded_.store(true)`, and the `UndulateService` worker loop (`main.cpp`) consumes `consumeRescanNeeded()` and calls `rescanAndHookIfNeeded()` outside any COM callback.

### Registry Hooking (`EndpointRegistryHook`)
- Target key: `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render\{GUID}\FxProperties`.
- Hooks both `DeviceState == 1` (active) and `DeviceState == 8` (unplugged/paired, e.g., Bluetooth / 3.5 mm jacks).
- Uses `CompositeFX_EndpointEffectClsid` (`{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},15`, `REG_MULTI_SZ`) cleanly—if an existing single `EndpointEffectClsid` (`,7`) is present, it is promoted into `,15` and `,7` is deleted. Also sets `,0` (`FxAssociation` if empty), `{d3993a3f-99c2-4402-b5ec-a92a0367664b},7` (`{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}`), `,30` (BT=1), `,31` (USB=1), `{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5` (`Disable_SysFx=0`), and `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Audio\DisableProtectedAudioDG = 1`.
- **One-time backup**: Original values and `had_*` presence markers are saved under `HKLM\SOFTWARE\Undulate\Backups\{GUID}` (and `_GlobalAudio` for `DisableProtectedAudioDG`) **only when the backup subkey is newly created** (`REG_CREATED_NEW_KEY`), preventing repeat hooks from overwriting original Windows values.
- **ACL takeover**: If `FxProperties` denies `KEY_SET_VALUE`, `grantFxKeyWriteAccess` enables `SE_TAKE_OWNERSHIP_NAME` / `SE_RESTORE_NAME` / `SE_BACKUP_NAME`, grants Administrators ownership if needed, and adds `KEY_READ | KEY_SET_VALUE` for `LOCAL SYSTEM` and `BUILTIN\Administrators`.

### Service Control Pipe & SCM Configuration
- **Named Pipe**: `\\.\pipe\UndulateServiceControl` (`kServiceControlPipeNameW`), duplex message-mode, overlapped I/O, SDDL `D:(A;;GA;;;SY)(A;;GA;;;AU)` (accessible to non-elevated user processes).
- **Commands** (newline-terminated):
  - `PING` → `OK\n`
  - `RESCAN` → runs `rescanAndHookIfNeeded()`, replies `OK MODIFIED\n` or `OK UNCHANGED\n`
  - `RESTORE` → runs `restoreAllBackups`, restarts `Audiosrv` if modified, replies `OK RESTORED\n` or `ERR RESTORE\n`
  - `SHUTDOWN` → replies `OK SHUTDOWN\n`, sets `SERVICE_STOP_PENDING`, signals `g_stopEvent` so the service stops cleanly without requiring UAC from `UndulateTray`.
- **SCM Dependencies & ACLs (`installWindowsService` in `src/service/src/main.cpp`)**:
  - Depends **only** on `AudioEndpointBuilder` (NOT `Audiosrv`), so restarting `Audiosrv` when hooking a newly attached device never terminates `UndulateService`.
  - Grants `Authenticated Users` `SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG | SERVICE_INTERROGATE | SERVICE_START | SERVICE_STOP` on `UndulateService` so non-elevated `UndulateTray` can start/stop it without UAC prompts.

---

## 7. Tray, ProfileManager, HTTP/WS Server & Web UI Details

### Persistence Under `%APPDATA%\Undulate\`
Resolved via `FOLDERID_RoamingAppData` + `\Undulate` in `src/tray/src/main.cpp` (falls back to `<exeDir>\data` if `SHGetKnownFolderPath` fails):
- `settings.json` — `AppSettings`: `launchAtStartup` (`true`), `themeMode` (`"dark"` | `"light"`), `openMode` (`"browser"` | `"app_window"`), `port` (`48123`), `autoSwitchPerDevice` (`true`), `bufferSize` (`1024`, clamped `[512, 4096]` power-of-two).
- `devices.json` — Map of `deviceId` → `{ deviceName, activeEqProfileId, config }`.
- `profiles/<safeId>.json` — Imported and selected AutoEq profiles (`{ id, name, source, graphicEqText }`).
- `geq_presets.json` — Array of custom 9-band GEQ presets (`{ name, bandsDb[9] }`).
- `autoeq_cache/<fnv1a64>.txt` — Cached `GraphicEQ.txt` downloads from `https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/<relativeUrl>/<urlEncoded(name + " GraphicEQ.txt")>`.

### AutoEq Database Resolution Order (`AutoEqDatabase::resolveCurve`)
1. **Bundled offline curves** (`assets/autoeq_bundled.tsv`, 18 models).
2. **Local disk cache** (`%APPDATA%\Undulate\autoeq_cache\<fnv1a64>.txt`).
3. **Remote HTTPS fetch via WinHTTP** (`raw.githubusercontent.com`), parsed via `GraphicEqParser::parse` and written to cache on success.

### HTTP REST & WebSocket Endpoints (`HttpWsServer`, `127.0.0.1:48123` with `port=0` test support & busy-port fallback)
- `GET /ws` (Upgrade: `websocket`) — RFC 6455 WebSocket; sends initial `{"type":"state","payload":<state>}` on connect and broadcasts updated `state` messages on every mutation/device/volume change. Handles Ping (`0x9` → Pong `0xA`) and Close (`0x8`).
- `GET /api/state` — Returns full `AppState` (`device`, `config`, `settings`, `profiles`, `customGeqPresets`, `telemetry`).
- `GET /api/curve-preview` — Returns 97 log-spaced points (`20 Hz..20 kHz`): `frequencies`, `autoEqDb`, `graphicEqDb`, `equalLoudnessDb`, `combinedDb`.
- `GET /api/devices` — Read-only enumeration of active render devices (`id`, `name`, `isDefault`, `isHooked`, `volumeDb`). Output selection is managed by Windows (Tray & Web UI display the active Windows output read-only).
- `POST /api/config` — Partial `DspConfig` JSON patch → applies & persists config, writes shared memory, broadcasts state.
- `POST /api/device/select-profile` — `{ profileId }` (empty string turns AutoEq off) → activates profile for active device.
- `POST /api/profiles/import` — `{ name, text }` → parses `GraphicEQ:`, saves profile, activates it.
- `DELETE /api/profiles/<id>` — Removes profile from disk/memory (clears active AutoEq if selected).
- `GET /api/autoeq/search?q=...&limit=...` — Searches 6,290-model `AutoEqDatabase` (limit clamped `1..100`, default `40`).
- `POST /api/autoeq/select` — `{ id }` → resolves bundled/cached/remote curve, saves profile, activates it.
- `POST /api/geq-presets` — `{ name, bandsDb }` → saves/overwrites custom 9-band GEQ preset.
- `DELETE /api/geq-presets/<name>` — Deletes custom GEQ preset.
- `POST /api/settings` — Partial `AppSettings` update (also syncs `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\Undulate` when `launchAtStartup` changes).
- `GET /*` — Serves static files from `web/` (`..` rejected with `403`; missing paths fall back to `web/index.html`).

### Tray Lifecycle, Single-Instance & Unified Exit Flow
- **Single-instance**: `src/tray/src/main.cpp` acquires `Local\UndulateTraySingleInstance` (skipped when `--headless` is passed). If already running, it opens `http://127.0.0.1:<configuredPort>` in the browser and exits.
- **Headless mode**: `UndulateTray.exe --headless` runs `ProfileManager` + `HttpWsServer` without creating a tray window until `SIGINT`.
- **Startup sync**: `TrayApp::createAndRun` calls `ensureServiceRunning(true)` (with UAC `sc.exe start UndulateService` fallback if ACLs deny access) and `profiles_.ensureGlobalSharedMemorySynced()`.
- **Menu deferrals**: While `TrackPopupMenu` is open (`menuOpen_ == true`), `kMsgStateChanged`, `kMsgSyncDevice`, `kMsgSnapshotUpdated`, and `WM_TIMER` defer work via `pendingUiSync_ = true` so `Shell_NotifyIconW` / state updates do not re-enter mid-menu.
- **Unified Tray + Service Exit (`kCmdExit`)**:
  1. Sets `exiting_ = true`, kills `kPollTimerId`, removes tray icon (`NIM_DELETE`).
  2. Calls `profiles_.bypassSharedMemoryForExit()` (sets `masterEnabled = 0` in shared memory while preserving saved config).
  3. Stops `monitorThread_`.
  4. Posts `WM_QUIT` (`PostQuitMessage(0)`).
  5. After message loop exits, `createAndRun` joins `monitorThread_` and calls `stopServiceGracefully()` (sends `SHUTDOWN\n` over `\\.\pipe\UndulateServiceControl`, falling back to `ControlService(..., SERVICE_CONTROL_STOP)` and waiting up to 2 s).
  6. `main.cpp` then calls `server.stop()` (which closes `listenSock_`, shuts down all active client sockets so keep-alive threads unblock immediately, and joins/waits before `WSACleanup`).

---

## 8. Testing Conventions & Adding New Tests

### Lightweight Test Framework (`tests/dsp/TestFramework.hpp`)
- Macro: `UNDULATE_TEST(TestName) { ... }` (auto-registers via static `Registrar`).
- Assertions: `EXPECT_TRUE(cond)`, `EXPECT_FALSE(cond)`, `EXPECT_NEAR(a, b, tol)` (all throw `std::runtime_error` with file/line diagnostics on failure).
- Runner: `tests/dsp/TestMain.cpp` executes every registered test in the binary and returns `0` if all pass.

### Test Suites & Where to Add Tests
1. **`tests/dsp/` (`undulate_dsp_tests.exe`)** — Pure DSP unit tests (`TestParser.cpp`, `TestFftAndBiquad.cpp`, `TestAutoEqAndGeq.cpp`, `TestEffectsAndGain.cpp`, `TestDspEngine.cpp`). Uses `WavIo.hpp` for 32-bit IEEE float stereo WAV verification (`tests/output/sweep_processed.wav`).
   - Add a new `.cpp` in `tests/dsp/` → register it in **both** `CMakeLists.txt` (`undulate_dsp_tests`) and `scripts/build_and_test.ps1` (`$DspTestSources`).
2. **`tests/apo/` (`undulate_apo_tests.exe`)** — Integration tests (`TestApoAndIpc.cpp`) for `SharedMemoryTransport`, `LoadLibraryW("build\\apo\\UndulateAPO.dll")` + `DllGetClassObject` + COM aggregation + `IsInputFormatSupported` + `APOProcess`, `EndpointMonitor` WASAPI enumeration/stress, and runtime volume vs config isolation.
   - Add tests directly to `tests/apo/TestApoAndIpc.cpp` (or add a new file to both `CMakeLists.txt` and `$ApoTestSources`).
3. **`tests/tray/` (`undulate_tray_tests.exe`)** — Backend tests (`TestTrayBackend.cpp`) for `Json`, `AutoEqDatabase`, `ProfileManager` persistence + `bypassSharedMemoryForExit`, and live `HttpWsServer` REST/keep-alive socket teardown using ephemeral port `0`.
   - Add tests directly to `tests/tray/TestTrayBackend.cpp` (or add a new file to both `CMakeLists.txt` and `$TrayTestSources`).

---

## 9. Code Quality & Safety Guidelines

1. **NEVER modify the host Windows audio registry or leave endpoints un-restored during tests or ad-hoc runs**:
   - Never call `EndpointRegistryHook::attachToEndpoint`, `attachAllRenderEndpoints`, `restartWindowsAudioService`, or `EndpointMonitor::setDefaultEndpoint` from automated tests.
   - All `EndpointMonitor` instances in tests and non-service code **must** pass `autoHookEndpoints = false` (and `publishSharedMemory = false` when testing `EndpointMonitor` lifecycle).
   - Never write to `HKCU\...\Run` from tests: call `ProfileManager::updateSettings(next, /*syncStartupRegistry=*/false)`.
   - Any manual/system test that runs `--hook-all` or `install_undulate.ps1` must cleanly restore via `--restore-all` or `uninstall_undulate.ps1`.
2. **Isolate shared memory & disk state in tests**:
   - Pass a unique `L"Local\\..."` mapping name to `SharedMemoryTransport::openOrCreate(...)` and `ProfileManager::initialize(..., L"Local\\...")` instead of `nullptr` (except in `ApoComInstantiationFormatNegotiationAndProcessing`, which tests `UndulateAPO.dll`'s default `nullptr` mapping).
   - Use `std::filesystem::temp_directory_path()` subdirectories and clean them up at the end of the test.
3. **Preserve real-time audio safety**:
   - No heap allocations, mutexes, file I/O, or COM calls inside `DspEngine::process`, `DspEngine::processInterleaved`, or `UndulateApo::APOProcess` steady-state paths (beyond the fixed-size `SharedMemoryTransport` seqlock reads/writes and pre-reserved `stagingConfig_`).
   - Keep `SharedDspMemory` `#pragma pack(push, 8)` layout and `kSharedMemoryVersion` synchronized across `SharedDspState.hpp` and all binaries (`UndulateAPO.dll`, `UndulateService.exe`, `UndulateTray.exe`).
4. **Preserve COM & WASAPI locking discipline**:
   - Never hold `EndpointMonitor::mutex_` or `bindMutex_` while calling into `IMMDeviceEnumerator`, `IMMDevice`, or `IAudioEndpointVolume` if callbacks or RPC can re-enter.
   - Never call `EndpointRegistryHook::restartWindowsAudioService()` from inside `IMMNotificationClient` callbacks—always defer via `rescanNeeded_`.
5. **Keep build scripts and `CMakeLists.txt` in sync**:
   - Whenever you add/remove/rename a C++ source file in `src/` or `tests/`, update **both** `CMakeLists.txt` and `scripts/build_and_test.ps1`.
   - Whenever you change REST/JSON fields in `ProfileManager.cpp` or `HttpWsServer.cpp`, update the matching TypeScript interfaces and API calls in `src/web/src/types.ts` and `src/web/src/api.ts`, and rebuild `web/` via `npm run build` (or `build_and_test.ps1`).
