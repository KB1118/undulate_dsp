# Undulate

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
- [ ] **Milestone 2**: Windows APO (`WinUndulateAPO.dll` / `UndulateAPO.dll`) & endpoint monitoring service
- [ ] **Milestone 3**: System tray app, per-device profile manager, AutoEq database & local WebSocket/HTTP host
- [ ] **Milestone 4**: Material 3 Web UI (Light & Dark themes)
- [ ] **Milestone 5**: Windows x64 installer & end-to-end hardware verification

## Building & Testing (Milestone 1 — C++20 DSP Core)

Requires Visual Studio 2022 (MSVC C++20) or CMake 3.20+.

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_and_test.ps1
```
