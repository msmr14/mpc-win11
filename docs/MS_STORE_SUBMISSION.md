# Microsoft Store Submission Guide (MSIX)

## 1. Pre-Submission Blockers & Legal Notes (Read First)

1. **Reserved Product Identity (Partner Center):**
   - **Store Name:** `Lightgate Player` (`9N76F4C5M38N`)
   - **Store URL:** `https://apps.microsoft.com/detail/9N76F4C5M38N`
   - **Package/Identity/Name:** `n300l.LightgatePlayer`
   - **Package/Identity/Publisher:** `CN=DE5C2C62-3601-470B-A33E-BA9F1697A08A`
   - **Package/Properties/PublisherDisplayName:** `n300l`
   - **PFN:** `n300l.LightgatePlayer_yzhxkephnyr2m`
   - Never put `MPC`, `MPC-HC`, `MPC-BE`, `VLC`, `PotPlayer`, or `mpv.net` in the Store title or Search Terms (Policy `10.1.1` / `10.1.3` / `11.2`).
   - Allowed factual mention in description body: `Powered by libmpv and libplacebo`.
2. **External Runtime Downloads (Policy 10.2.2 / 10.2.4 / 10.2.10):**
   - The optional `Ctrl+Shift+S` AI feature uses `scripts/ai_pipeline.py`, which requires user-installed Python 3.10+ and `ffmpeg` and downloads models / `llama-server.exe` / `pip` packages on demand.
   - Strict Store reviewers may reject runtime execution of `pip install` or downloaded `.exe` binaries. Disclose optional dependencies upfront in the Store description and Certification Notes (below), or disable the `--setup-only` button in a dedicated Store flavor if a reviewer flags Policy 10.2.2/10.2.10.
3. **GPL-3.0 Compliance:**
   - Selling your own GPL-3.0 app on the Microsoft Store is allowed (Microsoft reversed the 2022 ban).
   - Keep `LICENSE`, `THIRD_PARTY_NOTICES.txt`, and the exact matching GitHub release tag URL inside the package and in your Store support/website fields.
4. **Payouts Check:**
   - Before setting a paid price (`$2.99` - `$4.99`), verify your bank country is supported for payouts in Microsoft Partner Center (Russian bank accounts are currently unsupported).

## 2. Build the MSIX Package

Replace the identity values with the exact strings from **Partner Center -> Product management -> Product identity**:

```powershell
# x64
powershell -ExecutionPolicy Bypass -File .\scripts\build-msix.ps1 `
  -Arch x64 `
  -SourceDir .\build\x64\Release-v26 `
  -IdentityName "n300l.LightgatePlayer" `
  -Publisher "CN=DE5C2C62-3601-470B-A33E-BA9F1697A08A" `
  -PublisherDisplayName "n300l" `
  -Version "1.0.8.0" `
  -DisplayName "Lightgate Player"

# ARM64 (using extracted artifact from GitHub Actions)
powershell -ExecutionPolicy Bypass -File .\scripts\build-msix.ps1 `
  -Arch arm64 `
  -SourceDir .\extracted-arm64 `
  -IdentityName "n300l.LightgatePlayer" `
  -Publisher "CN=DE5C2C62-3601-470B-A33E-BA9F1697A08A" `
  -PublisherDisplayName "n300l" `
  -Version "1.0.8.0" `
  -DisplayName "Lightgate Player"
```

*Note: Microsoft Store automatically re-signs uploaded MSIX packages with Microsoft's certificate, removing Windows SmartScreen warnings on first run.*

## 3. Ready-to-Paste Store Listing Copy

- **Privacy Policy URL:** `https://raw.githubusercontent.com/msmr14/lightgate-player/main/PRIVACY.md`
- **Support / Source Code URL:** `https://github.com/msmr14/lightgate-player`
- **Screenshots to upload (`docs/media/`):**
  1. `hero.png` (auto-fit borderless playback)
  2. `borderless.png` (aspect-ratio comparison)
  3. `menus-grid.png` (Chapter Picker & Playlist)
  4. `stats-osd.png` (`libmpv` & RTX VSR stats overlay)
  5. `options-grid.png` (9-page WinUI 3 Options dialog)
- **Box Art:** `Assets/Store/BoxArt_300x300.png`

**Search Terms (Policy 10.1.3 compliant, 7 of 7):**
`video player`, `media player`, `4k hdr`, `mkv player`, `subtitles`, `arm64`, `rtx vsr`

**Short description:**
> Native Windows 11 WinUI 3 video player powered by libmpv and libplacebo with auto-fit borderless playback, RTX VSR/HDR, dual subtitles, and ARM64 support. No ads, no telemetry.

**Description (Policy 10.2.4 compliant):**
> Lightgate Player is a native, open-source Windows 11 media player built with WinUI 3, C++20, and libmpv + libplacebo (vo=gpu-next, D3D11 composition).
>
> Key features:
> - Auto-fit borderless window that snaps to the video aspect ratio with no black bars
> - Floating Acrylic controls with chapter markers, clickable chapter picker, and Playlist sidebar
> - Hardware decoding (d3d11va), automatic NVIDIA RTX Video Super Resolution (VSR) and optional True HDR
> - Dual subtitles, custom styling, codepage selection, and audio/video/subtitle track switching
> - 9 Options pages (149 controls) with sidebar search and 8 languages (EN, RU, UK, DE, FR, ES, ZH, JA)
> - Native Windows 11 ARM64 build included
> - Free, open source (GPL-3.0), zero telemetry, zero ads
>
> Optional AI Subtitles & Chapters note (Policy 10.2.4):
> Core video/audio playback works 100% offline with no extra software. The optional local AI subtitle, translation, and chapter generator (Ctrl+Shift+S) requires Python 3.10+ and ffmpeg installed by the user.

## 4. Partner Center Certification Notes (Copy-Paste)

> **Why `runFullTrust` is required:** This is a C++20 / WinUI 3 desktop media player linking native `libmpv-2.dll` (D3D11 composition swapchain) and requires standard user-level file access to open user-selected local video/audio files, external subtitle sidecars, playlists, and store local config in `%LOCALAPPDATA%\MpcWin11\`.
>
> **Core functionality & offline testing:** Open any `.mp4`/`.mkv`/`.avi`/`.mp3`/`.flac` file via drag-and-drop or File -> Open. Playback, subtitles, chapters, playlist, Display Stats OSD (`Ctrl+J`), and Options (`O`) operate completely offline with no accounts, API keys, or external downloads.
>
> **Optional features:**
> - Automatic update checks (`Options -> General`) query `api.github.com` at most once per UTC day and can be disabled.
> - Optional AI subtitle/chapter generation (`Ctrl+Shift+S`) runs only when explicitly invoked by the user and requires user-installed Python 3.10+ and `ffmpeg`.
> - Optional `yt-dlp` streaming is disabled by default (`Options -> Advanced`).
>
> **License:** Licensed under GNU GPL v3.0. Complete corresponding source code is included at https://github.com/msmr14/lightgate-player (matching release tag).
