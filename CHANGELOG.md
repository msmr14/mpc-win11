# Changelog

All notable changes to Lightgate Player (`msmr14/lightgate-player`, formerly `mpc-win11`) are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [v1.1.1] - 2026-12-26

### Changed
- **Original app icon (`Assets/app.ico`, `Assets/app.png`, `Assets/Store/*`)**: replaced the `321` clapperboard icon with an original Lightgate Player Fluent geometric mark (removes visual confusion with classic MPC-HC).
- **Packaging & distribution**: added Scoop manifest (`bucket/lightgate-player.json`), updated `README.md` with `winget` / `scoop` install commands and accurate `--require-hashes` documentation, and merged Dependabot GitHub Actions updates (#1-#5).

## [v1.1.0] - 2026-12-26

### Fixed
- **Hotkey overrides (`src/core/CommandDispatcher.*`, `src/ui/MainWindow.xaml.cpp`)**: clearing or remapping a `CommandDispatcher` hotkey in Options now blocks fallthrough into the legacy hardcoded `switch` in `RootGrid_KeyDown`.
- **Playlist drag-reorder & formats (`src/core/PlaylistManager.*`, `src/ui/MainWindow.xaml.cpp`)**: wired `PlaylistListView.DragItemsCompleted` to `PlaylistManager::ApplyPermutation`, added `.pls` and `.xspf` parsers, UTF-16 LE/BE + BOM + Windows-1251/ACP fallback, relative path resolution, and shuffle history for `Previous()`. Expanded `OpenFile_Click` and `OpenFolder_Click` to all 36 supported video/audio/playlist extensions with case-insensitive matching.
- **GPU recovery & live theme tracking (`src/playback/MpvBackend.*`, `src/ui/MainWindow.xaml.*`)**: added `DXGI_ERROR_DEVICE_REMOVED`/`DEVICE_RESET`/TDR auto-recovery (rate-limited fallback `d3d11va` -> `d3d11va-copy` -> `no` with `@vsr` cleanup), excluded legacy non-RTX GPUs (GTX 10xx/16xx/MX/Quadro P/M/K) from default VSR detection, and subscribed `UISettings::ColorValuesChanged` for live System theme updates.
- **Crash-safe minidumps (`src/core/Logger.cpp`)**: removed `std::mutex` lock and heap allocations inside SEH `WriteCrashMinidump()` using a lock-free static path buffer.
- **AI pipeline supply chain & ARM64 (`scripts/ai_pipeline.py`, `scripts/requirements-ai-*.txt`)**: replaced `nvidia-cudnn-cu12` with `nvidia-cudnn-cu13==9.29.0.40` matching `onnxruntime-gpu==1.32.0` (CUDA 13.5), enforced `pip install --require-hashes --no-deps` using SHA256-pinned requirements files, added native Windows ARM64 pinned `llama.cpp` `b13335` archives (`cpu`/`vulkan`/`cuda`/`cudart`), skipped x64 CUDA ASR downloads on ARM64, and avoided the Microsoft Store `python.exe` stub when launching from `MainWindow`.
- **Repository & packaging hygiene**: renamed repository to `msmr14/lightgate-player`, aligned `Directory.Build.props` `WindowsTargetPlatformMinVersion` to `10.0.19041.0`, removed stale `Release-v26` default paths, and mirrored `shinchiro/mpv-winbuild-cmake` `20261210` build definitions under release tag `libmpv-source-20261210` (GPL-3.0 Sec. 6(d)).

## [v1.0.9] - 2026-12-26

### Fixed
- **Critical AI pipeline crash (`scripts/ai_pipeline.py`)**: removed stray `url`/`label` check in `run_llama_with_fallback()` that caused `NameError` on every translation, chapter, and skip run. Added regression tests (`tests/test_ai_pipeline.py`).
- **Display Stats OSD (`src/playback/MpvBackend.cpp`)**: parsed `vf` via `MPV_FORMAT_NODE` instead of length-prefixed `mpv_get_property_string()` (fixes `%4%1.50`), added `packet-video-bitrate`/`packet-audio-bitrate` fallback for `0 kbps`, replaced substring `"nvidia"` detection with exact `d3d11vpp`/`scaling-mode=nvidia` node matching, kept `:format=bgra` with `nvidia-true-hdr=yes`, checked `mpv_command()` return code, and switched to locale-classic numeric formatting.
- **MSIX / Microsoft Store isolation**: runtime `GetCurrentPackageFullName()` detection disables self-update checks and `StageAndLaunchUpdate()` in Store packages (Policy `10.2.2`), routes storage to `ApplicationData.LocalFolder`, disables HKCU `RegisterOpenWithAction`, strips `apply-update.ps1`/`register-open-with.ps1` from MSIX in `scripts/build-msix.ps1`, and expands `Package.appxmanifest` to all 29 supported media/playlist/subtitle extensions.
- **Safety & core bugs**: fixed raw `[this, urlBox]` capture in `OpenUrl_Click` -> `get_weak()`, stopped `m_seekDebounceTimer` in `OnWindowClosed`, multi-select deletion in `PlaylistRemove_Click`, deterministic oldest-timestamp eviction in `SettingsStore::SetSavedPosition`, `Updater.cpp` HTTPS redirect downgrade guard + GitHub host allowlist + pinned `20261210` baseline + `System32` PowerShell resolution, and `Logger.cpp` redacted paths + 3-dump cap + `TerminateProcess` timeout on `tar.exe`.
- **AI pipeline hardening**: stopped downloading 1.46 GB FP16 CUDA ASR model on `vulkan` mode, restricted `--spec-type draft-mtp` to `cuda`, added `CREATE_NO_WINDOW` on `ffprobe`/`ffmpeg`, enforced HTTPS after redirects in `download_file`, stopped trusting unhashed existing `llama-server.exe`, and guarded empty `ch_segments` in `generate_chapters_fast`.

### Changed & Legal
- **Rebranded visible UI & metadata to `Lightgate Player`** (`MainWindow.xaml`, `SettingsWindow.xaml`, `app.rc`, `ScreenshotTemplate`, `About` dialog, `Logger`, `SettingsWindow` Open With strings).
- **GPL-3.0 & license compliance**: upgraded `About` dialog with copyright notice, no-warranty disclaimer, `LICENSE`, `THIRD_PARTY_NOTICES.txt`, `PRIVACY.md`, and exact `Corresponding Source` tag URL. Removed geo-restricted `HY-MT1.5` (Tencent Hunyuan Community License) from `HYMT_URLS` fallback (Apache-2.0 `Hy-MT2-1.8B` only).
- Updated `PRIVACY.md` (honest default auto-update disclosure, `yt-dlp` cookies, `ai_pipeline.log`, `crash_*.dmp`, third-party IP recipients, rights/contact; now bundled in CI releases), `THIRD_PARTY_NOTICES.txt` (Windows App SDK NuGet terms, `libmpv` `GPL-3.0-or-later`, proprietary NVIDIA CUDA/cuDNN EULAs, CC-BY-4.0 Parakeet + CC-BY-3.0 Sintel modifications/links, honest AI-generated icon statement), `SECURITY.md` (`v1.0.9`), and `CODE_SIGNING_POLICY.md`.

## [v1.0.8] - 2026-12-26

### Added
- **Native Windows 11 ARM64 support** (`Release|ARM64`, built and headless smoke-tested on native `windows-11-arm` CI hardware):
  - Releases now include both `x64` and `arm64` portable ZIP archives and Inno Setup installers (`MpcWin11-v1.0.8-win-arm64.zip`, `MpcWin11-v1.0.8-Setup-arm64.exe`).
  - `scripts/fetch-libmpv.ps1 -Arch arm64` fetches the pinned `mpv-dev-aarch64-20261210-git-afd386480c.7z` archive with SHA256 verification, PE machine header check (`0xAA64`), and `/machine:ARM64` import library generation.
  - `src/core/Updater.cpp` selects architecture-matched `win-arm64` app updates and `mpv-dev-aarch64-` `libmpv` updates under `_M_ARM64`.
  - `MpcWin11.sln`, `MpcWin11.vcxproj`, `installer/MpcWin11.iss`, and `.github/workflows/build.yml` all support dual-architecture builds with app-local VC++ 2022 CRT bundling and SLSA provenance.
  - *Note:* NVIDIA RTX VSR/HDR are skipped automatically on non-NVIDIA GPUs; local AI runs on CPU (`sherpa-onnx` INT8). Hardware `d3d11va` testing on Snapdragon X devices is welcome via GitHub Issues.

### Changed
- Updated `README.md` badges (`Windows 11 x64 | ARM64`, live CI build status, downloads, RTX VSR/HDR, telemetry/ads none, 8 languages) and Install/Build instructions for both architectures.

## [v1.0.7] - 2026-12-26

### Added
- **Security & supply-chain hardening**:
  - Added `SECURITY.md`, `.github/dependabot.yml`, SHA-pinned all GitHub Actions, per-file `manifest-sha256.json` inventory inside release archives, and SLSA build provenance (`actions/attest-build-provenance`).
  - Hardened `WM_COPYDATA` (length limit, control-char rejection, URL scheme allowlist), `input-ipc-server` pipe confinement, `CustomVideoFilter`/`CustomAudioFilter` input validation, `taskkill.exe`/`tar.exe` resolution via `GetSystemDirectoryW`, and HTTPS-only + blocked device/FIFO tar extraction in `scripts/ai_pipeline.py`.
- **Production hardening & diagnostics**:
  - Enabled `ControlFlowGuard=Guard` and `CETCompat=true` (`Release|x64`), SEH crash minidumps (`crash_*.dmp`), and sanitized Diagnostics ZIP export (`Options -> Advanced`).
  - Added `tests/test_ai_pipeline.py`, `tests/test_core.cpp`, CI headless smoke test of the packaged binary, Inno Setup installer (`installer/MpcWin11.iss`), and WinGet manifests (`installer/winget/msmr14.MpcWin11/`).
- **Full 8-language localization**: translated `uk`, `de`, `fr`, `es`, `zh`, and `ja` (`728/728` keys each alongside `en` and `ru`).

### Changed
- Redesigned `README.md` with fresh *Sintel* (CC BY 3.0) screenshots including auto-fit borderless comparison, interactive tour GIF, Chapter Picker, Playlist, Display Stats OSD, and 4-page Options grid.
- Clarified open-source, no-telemetry, no-ads, local-first principles and added optional collapsed developer support links.

### Fixed
- Fixed `printf --` flag parsing in `.github/workflows/build.yml` release notes step.
- Updated repository metadata and `README.md` to reflect accurate `149` Options controls (`161` persisted JSON fields), SignPath pending status, `sherpa-onnx` INT8 CPU fallback, `Ctrl+Up/Down` speed signs, and `msbuild -t:Restore` build step.

## [v1.0.6] - 2026-12-25

### Added
- **Full `clsid2/mpc-hc` settings parity (161 live-wired settings across 9 flat Options pages with `AutoSuggestBox` EN/RU search)**:
  - **Audio**: live WASAPI output device picker (`audio-device`, persisted from both Settings and Dock menu) and bitstream passthrough toggles (`AC3`, `E-AC3`, `DTS`, `DTS-HD`, `TrueHD` via `audio-spdif`).
  - **Playback**: after-playback actions (next file in folder, close file, exit player, sleep PC, shut down PC with 30s grace), fullscreen target monitor picker, display refresh-rate matching (`CDS_FULLSCREEN` with restore), and screenshot filename template (`%F`, `%Y`, `%m`, `%d`, `%H`, `%M`, `%S`, `%P`, `%n`).
  - **Video**: HDR passthrough (`target-colorspace-hint`) and SDR target peak brightness (`target-peak`, 0=auto or 100-2000 nits).
  - **Subtitles**: text color, opaque background box/color, fallback encoding (`cp1251`, `utf-8`, `cp1252`, etc.), and dual subtitles (`secondary-sid` auto-pick by preferred language + quick submenu).
  - **Input**: live `CommandDispatcher` hotkey routing, interactive key-capture remapping dialog for all 49 commands, plus `Shift+Wheel` and mouse side buttons (`X1`/`X2`).
  - **General**: grouped file associations (video, audio, playlists, subtitles) with selective cleanup + Windows Default Apps link (`ms-settings:defaultapps`).
  - **Advanced**: opt-in `yt-dlp` streaming settings (max quality, browser cookies allowlist, validated proxy URL) and native JSON settings Export/Import.
- **Local zero-API Skip Intro/Sponsor/Outro/Recap detection** with floating `SkipSegmentButton` and per-type Auto-Skip toggles (`AiAutoSkipIntro/Sponsor/Outro/Recap`).
- **Clickable native chapter picker button (`CurrentChapterButton`)** replacing the static chapter text slot inside the single-row floating Acrylic dock (zero seekbar jitter, 1-click jump menu with active checkmark, stays visible before the first chapter).

### Changed
- Upgraded floating transport dock sizing, translucent `DockAcrylicBrush` (`Opacity=0.90` Dark / `0.92` Light), `SubtleButtonStyle` buttons, native `ProgressRing` buffering indicator, and `ThemeShadow` depth on all floating overlays.
- **AI pipeline (`scripts/ai_pipeline.py`)**:
  - Faster FP16 CUDA inference (`cudnn_conv_algo_search="HEURISTIC"`, `--spec-draft-n-max 5`, translate batch `64`, `cache_prompt: True`).
  - Grounded chapters & skips: prefers full embedded text subtitles when available (avoiding ASR typos), runs ~1.4s keyframe-only `blackdetect` for exact `INTRO`/`OUTRO` bounds, splits at real silence gaps (recursive split `>180s`), uses `llama-server -c 8192`, and labels sequential blocks `B01..Bxx` (`temperature=0.0`) so timestamps never fall mid-scene.

### Fixed
- Prevented `m_seekDebounceTimer` from ending a drag while `VK_LBUTTON` is still held down, cleared stale `m_pendingSeekTarget` before immediate UI updates in `CompleteSeekDrag()` and `SeekByDelta()`, widened settle tolerance for large MKV files (`1800ms`, `2.5s`), and formatted `MpvBackend::Seek()` timestamps with `std::locale::classic()`.
- Trimmed chapter seekbar ticks to `2x4` flush with the track and hid ticks within `13 px` of the slider thumb (`UpdateChapterTickOcclusion`).
- Exact seeking (`exact=true`) when clicking a chapter item from the menu, and keeping `CurrentChapterButton` visible before the first chapter.

## [v1.0.5] - 2026-12-25

### Legal & Compliance
- Replaced 13-line `LICENSE` stub with the full verbatim **GNU General Public License v3.0** text (`34,674` bytes, SPDX `GPL-3.0-only`) bundled inside the release ZIP.
- Updated `THIRD_PARTY_NOTICES.txt` with exact **Corresponding Source** links and SHA256 for the pinned `libmpv-2.dll` (`shinchiro/mpv-winbuild-cmake` tag `20261210`), GPL-3.0 Section 1 `System Libraries` notice for Microsoft VC++ 2022 CRT, exact AI model cards, and author ownership notice for `Assets/app.ico`.
- Added [CODE_SIGNING_POLICY.md](CODE_SIGNING_POLICY.md) in preparation for SignPath Foundation open-source code signing.
- Added unofficial/independent project disclaimer and **Privacy & Network Disclosure** to `README.md`.

## [v1.0.4] - 2026-12-25

### Added
- **App-local VC++ 2022 x64 CRT DLLs** bundled in portable ZIP (`vcruntime140.dll`, `vcruntime140_1.dll`, `msvcp140.dll`, and companion runtime DLLs) so fresh Windows 11 machines launch without installing a separate VC++ Redistributable.
- **Complete PE `VERSIONINFO` metadata** (`1.0.4.0`, product name, description, copyright) in `app.rc` and synchronized `app.manifest` (`1.0.4.0`).
- **Optional Authenticode code-signing** step in CI (`signtool.exe`) activated automatically when `SIGNING_CERT_PFX_BASE64` and `SIGNING_CERT_PASSWORD` repository secrets are configured.
- **CI payload completeness & metadata verification**: fails build if `VERSIONINFO`, `libmpv-2.dll` linkage, VC++ CRT DLLs, `LICENSE`, `THIRD_PARTY_NOTICES.txt`, or `scripts/*.{py,ps1}` are missing; strips `__pycache__` and `*.pyc`.

### Fixed
- Bundled `scripts/register-open-with.ps1` in both MSBuild output (`MpcWin11.vcxproj`) and release ZIP so the README registration command works out of the box.
- Updated `THIRD_PARTY_NOTICES.txt` with `onnx-asr`, `onnxruntime-gpu`, and Microsoft VC++ Runtime CRT notices.
- Added honest Windows SmartScreen, SHA256 verification, and system requirement notes to `README.md` and release notes.

## [v1.0.3] - 2026-12-25

### Added
- **Auto-fit borderless window to video aspect ratio** (enabled by default): automatically resizes the floating Win11 window to match each video's display dimensions (`dwidth x dheight`, accounting for SAR/PAR and rotation) with zero black bars, preserving approximate visual area and keeping the window centered within the monitor work area.
- New setting **Options -> Player -> General -> Fit window to video aspect ratio** (`autoFitWindowToVideo`, EN/RU localized). Also re-fits cleanly when stream aspect ratio changes (for example after rotating video) or when toggled on during playback.
- Added `CHANGELOG.md` and updated GitHub Actions release workflow to publish structured release notes extracted directly from `CHANGELOG.md`.

### Changed
- Updated `README.md` install instructions and specs to match the current release (FP16 CUDA AI pipeline, hidden AI cache, native auto-updater, and auto-fit borderless window).

## [v1.0.2] - 2026-12-25

### Added
- **Native auto-updater** (`src/core/Updater.{h,cpp}`, `scripts/apply-update.ps1`): WinHTTP (TLS 1.2+, blocks HTTPS->HTTP downgrade) + BCrypt SHA256 verification. Tracks `msmr14/mpc-win11` self-updates, generic x64 `libmpv` builds (`shinchiro/mpv-winbuild-cmake`), and upstream `clsid2/mpc-hc` releases (baseline `2.8.7`).
- **Hidden AI media cache**: generated `.srt`, translated subtitles, chapters, and transcripts now save to `%LOCALAPPDATA%\MpcWin11\ai\cache\<fnv1a64>\` by default instead of cluttering video folders. Added **Save files beside video** toggle (`aiSaveFilesBesideMedia`, default `false`).
- **GitHub Actions auto-release**: tag pushes (`v*`) build with `MPC_HAS_LIBMPV=1`, verify `libmpv-2.dll` linkage, package a clean portable ZIP (no PDB/LIB/EXP) with SHA256 checksum, and publish the release via a least-privilege `release` job.
- **Persistent logging**: added structured file logger (`src/core/Logger.{h,cpp}`) and unhandled exception reporting.

### Performance
- **114x-152x faster AI ASR**: replaced `sherpa-onnx` INT8 CPU/CUDA path with custom batched-TDT FP16 CUDA (`onnx-asr` + `onnxruntime-gpu`, `enc_bs=15, dec_bs=30`, vectorized NumPy decoder, overlapped `ffmpeg -ss` producer thread). Benchmarked 315x RT on 600s clip (1.904s) and 235x RT on full 46-min video (11.7s ASR, 25.43s total with 10 chapters).
- **2.9x faster AI chapters**: `llama-server.exe` CUDA 13.5 with Flash Attention and native MTP speculative decoding (`--spec-type draft-mtp --spec-draft-n-max 3`), fallback chain `cuda+mtp -> cuda -> vulkan -> cpu`.
- **Smooth seek and scrubbing**: switched live scrub preview to throttled keyframe seek (60ms, adaptive delta), paused playback during drag with audio muting, added `hr-seek-framedrop=yes` and `demuxer-seekable-cache=yes`, capped `time-pos` emission at 20 Hz, and added dirty-check caching for slider, chapter label, hover card, and taskbar progress.
- **Build and footprint optimization**: enabled MSVC speed optimization (`FavorSizeOrSpeed=Speed`, `InlineFunctionExpansion=AnySuitable`) and moved PDB output to intermediate dir (`-99 MB` in release folder, `-231 MB` private memory in video playback test).

### Fixed
- Skipped redundant AI subtitle translation when detected source language matches `--target-lang` (`detect_text_language()`), eliminating duplicate `subtitles.ai.ru.srt` tracks.
- Reverted dock eyebrow layout back to a compact single-row `TransportDock`, fixed `CurrentChapterText` width (`160px`, ellipsis, tabular numerals) to prevent seekbar jitter, and fixed `SeekHoverCard` clipping offset.
- Fixed chapter/AI sidecar auto-loading, live playback position persistence, and cursor auto-hide reliability.
- Completed EN/RU settings localization, reorganized Settings pages, removed dead non-functional controls and empty DVD page.

## [v1.0.1] - 2026-12-23

### Security & Stability
- Fixed `IDXGISwapChain*` ownership across the mpv event thread and UI thread (`AddRef` transfer, safe detach handling).
- Hardened `scripts/ai_pipeline.py`: pinned artifact downloads, safe tar/zip extraction (Zip-Slip protection), proper `llama-server` cleanup, UTF-8 stdio pipes for Cyrillic paths, and non-destructive sidecar handling.
- Hardened `scripts/fetch-libmpv.ps1`: pinned generic x64 `libmpv` build (no AVX2 requirement) with SHA256 verification and PowerShell 5.1/7 compatibility.
- Fixed `SettingsStore` crash-safe atomic writes (`FlushFileBuffers` + `MOVEFILE_WRITE_THROUGH`).
- Fixed DXGI-based NVIDIA RTX VSR detection (removed unconditional forcing on non-NVIDIA GPUs).
- Fixed `SettingsWindow` Cancel/Reset semantics, Clear History synchronization, and exit sleep inhibition (`ES_CONTINUOUS`).

### Fixed
- Enabled `MPC_HAS_LIBMPV=1` in GitHub Actions CI with binary linkage verification.
- Fixed UTF-16 compilation (`/utf-8`) for non-ASCII localization strings.

## [v1.0.0] - 2026-12-15

### Added
- Initial public release of MPC-HC Win11: native Windows 11 WinUI 3 (C++20 / C++/WinRT) media player shell with `MicaBackdrop` and `AcrylicInAppFillColorDefaultBrush`.
- `libmpv` + `libplacebo` (`vo=gpu-next`, D3D11 composition `SwapChainPanel`) playback engine with WinRT `MediaPlayerElement` fallback.
- Native NVIDIA RTX Video Super Resolution (VSR) and optional RTX Video HDR support.
- 25-page native WinUI 3 Options dialog modeled on `clsid2/mpc-hc`, portable mode (`portable.flag`), and HKCU "Open with" registration.
- Windows 11 shell integration: SMTC, `ITaskbarList3` progress and thumbnail buttons, `WM_COPYDATA` single-instance support.
- On-device AI pipeline (`scripts/ai_pipeline.py`) for streaming ASR subtitles, translation, and chapter generation.
