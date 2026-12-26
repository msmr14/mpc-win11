# Privacy Policy - Lightgate Player (formerly MPC-HC Win11)

**Last updated:** 2026-12-26  
**Controller / Developer:** msmr14 (`steaveramires@gmail.com`)  
**Source code:** https://github.com/msmr14/lightgate-player

## 1. Summary

Lightgate Player is a local-first Windows 11 media player. It collects **no telemetry, analytics, advertising identifiers, or account data**, and operates no developer-controlled backend servers.

## 2. Data Stored Locally on Your Device

All data stays on your device (in `ApplicationData.LocalFolder` for the Microsoft Store MSIX build, `%LOCALAPPDATA%\MpcWin11\` for standard desktop installs, or beside the executable when `portable.flag` is present):

- `settings.json` - player preferences, hotkeys, and UI options.
- `positions.json` - recently opened file paths and resume timestamps (can be disabled or cleared in `Options -> General`).
- `logs/mpc-win11.log` and `ai/logs/ai_pipeline.log` - local diagnostic logs that may contain local media file paths or URLs; never uploaded automatically.
- `crash_*.dmp` - local SEH crash minidumps (`MiniDumpNormal | MiniDumpWithThreadInfo`), which may contain stack/memory fragments and file paths; never uploaded automatically.
- `ai/cache/` - optional locally generated subtitles, translations, chapter markers, and transcripts (created only if you trigger the AI feature).
- **Diagnostics ZIP export (manual):** triggered only by you in `Options -> Advanced`. Strips `ytDlpProxy`, `ipcPipeName`, `lastOpenDirectory`, `screenshotDirectory`, `aiTranscriptDirectory`, `activeShaderPreset`, and custom filter strings, and copies up to 3 most recent `.dmp` files. Review logs before sharing publicly.

## 3. Network Requests & Third-Party Recipients

- **Microsoft Store MSIX build:** automatic update checks are **disabled**. No network traffic occurs at startup.
- **Portable / installer desktop build (non-Store):** `AutoCheckUpdates` is enabled by default and sends an HTTPS GET request to `api.github.com` (GitHub / Microsoft, USA; User-Agent `LightgatePlayer-updater/1.0`, your IP address and timestamp) at most once per UTC day. Disable it in `Options -> General`. See https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement.
- **Local AI setup & generation (opt-in, `Ctrl+Shift+S` / `Options -> AI Tools`):** downloads open-source models and binaries over HTTPS from `github.com`, `huggingface.co`, and `pypi.org` (which receive your IP address) only when explicitly started by you. Media audio and text are processed strictly locally on your PC.
- **Stream URL playback / `yt-dlp` (opt-in, disabled by default in `Options -> Advanced`):** connects to the media URL you choose to open. If you explicitly configure **Cookies from browser** (`chrome`, `edge`, `firefox`, `brave`), `yt-dlp` reads session cookies from that browser and sends them to the target media site. Leave this option set to **None** if you do not want cookies read.

## 4. Third-Party Sharing & Retention

Lightgate Player does **not** sell, rent, or transmit your personal information, viewing history, or filenames to the developer or advertising networks. Local files persist until cleared by you or removed when uninstalling the app.

## 5. Your Rights, Data Removal & Contact

To remove all local data, uninstall the app and delete its local data folder (`%LOCALAPPDATA%\MpcWin11\` or the MSIX package folder). For privacy inquiries or rights requests (GDPR / CCPA / applicable local law), contact `steaveramires@gmail.com` or open an issue at https://github.com/msmr14/lightgate-player/issues.
