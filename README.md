# SonicMorph (`obs-sonicmorph`)

**Ever-changing, GPU-accelerated sound-reactive visual screen for OBS Studio 33+ on Windows x64 and macOS (Apple Silicon & Intel Universal)** — featuring live Qt6 dock controls, custom PNG/WebP logo overlays with reactive neon glow, procedural SDF shapes, NVIDIA RTX 30/40 & Apple Silicon GPU-friendly rendering, and native Streamer.bot automation via `obs-websocket` v5.

---

## Features

- **5 Ever-Changing Sound-Reactive Visual Worlds**:
  - **Aurora Plasma** — harmonic flowing ribbons & bass-driven color waves
  - **Neon Tunnel** — kinetic infinite warp tunnel synced to beats & tempo
  - **Kaleidoscope Mandala** — symmetric geometric reflections with audio-accelerated drift
  - **Spectrum Halo** — circular 64-band frequency aura & live waveform ring
  - **Liquid Feedback** — smooth organic motion trails with energy-conserving tone control
- **Autonomous Beat-Synced Morphing**:
  - Smooth cross-fades between worlds on a configurable interval, quantized to detected musical beats (with graceful fallback during silence), plus continuous hue/symmetry evolution.
- **Any OBS Audio Source or Master Mix**:
  - Reacts to **OBS Master Mix** (Tracks 1–6) out of the box, or bind directly to any individual OBS audio source (Spotify/Desktop Audio, Mic, Media Source, Application Audio Capture / macOS Audio Capture) via lock-free SPSC audio capture and a 1024-point real-time FFT + spectral-flux beat detector.
- **Custom Logo PNG Overlays & 7 Procedural Shapes**:
  - Drag and drop `.png`, `.webp`, `.jpg`, `.bmp`, or `.tga` logos directly onto the **SonicMorph** dock (decoded asynchronously off the render thread for zero frame hitches).
  - Alpha-derived neon rim glow, 6 reactive animations (`Pulse & Glow`, `Pulse Only`, `Float Orbit`, `Beat Bounce`, `Beat Spin`, `Static`), and 3 blend modes (`Normal`, `Additive`, `Screen`).
  - Built-in SDF procedural shapes (`Waveform Ring`, `Ring`, `Hexagon`, `Diamond`, `Starburst`, `Triangle Prism`, `Double Orbit`) that display automatically when no logo is set or layer cleanly behind your logo.
- **On-the-Fly Live Control Dock (`Docks → SonicMorph`)**:
  - Zero-modal 4-tab Qt6 control panel (**Live**, **Graphics**, **Audio & GPU**, **Presets & Bot**) with live Bass/Mid/High & Beat meters, instant burst triggers (`Shockwave`, `Flash`, `Warp`, `Logo Spin`), user preset management, and **1-click Streamer.bot copy buttons**.
- **Native Streamer.bot Integration (`obs-websocket` v5 Vendor API)**:
  - Zero extra ports or firewall rules — uses your existing OBS WebSocket v5 connection (`vendorName: "obs-sonicmorph"`) with 14 commands and 4 real-time `VendorEvent` triggers.

---

## GPU & Encoder Optimization (NVIDIA RTX 30/40 & Apple Silicon)

SonicMorph is engineered so gaming, **NVENC** (7th/8th-gen H.264 / HEVC / AV1), **Apple VideoToolbox**, **NVIDIA Broadcast**, and **Windows HAGS** run without rendering lag or encoder overload:

- **Cross-Platform Shaders (D3D11 SM 4.0 + OpenGL 4.1 Core + Metal)**: Smooth analytical SDFs and harmonic domain warps avoid high-frequency static noise that inflates video bitrate.
- **Tiny VRAM Footprint (< 35 MB)**: Pre-allocated ping-pong `gs_texrender_t` targets + a single `256×2` `GS_R32F` dynamic audio texture (2 KB). Zero `gs_stagesurface` GPU→CPU readbacks and zero per-frame allocations.
- **Configurable Render Scale**: Defaults to `75%` internal scale (crisp on 1080p/1440p canvases at almost half the pixel fill), with `50%` and `100%` options plus optional **HDR 16F** (`GS_CS_709_EXTENDED`).
- **Low-Load Mode**: Single toggle in **Audio & GPU** disables extra feedback passes and trims shader ALU for maximum headroom under heavy GPU load.
- **Idle Short-Circuiting**: Automatically pauses background DSP/morph ticks when the source is hidden and not being previewed.

---

## Installation (macOS Universal — Apple Silicon & Intel, OBS Studio 33+)

> **Requirement**: OBS Studio **33.0.0 or newer** on macOS 13.0 (Ventura) or newer (Universal binary for **Apple Silicon M1/M2/M3/M4** and **Intel x86_64**).

### Option 1: macOS Installer `.pkg` (Recommended)

1. Download **`obs-sonicmorph-<version>-macos-universal.pkg`** from the [Releases](https://github.com/der12300/obs-sonicmorph/releases) page.
2. Close **OBS Studio**.
3. Open the `.pkg` installer:
   - Because personal open-source builds are ad-hoc signed (not Apple-notarized), macOS Gatekeeper may warn that the developer cannot be verified.
   - **To open**: Control-click (right-click) the `.pkg` → **Open**, or click **Done** and go to **System Settings → Privacy & Security** → scroll down and click **Open Anyway**.
4. Follow the installer wizard — it installs `obs-sonicmorph.plugin` into `~/Library/Application Support/obs-studio/plugins/`.

### Option 2: Portable `.zip` Bundle

1. Download **`obs-sonicmorph-<version>-macos-universal.zip`** from the [Releases](https://github.com/der12300/obs-sonicmorph/releases) page and unzip it.
2. Move **`obs-sonicmorph.plugin`** into:
   ```text
   ~/Library/Application Support/obs-studio/plugins/obs-sonicmorph.plugin
   ```
3. If macOS quarantines the downloaded bundle, clear the quarantine attribute in Terminal:
   ```bash
   xattr -dr com.apple.quarantine "$HOME/Library/Application Support/obs-studio/plugins/obs-sonicmorph.plugin"
   ```

---

## Installation (Windows x64 — OBS Studio 33+)

> **Requirement**: OBS Studio **33.0.0 or newer** on 64-bit Windows 10/11.

### Option 1: Windows Installer (Recommended)

1. Download **`obs-sonicmorph-<version>-windows-x64-Installer.exe`** from the [Releases](https://github.com/der12300/obs-sonicmorph/releases) page.
2. Close OBS Studio (`obs64.exe`).
3. Run the installer:
   - **Standard / Steam OBS Studio 33+**: keep the default folder (`C:\ProgramData\obs-studio\plugins`). Files install to `C:\ProgramData\obs-studio\plugins\obs-sonicmorph\obs-sonicmorph.dll` and `data\...`.
   - **Portable OBS Studio 33+**: click **Browse** and select your portable OBS root folder (containing `portable_mode.txt` or `user.ini`). Files install to `<portable-obs>\plugins\obs-sonicmorph\...`.
   - Legacy `Program Files\obs-studio\obs-plugins\64bit\` and old `bin\64bit\` files from older layouts are cleaned up automatically.

> **Windows SmartScreen Note**: Open-source builds are not code-signed with a commercial Authenticode certificate, so Windows Defender SmartScreen may display *"Windows protected your PC"*. Click **More info → Run anyway**, verify the file hash against **`SHA256SUMS.txt`** on the release page (`Get-FileHash <file> -Algorithm SHA256`), or use the portable `.zip` package below.

### Option 2: Portable / Manual ZIP

1. Download **`obs-sonicmorph-<version>-windows-x64.zip`** from the [Releases](https://github.com/der12300/obs-sonicmorph/releases) page.
2. Extract the `obs-sonicmorph` folder directly into:
   - **Standard / Steam OBS 33+**: `C:\ProgramData\obs-studio\plugins\`
   - **Portable OBS 33+**: `<your-portable-obs-folder>\plugins\`
3. Confirm the final layout looks like:
   ```text
   <plugins-folder>\obs-sonicmorph\
   ├── obs-sonicmorph.dll
   └── data\
       ├── manifest.json
       ├── effects\
       │   ├── sonicmorph_canvas.effect
       │   ├── sonicmorph_feedback.effect
       │   └── sonicmorph_overlay.effect
       └── locale\
           └── en-US.ini
   ```

### First-Time Setup in OBS Studio 33+ (Windows & macOS)

1. Launch OBS Studio.
2. In the **Sources** dock, click **`+`** → **SonicMorph Sound-Reactive Screen**.
3. Open **`Docks → SonicMorph`** in the OBS top menu bar to show the live control panel (dock it anywhere in your OBS layout).

---

## Streamer.bot Quick Start

SonicMorph works out of the box with **Streamer.bot v0.2.x and v1.0.x** over OBS's built-in `obs-websocket` v5 connection (`vendorName: "obs-sonicmorph"`).

- Full guide & API reference (all 14 commands + 4 `VendorEvent` triggers): **[`docs/streamerbot/README.md`](docs/streamerbot/README.md)**
- Copy-paste OBS Raw JSON actions: **[`docs/streamerbot/examples/obs-raw-actions.json`](docs/streamerbot/examples/obs-raw-actions.json)**
- Ready-to-use C# controller script (`!vibe`, `!color`, `!burst`, `!logo`): **[`docs/streamerbot/examples/SonicMorphController.cs`](docs/streamerbot/examples/SonicMorphController.cs)**

Quick example (**OBS Studio → Raw** sub-action in Streamer.bot):

```json
{
  "requestType": "CallVendorRequest",
  "requestData": {
    "vendorName": "obs-sonicmorph",
    "requestType": "TriggerBurst",
    "requestData": {
      "effect": "shockwave",
      "color": "#00F5FF",
      "intensity": 1.0,
      "durationMs": 850
    }
  }
}
```

> **Tip**: Open **`Docks → SonicMorph → Presets & Bot`** inside OBS to copy ready-to-paste Streamer.bot `OBS Raw` JSON and `CPH.ObsSendRaw` C# snippets for your current visual settings with one click.

---

## Building Locally

### macOS Universal (`arm64` + `x86_64`, OBS Studio 33+)

**Prerequisites**:
- macOS with Xcode 26.5+ (macOS 26.5 SDK) and CMake 3.28+

```bash
./.github/scripts/build-macos.sh --local
./.github/scripts/package-macos.sh
```

Packaged outputs (`obs-sonicmorph-<version>-macos-universal.pkg`, `.zip`, and `CHECKSUMS-macos.txt`) are written to `release/packages/`.

### Windows x64 (Full OBS Studio 33+ Plugin + Installer)

**Prerequisites**:
- Windows 10/11 x64 with Windows SDK `10.0.26100` (or `10.0.20348+` for VS 2022)
- Visual Studio 2026 (`windows-x64` preset) or Visual Studio 2022 (`windows-vs2022-x64` preset)
- CMake 3.28+ and PowerShell 7 (`pwsh`)
- [Inno Setup 6.3+](https://jrsoftware.org/isinfo.php) (for building the `.exe` installer)

Build, run MSVC unit tests, and package:

```powershell
# Using Visual Studio 2026 (matches CI)
./.github/scripts/Build-Windows.ps1 -Local
./.github/scripts/Package-Windows.ps1

# Or using Visual Studio 2022 locally
./.github/scripts/Build-Windows.ps1 -Local -Preset windows-vs2022-x64
./.github/scripts/Package-Windows.ps1
```

Build dependencies (`obs-studio` 33.0.0, `obs-deps`, and `Qt6`) are automatically downloaded and verified via `buildspec.json` into `.deps/`. Packaged outputs (`.exe`, `.zip`, `CHECKSUMS.txt`) are written to `release/packages/`.

### Linux (Pure C++17 Core Unit Tests & Static Validators)

The core DSP (`SonicDspEngine`), `SpscRingBuffer`, `MorphDirector`, and `SettingsModel` compile with zero OBS/Qt dependencies on Linux:

```bash
cmake --preset linux-core-tests
cmake --build --preset linux-core-tests --parallel
ctest --test-dir build_core_tests --output-on-failure
python3 tools/validate_shaders_and_locales.py
```

---

## License

Licensed under the **GNU General Public License v2.0 or later (GPL-2.0-or-later)**. See [`LICENSE`](LICENSE) for details.
