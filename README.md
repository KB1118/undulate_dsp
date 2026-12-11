<p align="center">
  <img src="assets/undulate-logo.png" alt="Undulate logo" width="96" />
</p>

<h1 align="center">Undulate</h1>

<p align="center">
  A clean, system-wide audio equalizer and DSP suite for Windows 10/11 (x64), running quietly from the system tray with a Material 3 web interface.
</p>

> **Inspiration:** Undulate is inspired by **Wavelet** on Android and its clean, approachable, simplistic user experience—built for Windows with native system-wide audio processing, automatic output device detection, and per-device EQ profiles.

---

## How It Works

<p align="center">
  <img src="assets/undulate-how-it-works.png" alt="How Undulate Works diagram" width="860" />
</p>

In plain English:
1. **Your Apps Play Audio Normally** — Music players, browsers, games, and video calls send audio to Windows as usual—no virtual audio cables or manual app routing required.
2. **Windows Audio + Auto-Detector** — Undulate follows whichever playback device Windows is actively using (Speakers, wired Headphones, USB DACs, or Bluetooth devices).
3. **Real-Time EQ Engine** — Audio passes cleanly through Undulate's processing chain (`Input Gain` → `AutoEq` → `9-Band Graphic EQ` → `Equal Loudness` → `Bass Tuner` → `Virtualizer` → `Reverberation` → `Limiter` → `Channel Balance`).
4. **Per-Device Profiles** — Every output device remembers its own EQ profile and effect toggles. Plug in your headphones and Undulate switches to your headphone EQ; unplug them and it switches right back to your speakers.
5. **System Tray & Web UI** — You control everything from a single icon in the Windows system tray, opening the Web UI only when you want to tune settings.

---

## Setup & Installation

### System Requirements
- **OS:** Windows 10 or Windows 11 (**64-bit / x64**)
- **Permissions:** Administrator privileges (UAC prompt) during installation only

### Option 1: Single-File Installer (Recommended)
1. Download or build `dist\UndulateSetup-x64.exe` and double-click it.
2. Approve the Windows Administrator (UAC) prompt.
3. Choose whether you want **Launch at Windows startup** enabled and click **Install**.
   - During setup, Undulate temporarily restarts the Windows Audio service so it can attach to your speakers/headphones cleanly. Audio may pause for 1–2 seconds during this step.
4. Once complete, Undulate starts quietly in your **Windows System Tray** (bottom-right taskbar corner, near the clock—check the `^` overflow arrow if hidden).

### Option 2: PowerShell Script Install
If you built Undulate from source and prefer a scripted install, run in an **Administrator PowerShell**:
```powershell
powershell -ExecutionPolicy Bypass -File scripts/install_undulate.ps1
```

---

## How to Use Undulate

### System Tray Controls
Undulate lives in your system tray so it stays out of your way:
- **Left-click or Right-click the tray icon** to open the quick menu:
  - See the currently detected output device at the top (`Output: ...`).
  - **Undulate: On / Off** — Instant click-free master bypass.
  - **Open Web UI** (or **double-click** the tray icon) — Opens the Material 3 dashboard in your browser (`http://127.0.0.1:48123`).
  - **Switch EQ Profile** — Hover to switch between imported / AutoEq profiles or turn AutoEq off.
  - **Quick Toggles** — Hover to toggle individual DSP modules (*AutoEq, Graphic EQ, Equal Loudness, Bass Tuner, Virtualizer, Reverb, Input Gain, Limiter, Channel Balance*).
  - **Launch at Startup** — Toggle automatic startup with Windows.
  - **Exit** — Cleanly stops both the tray app and the background service, passing all audio through unprocessed.

> **Start Menu Note:** Opening **Undulate** from the Windows Start Menu launches or restores Undulate **in the system tray only**. To open the control dashboard, click **Open Web UI** from the tray menu (or double-click the tray icon).

### Material 3 Web UI Modules
Open the Web UI from the tray to configure detailed settings per device:
- **AutoEq (Headphone Compensation):** Search the built-in 6,290-entry AutoEq database (with 18 popular profiles bundled offline) or import any 127-band `GraphicEQ:` `.txt` file exported from `squig.link` or `autoeq.app`.
- **Graphic Equalizer:** 9-band octave EQ (`63 Hz` – `16 kHz`) with 13 built-in presets plus custom user presets.
- **Equal Loudness:** ISO 226:2003 loudness contour that adapts dynamically to your Windows master volume.
- **Bass Tuner:** 4th-order Linkwitz-Riley crossover (`20–200 Hz`) with *Natural*, *Transient compressor*, and *Sustain compressor* modes plus post-gain.
- **Virtualizer & Reverberation:** Stereo soundstage width + Haas crossfeed delay, and 6 room reverb presets (*Small room, Medium room, Large room, Medium hall, Large hall, Plate*).
- **Input Gain, Limiter & Channel Balance:** Automatic headroom calculation (or manual pre-attenuation) to prevent clipping, stereo-linked peak limiter, and independent L/R channel balance.
- **Settings:** Switch Light/Dark Material 3 theme, toggle per-device profile auto-switching, and adjust DSP buffer size.

Settings and device profiles are saved automatically under `%APPDATA%\Undulate\`.

---

## Limitations & Important Notes

- **Windows Shared-Mode Audio Only:** Like other Windows Audio Processing Objects (APOs), Undulate processes standard Windows shared-mode audio. Apps configured to use **WASAPI Exclusive Mode** or **ASIO** bypass the Windows audio engine and will not be processed by Undulate.
- **First-Time Device Connection Brief Pause:** The very first time you connect a brand-new playback device (new headphones, Bluetooth speaker, or USB DAC) while Undulate is running, Undulate automatically attaches itself to that device in Windows and restarts `Audiosrv` once. This causes a ~1–2 second audio pause on that initial plug-in; reconnecting that device afterward switches seamlessly without restarting Windows Audio.
- **Protected Audio Engine (`ProtectedAudioDG`):** Because `UndulateAPO.dll` is not Microsoft WHQL-signed, the installer sets `DisableProtectedAudioDG = 1` in the registry so Windows allows the APO to load inside `audiodg.exe`. Some DRM-protected media streams that strictly require Protected AudioDG may refuse protected playback while Undulate is installed; uninstalling Undulate restores the original registry setting.
- **x64 Architecture Only:** Builds target 64-bit Windows (`x64`) on Windows 10 and Windows 11.
- **Stereo-Focused Processing:** Surround formats (e.g., 5.1/7.1) pass center/rear/LFE channels through cleanly while applying full stereo DSP to front/stereo channels.
- **Online AutoEq Index:** Searching the 6,290-entry AutoEq model list works offline, while downloading a non-bundled profile fetches its `.txt` curve once over HTTPS and caches it locally under `%APPDATA%\Undulate\`.

---

## Uninstalling & Diagnostics

- **Uninstall cleanly:** Open **Windows Settings → Apps → Installed apps → Undulate → Uninstall** (or run `C:\Program Files\Undulate\UndulateSetup.exe --uninstall`, or `scripts/uninstall_undulate.ps1` as Administrator). Uninstalling restores your original Windows audio endpoint `FxProperties`, stops Undulate, and removes all binaries.
- **Temporary disable:** Simply click **Exit** on the Undulate tray icon to stop both `UndulateTray` and `UndulateService` with zero audio processing until you launch Undulate again.
- **Check installation health:**
  ```powershell
  powershell -ExecutionPolicy Bypass -File scripts/verify_system.ps1
  ```

---

## Building from Source (Developers)

Requires Visual Studio 2022 (MSVC C++20, Windows SDK) and Node.js 18+:

```powershell
# Build all C++ binaries, Web UI, and run DSP + APO/IPC + Tray unit/integration tests
powershell -ExecutionPolicy Bypass -File scripts/build_and_test.ps1

# Build + package self-contained dist\Undulate\ and dist\UndulateSetup-x64.exe
powershell -ExecutionPolicy Bypass -File scripts/build_dist.ps1
```
