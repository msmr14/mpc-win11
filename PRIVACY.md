# Privacy Policy - MPC-HC Win11

**Last updated:** 2026-12-26  
**Developer:** msmr14 (`steaveramires@gmail.com`)  
**Source code:** https://github.com/msmr14/mpc-win11

## 1. Summary

MPC-HC Win11 is a local-first desktop media player. It collects **no telemetry, analytics, advertising identifiers, or personal data**, and operates no developer-controlled backend servers.

## 2. Data Stored Locally on Your Device

The following files stay solely on your device (in `%LOCALAPPDATA%\MpcWin11\` or beside the executable when `portable.flag` is present):

- `settings.json` - player preferences, hotkeys, and UI options.
- `positions.json` - recently opened file paths and resume timestamps (can be disabled or cleared in `Options -> General`).
- `logs/mpc-win11.log` and optional `crash_*.dmp` - local diagnostic logs and crash minidumps; never uploaded automatically.
- `ai/cache/` - optional locally generated subtitles, translations, chapter markers, and transcripts (only if you trigger the AI feature).

## 3. Optional Network Requests

No network traffic occurs unless you explicitly enable or trigger one of the following features:

- **Update checks (optional, `Options -> General`):** sends HTTPS GET requests to `api.github.com` at most once per UTC day (plus manual checks) to check releases of `msmr14/mpc-win11`, `shinchiro/mpv-winbuild-cmake`, and `clsid2/mpc-hc`. Downloaded update archives are verified with BCrypt SHA256.
- **Local AI setup & generation (opt-in, `Ctrl+Shift+S` / `Options -> AI Tools`):** downloads open-source models and binaries over HTTPS from GitHub, Hugging Face, and PyPI only when initiated by you. Media audio and text are processed locally on your PC and are never sent to any cloud AI API.
- **Stream URL playback / `yt-dlp` (opt-in, disabled by default in `Options -> Advanced`):** connects to the media URL you choose to open.

## 4. Third-Party Sharing

MPC-HC Win11 does **not** sell, rent, share, or transmit your personal information, viewing history, or filenames to any third party.

## 5. Contact & Data Removal

Uninstall the app and delete `%LOCALAPPDATA%\MpcWin11\` to remove all local data. For privacy questions, contact `steaveramires@gmail.com` or open an issue at https://github.com/msmr14/mpc-win11/issues.
