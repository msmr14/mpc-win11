# Security Policy

## Supported Versions

| Version | Supported |
| :--- | :--- |
| `v1.1.1` (latest) | Yes |
| `< v1.1.1` | No |

## Reporting a Vulnerability

Please **do not** open a public GitHub Issue for security vulnerabilities.

Use GitHub's private advisory form:
**https://github.com/msmr14/lightgate-player/security/advisories/new**

Alternatively, contact the maintainer directly at `steaveramires@gmail.com`.

Please include the affected version (`vX.Y.Z`), steps to reproduce, and impact. You should receive an initial response within 72 hours.

## Security Hardening Summary

- **Compiler & Linker (`Release|x64` / `Release|ARM64`):** Control Flow Guard (`ControlFlowGuard=Guard`), `SDLCheck=true`, and `CETCompat=true` (x64), alongside MSVC defaults (`ASLR`, `DEP`, `/GS`).
- **Diagnostics Sanitization:** Exported diagnostics ZIP strips `ytDlpProxy`, `ipcPipeName`, `lastOpenDirectory`, `screenshotDirectory`, `aiTranscriptDirectory`, `activeShaderPreset`, and custom filter strings, and caps copied crash dumps to 3 most recent files. Logs and minidumps may still contain local file paths; review before sharing publicly.
- **IPC & Filter Validation:**
  - `WM_COPYDATA` enforces UTF-16 length cap (`<= 32768`), rejects control characters `< 0x20`, and allowlists URL schemes (`http`, `https`, `file`, `rtsp`, `rtmp`).
  - `input-ipc-server` is confined to `\\.\pipe\<name>` (rejects `..`, quotes, `;`, control characters).
  - `CustomVideoFilter` / `CustomAudioFilter` reject quotes, `;`, and control characters.
- **Updates & MSIX Isolation:**
  - Microsoft Store MSIX builds disable self-update completely (`GetCurrentPackageFullName` check + `apply-update.ps1` stripped from MSIX).
  - Portable/installer builds verify downloaded archives with BCrypt SHA256 over HTTPS (TLS 1.2/1.3, redirect downgrade blocked, GitHub host allowlist).
- **Supply Chain & Build Integrity:**
  - All GitHub Actions are pinned to immutable commit SHAs and monitored weekly via Dependabot.
  - `scripts/fetch-libmpv.ps1` pins exact `x64` and `ARM64` archives with verified SHA256 checksums and PE machine checks (`0x8664` / `0xAA64`).
  - Release packages include a per-file `manifest-sha256.json` inventory and GitHub SLSA build provenance attestation (`actions/attest-build-provenance`).
- **System Binaries & AI Pipeline:**
  - `taskkill.exe`, `tar.exe`, and `powershell.exe` in `Updater.cpp` resolve via `GetSystemDirectoryW`.
  - `scripts/ai_pipeline.py` enforces `https://`-only downloads (including post-redirect checks), SHA256 checks on models and `llama.cpp` (x64 & ARM64), `pip install --require-hashes --no-deps` via `scripts/requirements-ai-*.txt`, and safe archive extraction (blocks path traversal, symlinks, device nodes, and FIFOs).

## Verifying a Release

```powershell
# 1. Verify archive SHA256 against the release .sha256 file
Get-FileHash .\MpcWin11-v1.1.1-win-x64.zip -Algorithm SHA256

# 2. Optional: verify GitHub SLSA build provenance (requires GitHub CLI)
gh attestation verify .\MpcWin11-v1.1.1-win-x64.zip --repo msmr14/lightgate-player
```

Free code signing has been requested from [SignPath.io](https://signpath.io/) (certificate by [SignPath Foundation](https://signpath.org/)). Until approved, standalone `.exe`/`.zip` releases are unsigned; Microsoft Store MSIX builds are re-signed by Microsoft.
