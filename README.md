<p align="center">
  <img src="assets/undulate-logo.png" alt="Undulate logo" width="96" />
</p>

<h1 align="center">Undulate</h1>

A clean, system-wide audio equalizer and DSP suite for Windows 10/11 (x64), running quietly from the system tray with a Material 3 web interface.

> **Inspiration:** Undulate was inspired by **Wavelet** on Android and its clean, approachable, simplistic user interface—built from the ground up for Windows with native system-wide audio processing, automatic per-device profile switching, and one-click tray controls.

## Features

- **System-Wide Audio Processing (Windows 10/11 x64)** — Native Windows Audio Processing Object (APO) with automatic device detection and zero manual audio-routing setup.
- **System Tray Resident App** — Lightweight tray icon with instant On/Off toggle, hover-expanded EQ profile switching, quick module toggles, and Launch at Startup.
- **Material 3 Web UI (Light & Dark Mode)** — Clean, responsive control panel accessible from the tray.
- **Equalization**
  - **AutoEq**: Built-in searchable headphone compensation database and `.txt` `GraphicEQ:` import (e.g., exports from `squig.link` and `autoeq.app`) via minimum-phase FIR convolution.
  - **Graphic Equalizer**: 9-band equalizer with 13 built-in presets and custom saved presets.
  - **Equal Loudness**: ISO 226 loudness compensation synced to Windows master volume.
- **Effects**
  - **Bass Tuner**: 4th-order Linkwitz-Riley crossover with *Natural*, *Transient compressor*, and *Sustain compressor* modes.
  - **Virtualizer**: Stereo soundstage widener.
  - **Reverberation**: 6 room presets (*Small room, Medium room, Large room, Medium hall, Large hall, Plate*).
- **Gain Control**
  - **Input Gain**: Automatic clipping-prevention headroom or manual pre-attenuation.
  - **Limiter**: Attack, release, ratio, threshold, and post-gain.
  - **Channel Balance**: Independent left and right channel trim.

## Project Milestones

- [x] **Milestone 1**: Repository setup & C++20 DSP core (`src/dsp`, `tests/dsp`)
- [x] **Milestone 2**: Windows APO (`UndulateAPO.dll`) & endpoint monitoring service (`UndulateService.exe`)
- [x] **Milestone 3**: System tray app (`UndulateTray.exe`), per-device profile manager, AutoEq database & local HTTP/WebSocket host
- [x] **Milestone 4**: Material 3 Web UI (Light & Dark themes)
- [x] **Milestone 5**: Windows x64 packaging, install/uninstall automation & end-to-end verification

## Building, Packaging & Installing

```powershell
# Build all binaries, Web UI, and run unit + integration tests
powershell -ExecutionPolicy Bypass -File scripts/build_and_test.ps1

# Package self-contained folder + single-file GUI installer (dist\UndulateSetup-x64.exe)
powershell -ExecutionPolicy Bypass -File scripts/build_dist.ps1

# Install system-wide via GUI installer (or silent PowerShell script)
.\dist\UndulateSetup-x64.exe
# or: powershell -ExecutionPolicy Bypass -File scripts/install_undulate.ps1

# Verify system status
powershell -ExecutionPolicy Bypass -File scripts/verify_system.ps1

# Uninstall & restore original Windows audio endpoint settings
powershell -ExecutionPolicy Bypass -File scripts/uninstall_undulate.ps1
```
