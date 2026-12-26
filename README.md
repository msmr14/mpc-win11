<div align="center">
  <img src="Assets/app.png" width="84" height="84" alt="Lightgate Player" />
  <h1>Lightgate Player</h1>
  <p>Classic MPC-HC, rebuilt for Windows 11. <sub>(Formerly MPC-HC Win11)</sub></p>
  <p>
    <a href="https://github.com/msmr14/lightgate-player/releases/latest"><img src="https://img.shields.io/github/v/release/msmr14/lightgate-player?style=flat-square&color=0078D4&label=release" alt="Release" /></a>
    <a href="https://github.com/msmr14/lightgate-player/actions/workflows/build.yml"><img src="https://img.shields.io/github/actions/workflow/status/msmr14/lightgate-player/build.yml?branch=main&style=flat-square&label=build" alt="Build" /></a>
    <img src="https://img.shields.io/badge/Windows%2011-x64-0078D4?style=flat-square" alt="Windows 11 x64" />
    <img src="https://img.shields.io/badge/ARM64-native-0078D4?style=flat-square&logo=arm&logoColor=white" alt="Windows on ARM64 native" />
    <img src="https://img.shields.io/badge/C%2B%2B20-WinUI%203-5C2D91?style=flat-square&logo=cplusplus&logoColor=white" alt="C++20 WinUI 3" />
    <img src="https://img.shields.io/badge/libmpv-libplacebo-2EA44F?style=flat-square" alt="libmpv libplacebo" />
    <br />
    <img src="https://img.shields.io/badge/NVIDIA-RTX%20VSR%20%2B%20HDR-76B900?style=flat-square&logo=nvidia&logoColor=white" alt="NVIDIA RTX VSR and HDR" />
    <img src="https://img.shields.io/badge/local%20AI-no%20API%20keys-6E40C9?style=flat-square" alt="Local AI without API keys" />
    <img src="https://img.shields.io/badge/telemetry-none-2EA44F?style=flat-square" alt="No telemetry" />
    <img src="https://img.shields.io/badge/ads-none-2EA44F?style=flat-square" alt="No ads" />
    <a href="https://github.com/msmr14/lightgate-player/attestations"><img src="https://img.shields.io/badge/SLSA-attested-2EA44F?style=flat-square&logo=github&logoColor=white" alt="SLSA build provenance attested" /></a>
    <img src="https://img.shields.io/badge/languages-8-0078D4?style=flat-square" alt="8 languages" />
    <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-444?style=flat-square" alt="GPL-3.0" /></a>
  </p>
  <p>
    <a href="#install">Install</a> &middot;
    <a href="#shortcuts">Shortcuts</a> &middot;
    <a href="#build">Build</a> &middot;
    <a href="CHANGELOG.md">Changelog</a> &middot;
    <a href="SECURITY.md">Security</a> &middot;
    <a href="#support">Support</a>
  </p>
</div>

<p align="center">
  <img src="docs/media/hero.png" alt="MPC-HC Win11 auto-fit borderless playback window with floating Acrylic dock and chapter markers" width="100%" />
</p>

<p align="center">
  <sub><b>Open source (GPL-3.0)</b> &middot; No telemetry &middot; No ads &middot; No account or API keys &middot; Local-first &middot; SHA256 verified builds</sub>
</p>

## Why MPC-HC Win11

| | |
| :--- | :--- |
| **Open source** | Full [GPL-3.0](LICENSE) source code, reproducible GitHub Actions CI, and SLSA build provenance. |
| **No telemetry, no ads** | Zero analytics, crash uploads, tracking beacons, banners, or upsells. |
| **Private and local-first** | Config, history, and optional AI subtitles stay on your PC. No sign-in or cloud API keys required. |
| **Hardened binaries** | Compiled with CFG, CET shadow stack compatibility, `/sdl`, ASLR, DEP, and `/GS`, with per-file `manifest-sha256.json`. |

## Side by side

<p align="center">
  <img src="docs/media/compare.png" alt="Comparison of Classic MPC-HC Win32 and MPC-HC Win11 WinUI 3" width="100%" />
</p>

| | Classic MPC-HC (Win32) | MPC-HC Win11 (WinUI 3) |
| :--- | :--- | :--- |
| **Window** | Title bar, persistent menu bar, status bar | Borderless Mica Alt, optional legacy menu (`Ctrl+0`) |
| **Controls** | Fixed opaque toolbar | Floating Acrylic dock with auto-hide and chapter markers |
| **Video** | DirectShow / EVR / external renderer | `libmpv` + `libplacebo` (`vo=gpu-next`, D3D11 composition) |
| **Upscaling** | External setup required | Built-in NVIDIA RTX VSR (`V` toggle) and optional True HDR (`Options -> Video`) |
| **Settings** | Nested Win32 property tree | 9 flat `NavigationView` pages, 149 controls, sidebar search |

## Auto-fit borderless

<p align="center">
  <img src="docs/media/borderless.png" alt="Comparison of fixed 16:9 letterboxed window vs auto-fit borderless 2.39:1 window" width="100%" />
</p>

On open, the window resizes to match the video's exact aspect ratio with zero black bars and floats the controls over the frame. Toggle it under `Options -> General -> Fit window to video aspect ratio` (on by default).

## Overview

<p align="center">
  <img src="docs/media/tour.gif" alt="MPC-HC Win11 overview cycling through playback, subtitles, chapter picker, Display Stats OSD, and playlist" width="100%" />
</p>

<p align="center">
  <sub>Footage: <i>Sintel</i> &copy; Blender Foundation (<a href="https://www.sintel.org">sintel.org</a>, CC BY 3.0).</sub>
</p>

## Chapters, tracks, and playlist

<p align="center">
  <img src="docs/media/menus-grid.png" alt="Chapter Picker flyout and Playlist sidebar" width="100%" />
</p>

Click the current chapter label in the dock to jump to any chapter. Seekbar markers hide under the thumb while scrubbing. Toggle the playlist sidebar with `Ctrl+7`, and switch audio, video, or subtitle tracks from the dock menu.

## Rendering and stats

<p align="center">
  <img src="docs/media/stats-osd.png" alt="Display Stats OSD showing libmpv gpu-next, d3d11va, and active NVIDIA RTX VSR" width="100%" />
</p>

Press `Ctrl+J` to cycle the Display Stats overlay (Off / Full / Compact). Video decodes via zero-copy `d3d11va` into a D3D11 `SwapChainPanel`. NVIDIA GPUs are detected automatically for RTX VSR (`d3d11vpp`) and optional True HDR; other GPUs bypass VSR filters.

## Subtitles and local AI

<p align="center">
  <img src="docs/media/subtitles.png" alt="Subtitle rendering during playback" width="100%" />
</p>

Dual subtitles, styling, codepage selection, and delay controls are built in. Press `Ctrl+Shift+S` to run the optional local AI pipeline:

| Stage | Local backend | Default storage |
| :--- | :--- | :--- |
| **Speech to text** | `onnx-asr` FP16 CUDA (`sherpa-onnx` INT8 CPU fallback + Silero VAD) | `%LOCALAPPDATA%\MpcWin11\ai\cache\` |
| **Translation** | `Hy-MT2-1.8B` (`Q4_K_M` GGUF) | Same cache (skipped when source matches target) |
| **Chapters & skip** | `Qwen3.5-4B` (`Q4_K_M` GGUF) + keyframe `blackdetect` | Loaded as seekbar markers |

No API keys are required. Sidecar files stay in app data unless **Save AI files beside video** is enabled (or **Transcript export folder** is set for transcripts).

## Options

<p align="center">
  <img src="docs/media/options-grid.png" alt="Four Options pages: Video, AI Tools, Appearance, and Playback" width="100%" />
</p>

Press `O` to open **General**, **Appearance**, **Playback**, **Video**, **Audio**, **Subtitles**, **AI Tools**, **Input**, and **Advanced**. 149 live Options controls (161 persisted JSON fields), searchable from the sidebar, localized in 8 languages (`en`, `ru`, `uk`, `de`, `fr`, `es`, `zh`, `ja`), and saved as atomic JSON with Import/Export.

## Install

**WinGet** (Windows 11 x64 / ARM64):
```powershell
winget install msmr14.LightgatePlayer
```

**Scoop** (portable):
```powershell
scoop install https://raw.githubusercontent.com/msmr14/lightgate-player/main/bucket/lightgate-player.json
```

**Manual download** from [Releases](https://github.com/msmr14/lightgate-player/releases/latest):
1. Choose either:
   - **Installer:** `MpcWin11-v*-Setup-x64.exe` or `MpcWin11-v*-Setup-arm64.exe` (per-user by default)
   - **Portable:** `MpcWin11-v*-win-x64.zip` or `MpcWin11-v*-win-arm64.zip` (extract to any folder and run `MpcWin11.exe`)
2. Run `MpcWin11.exe`.
   - Windows 11 x64 or ARM64 (Snapdragon X / Copilot+ PC). Windows App SDK, VC++ 2022 CRT, and architecture-matched `libmpv-2.dll` (generic x64 without AVX2, or native ARM64) are bundled in CI releases.
   - *ARM64 note:* built and headless smoke-tested on native `windows-11-arm` CI runners. Hardware `d3d11va` playback on Snapdragon X devices is still pending community confirmation; NVIDIA RTX VSR/HDR are skipped automatically on non-NVIDIA GPUs, and local AI runs on CPU (`sherpa-onnx` INT8).
   - Current releases are unsigned; if Windows SmartScreen appears, verify the SHA256 against the release `.sha256` file, then select **More info -> Run anyway**.
3. *(Optional)* Register in **Open with** (no admin required) via `Options -> General` (22 video, audio, and playlist extensions by default), or via CLI (18 video/audio extensions; add `-IncludePlaylists` or `-IncludeSubtitles` as needed):
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\scripts\register-open-with.ps1 -ExePath .\MpcWin11.exe
   ```
4. *(Optional)* Create an empty `portable.flag` beside `MpcWin11.exe` for portable config. For local AI (`Ctrl+Shift+S`), install Python 3.10+ and `ffmpeg` in `PATH`, then use `Options -> AI Tools`.

## Shortcuts

| Key | Action | Key | Action |
| :--- | :--- | :--- | :--- |
| `Space` / Click | Play / Pause | `Ctrl+J` | Display Stats OSD |
| `F` / `Alt+Enter` / DblClick | Fullscreen | `V` | Toggle RTX VSR |
| `Left` / `Right` | Seek (-/+ step) | `Ctrl+Shift+S` | Local AI pipeline |
| `Shift+Left` / `Right` | Fine seek (-/+ small step, default 1s) | `A` / `S` / `W` | Audio / Subtitles / Toggle subs |
| `Ctrl+Left` / `Right` | Frame step | `F1` / `F2` | Subtitle delay (-/+ 100ms) |
| `Up` / `Down` / Wheel | Volume | `-` / `+` | Audio delay (-/+ 50ms) |
| `Ctrl+Up` / `Down` | Speed (+/- 0.25x, configurable) | `[` / `]` / `\` | A-B loop |
| `Backspace` | Reset speed (1.0x) | `Ctrl+G` | Go to timestamp |
| `Alt+I` / `F5` | Save screenshot (`F5` fixed) | `Ctrl+7` / `Ctrl+0` | Playlist / Legacy menu |
| `Ctrl+A` | Always on top | `O` | Options |

## Build

Requires Windows 11 (x64 or ARM64), Visual Studio 2022 Build Tools (`VCTools`), Windows 11 SDK `10.0.26100.0`, and 7-Zip.

```powershell
git clone https://github.com/msmr14/lightgate-player.git
cd lightgate-player
powershell -ExecutionPolicy Bypass -File .\scripts\fetch-libmpv.ps1 -Arch x64 # or -Arch arm64
msbuild .\MpcWin11.sln -t:Restore -p:Configuration=Release -p:Platform=x64 # or ARM64
msbuild .\MpcWin11.vcxproj /p:Configuration=Release /p:Platform=x64 /p:MPC_HAS_LIBMPV=1 /m
```

## Contributors

<table>
  <tr>
    <td align="center">
      <a href="https://github.com/msmr14"><b>@msmr14</b></a><br />
      <sub>Creator, product direction, QA, releases</sub>
    </td>
    <td align="center">
      <a href="https://github.com/antigravity-google-bot"><b>@antigravity-google-bot</b></a><br />
      <sub>C++20 / WinUI 3, libmpv, RTX VSR, local AI pipeline</sub>
    </td>
  </tr>
</table>

<details>
<summary><b>Privacy, signing, security, and license</b></summary>

- **Telemetry:** none. No analytics, crash uploads, or filenames leave your PC.
- **Updates (optional):** once per UTC day (plus manual checks) when enabled (`Options -> General`), sends HTTPS GET requests to `api.github.com` for `lightgate-player`, `libmpv`, and `clsid2/mpc-hc`; downloaded update archives are verified with BCrypt SHA256.
- **Local AI (opt-in):** network requests occur only when running setup/generation via `scripts/ai_pipeline.py`. Model and `llama.cpp` downloads are HTTPS-only and SHA256-verified; `--setup-only` installs Python packages with `pip install --require-hashes --no-deps` from `scripts/requirements-ai-*.txt`.
- **yt-dlp streaming (opt-in):** disabled by default (`Options -> Advanced`); makes network requests only when enabled for stream URLs.
- **Security:** explicit `CFG`, `CETCompat`, and `/sdl` flags in `MpcWin11.vcxproj`, plus MSVC x64 Release defaults (`ASLR`, `DEP`, `/GS`). Report vulnerabilities privately via [SECURITY.md](SECURITY.md).
- **Code signing:** free code signing requested from [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/) (pending approval; current releases are unsigned). See [CODE_SIGNING_POLICY.md](CODE_SIGNING_POLICY.md).
- **License:** [GNU GPL v3.0](LICENSE). Third-party notices and `libmpv-2.dll` corresponding source links are in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
- **Disclaimer:** unofficial project, not affiliated with `clsid2/mpc-hc` or the original MPC-HC team.

</details>

<a id="support"></a>
<details>
<summary><sub>Support development (optional)</sub></summary>

<sub>Free and open source forever. If you want to help cover development time:</sub>

- <sub><b>Boosty:</b> <a href="https://boosty.to/n300l/donate">boosty.to/n300l/donate</a></sub>
- <sub><b>Tribute:</b> <a href="https://web.tribute.tg/d/SsO">web.tribute.tg/d/SsO</a> &middot; <a href="https://t.me/tribute/app?startapp=dSsO">Telegram</a></sub>
- <sub><b>USDT (BEP20):</b> <code>0xb9e67030ab0f38d1d88e4eaa605fb2acf0aa0ba3</code></sub>
- <sub><b>USDT (TRC20):</b> <code>TQ4RwzWxs4kD6WXFgJkejRMSeAPsGUTv44</code></sub>
- <sub><b>USDC (SOL):</b> <code>7SjWhmXyAQ2xVxB3BNuxHk1mQW8P5dg3aXVtr1eyT6qF</code></sub>
- <sub><b>LTC:</b> <code>LRBmSE6GuURdMJzTB971BAz4Z8Z9UXnPbF</code></sub>

</details>
