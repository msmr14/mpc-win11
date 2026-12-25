<div align="center">
  <img src="Assets/app.png" width="96" height="96" alt="MPC-HC Win11 Logo" />
  <h1>MPC-HC Win11</h1>
  <p><b>Native Windows 11 WinUI 3 (C++20 / C++/WinRT) media player powered by libmpv, D3D11 RTX VSR, and on-device live AI subtitles.</b></p>
  <p><sub>Independent, unofficial project. Not affiliated with or endorsed by <code>clsid2/mpc-hc</code> or the original MPC-HC team.</sub></p>

  <p>
    <a href="https://github.com/msmr14/mpc-win11/releases/latest">
      <img src="https://img.shields.io/github/v/release/msmr14/mpc-win11?style=flat-square&color=0078D4&label=Release" alt="Release" />
    </a>
    <img src="https://img.shields.io/badge/Windows%2011-x64-0078D4?style=flat-square&logo=windows11&logoColor=white" alt="Windows 11 x64" />
    <img src="https://img.shields.io/badge/C%2B%2B20-WinUI%203-5C2D91?style=flat-square&logo=cplusplus&logoColor=white" alt="C++20 WinUI 3" />
    <img src="https://img.shields.io/badge/Engine-libmpv%20%2B%20libplacebo-2EA44F?style=flat-square" alt="libmpv" />
    <img src="https://img.shields.io/badge/NVIDIA-RTX%20VSR%20%2B%20HDR-76B900?style=flat-square&logo=nvidia&logoColor=white" alt="NVIDIA RTX VSR" />
    <a href="LICENSE">
      <img src="https://img.shields.io/badge/License-GPL--3.0-blue?style=flat-square" alt="GPL-3.0" />
    </a>
  </p>
</div>

<p align="center">
  <img src="docs/media/player-dock.png" alt="MPC-HC Win11 Borderless Player with Floating Acrylic Dock and RTX VSR" width="100%" />
</p>

---

## Before / After Design Comparison

<table>
  <tr>
    <th width="50%">Before: Classic MPC-HC (Win32 / MFC)</th>
    <th width="50%">After: MPC-HC Win11 (Native WinUI 3)</th>
  </tr>
  <tr>
    <td><img src="docs/media/before-classic.png" alt="Classic MPC-HC Win32 UI" width="100%" /></td>
    <td><img src="docs/media/player-dock.png" alt="MPC-HC Win11 Native WinUI 3 UI" width="100%" /></td>
  </tr>
</table>

| Area | Classic MPC-HC (Win32) | MPC-HC Win11 (WinUI 3) |
| :--- | :--- | :--- |
| **Window Chrome** | Legacy Win32 titlebar + persistent menu bar + bottom status bar | Borderless DWM `ExtendsContentIntoTitleBar`, Mica Alt backdrop, optional Legacy Menu (`Ctrl+0`) |
| **Transport Controls** | Fixed opaque toolbar + boxy Win32 seekbar | Floating `AcrylicInAppFillColorDefaultBrush` dock with rounded Fluent controls and auto-hide |
| **Video Surface** | DirectShow / EVR / MPC Video Renderer | Zero-copy `libmpv` + `libplacebo` (`vo=gpu-next`, D3D11 composition `SwapChainPanel`) |
| **AI Upscaling** | Requires external renderer setup | Built-in **NVIDIA RTX VSR** (`d3d11vpp`) + **RTX Video HDR** with live `V` toggle |
| **Settings UI** | Win32 property tree dialog | 9 flat native WinUI 3 `NavigationView` pages (161 live-wired settings + `AutoSuggestBox` search), Export/Import JSON, atomic crash-safe config, WinRT system language detection |
| **Subtitles & Chapters** | External `.srt` / manual search | Phrase-level streaming on-device AI ASR, translation, and chapter generation (`Ctrl+Shift+S`, outputs `.ai.srt`) |

---

## Live Demo

<p align="center">
  <img src="docs/media/demo.gif" alt="MPC-HC Win11 Live Playback and Floating Dock Auto-Hide" width="100%" />
</p>

<p align="center">
  <img src="docs/media/player-clean.png" alt="MPC-HC Win11 Pure Borderless Playback with Auto-Hidden Dock" width="100%" />
</p>

<p align="center">
  <sub>Demo footage: <i>Sintel</i> (c) copyright Blender Foundation | <a href="https://www.sintel.org">www.sintel.org</a> (CC BY 3.0).</sub>
</p>

---

## Core Specs

| Component | Implementation |
| :--- | :--- |
| **UI Shell** | 100% first-party WinUI 3 (`MicaBackdrop`, `AcrylicInAppFillColorDefaultBrush`, `NavigationView`, `SplitView`, `MenuFlyout`, `TitleBar`), zero custom controls, zero Community Toolkit |
| **Playback Engine** | `libmpv` + `libplacebo` (`vo=gpu-next`, `gpu-context=d3d11`, `d3d11-output-mode=composition`, `ISwapChainPanelNative`) with WinRT `MediaPlayerElement` fallback |
| **Hardware Upscaling** | Native **NVIDIA RTX Video Super Resolution (VSR)** via DXGI NVIDIA adapter detection, zero-copy `hwdec=d3d11va` + `d3d11vpp=scaling-mode=nvidia:format=bgra`, plus optional **RTX Video HDR** (`nvidia-true-hdr=yes`) |
| **Windows 11 Shell** | `ISystemMediaTransportControlsInterop` (SMTC), `ITaskbarList3` progress + 5 thumbnail buttons (`Prev`, `Stop`, `Play/Pause`, `Next`, `Fullscreen`), `WM_COPYDATA` Single Instance, HKCU "Open with" (18 formats) |
| **Options & Persistence** | **Native WinUI 3 Options dialog** (`clsid2/mpc-hc` tree + AI Subtitles + auto-fit borderless window + updates), crash-safe `FlushFileBuffers` + `MOVEFILE_WRITE_THROUGH` `settings.json` + `positions.json`, portable mode (`portable.flag`) |
| **Auto-Updater** | Built-in WinHTTP (TLS 1.2+) + BCrypt SHA256 verifier tracking `msmr14/mpc-win11`, generic x64 `libmpv` builds, and upstream `clsid2/mpc-hc` releases |
| **Localization** | Auto-detects Windows 11 language (`GlobalizationPreferences::Languages()`): full English & Russian (`en`, `ru`), partial chrome strings for `uk`, `de`, `fr`, `es`, `zh`, `ja` |
| **On-Device AI Pipeline** | Batched-TDT FP16 CUDA (`onnx-asr` + `onnxruntime-gpu`, up to 315x RT / 114x-152x faster than CPU INT8 baseline) with CPU fallback, **Hy-MT2-1.8B** (`Q4_K_M` GGUF) translation (auto-skips same-language), **Qwen3.5-4B** (`Q4_K_M` GGUF) chapters via local `llama-server.exe` (`CUDA+MTP / CUDA / Vulkan / CPU`); saved in hidden `%LOCALAPPDATA%\MpcWin11\ai\cache\` by default |
| **Package Size** | `~1.2 MB` native x64 `.exe` (`~95 MB` self-contained portable ZIP including Windows App SDK runtime and `libmpv-2.dll`) |

---

## Install (Portable x64)

1. Download the latest **`MpcWin11-v*-win-x64.zip`** from [Releases](https://github.com/msmr14/mpc-win11/releases/latest) (see [CHANGELOG.md](CHANGELOG.md)) and extract anywhere.
2. Run `MpcWin11.exe`.
   - **SmartScreen note:** Releases without a commercial EV/OV certificate trigger a Windows SmartScreen prompt on first run. Verify the archive against the `.sha256` file on the release page, then click **More info -> Run anyway**.
   - **System requirements:** Windows 11 x64 (with an up-to-date GPU driver providing `vulkan-1.dll`). Windows App SDK runtime, VC++ 2022 CRT, and generic x64 `libmpv-2.dll` (no AVX2 required) are bundled.
3. Register in Windows 11 **Open with** (no admin required):
   - Open `Options` (`O`) -> **Player -> Formats -> Register in Windows 11 Open With**, or run:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\scripts\register-open-with.ps1 -ExePath .\MpcWin11.exe
   ```
4. *(Optional)* For portable config beside the executable, create an empty `portable.flag` file next to `MpcWin11.exe`.
5. *(Optional)* For Live AI Subtitles (`Ctrl+Shift+S`), ensure Python 3.10+ and `ffmpeg` are in `PATH`, then click `Options -> Subtitles -> AI Subtitles & Chapters -> Setup AI Models`.

---

## Key Shortcuts

| Key | Action | Key | Action |
| :--- | :--- | :--- | :--- |
| `Space` / Click | Play / Pause | `Ctrl+J` | Cycle Display Stats OSD (Off / Full / Compact) |
| `F` / `Alt+Enter` / DblClick | Fullscreen | `V` | Toggle NVIDIA RTX VSR live |
| `Left` / `Right` | Seek (-/+ step) | `Ctrl+Shift+S` | Live AI Subtitles, Translate & Chapters |
| `Shift+Left` / `Right` | Fine seek (-/+ 1s) | `A` / `S` / `W` | Cycle Audio / Subtitles / Toggle Subs |
| `Ctrl+Left` / `Right` | Frame step backward / forward | `F1` / `F2` | Subtitle delay -100ms / +100ms |
| `Up` / `Down` / Wheel | Volume | `+` / `-` | Audio delay +50ms / -50ms |
| `Ctrl+Up` / `Down` | Playback speed (-/+ 0.25x) | `[` / `]` / `\` | A-B Loop (Set A / Set B / Clear) |
| `Backspace` | Reset speed to 1.0x | `Numpad 9 / 1 / 5` | Zoom In / Out / Reset |
| `Ctrl+G` | Go To Timestamp | `Alt+R` / `Ctrl+R` | Rotate +90 deg / Reset Frame & Speed |
| `Alt+I` / `F5` | Save Screenshot | `Ctrl+0` / `Ctrl+7` | Toggle Legacy Menu Bar / Playlist |
| `Ctrl+A` | Always on Top | `O` | Open Options (25 pages) |

---

## Build from Source

Requires **Windows 11 x64**, **Visual Studio 2022 Build Tools** (`VCTools`), **Windows 11 SDK 10.0.26100.0**, and **7-Zip** (`7z.exe` in `PATH` or default install folder).

```powershell
git clone https://github.com/msmr14/mpc-win11.git
cd mpc-win11

# Fetch pinned generic x86_64 libmpv (SHA256 verified) + generate MSVC mpv.lib
powershell -ExecutionPolicy Bypass -File .\scripts\fetch-libmpv.ps1

# Build Release x64 with libmpv + RTX VSR
msbuild .\MpcWin11.vcxproj /p:Configuration=Release /p:Platform=x64 /p:MPC_HAS_LIBMPV=1 /m
```

---

## Contributors

| Contributor | Role |
| :--- | :--- |
| **[@msmr14](https://github.com/msmr14)** | Project creator, product direction, hardware QA, release |
| **Antigravity** *(Google DeepMind)* | C++20 / WinUI 3 implementation, `libmpv` + D3D11 RTX VSR integration, 25-page Options parity, local AI pipeline |

---

## Code Signing Policy

Free code signing provided by [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/). See [CODE_SIGNING_POLICY.md](CODE_SIGNING_POLICY.md) for team roles and build scope.

---

## Privacy & Network Disclosure

- **Zero telemetry or analytics:** the player sends no usage data, crash reports, or filenames to any server.
- **Auto-updater (optional):** when **Check for updates automatically** is enabled (`Options -> Player -> General`), sends an HTTPS GET request to `api.github.com` at most once every 24 hours to check releases of `msmr14/mpc-win11`, `shinchiro/mpv-winbuild-cmake`, and `clsid2/mpc-hc`.
- **On-device AI pipeline (opt-in):** runs 100% locally. Network requests occur only when you explicitly trigger AI setup or generation (`scripts/ai_pipeline.py`), downloading pinned models/binaries from GitHub, HuggingFace, and PyPI.

---

## License & Legal

- Licensed under the full [GNU General Public License v3.0](LICENSE).
- Bundled third-party components, exact `libmpv-2.dll` **Corresponding Source** links/SHA256, Microsoft VC++ 2022 CRT (`System Libraries` exception), and optional AI model cards are listed in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
- **Disclaimer:** This is an independent, unofficial rewrite not affiliated with `clsid2/mpc-hc` or the original MPC-HC project.
