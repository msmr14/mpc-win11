# Security Policy

## Supported Versions

| Version | Supported |
| --- | --- |
| `v1.0.6` (latest) | Yes |
| `< v1.0.6` | No (deleted; upgrade to latest) |

## Reporting a Vulnerability

If you discover a security vulnerability in MPC-HC Win11 (`msmr14/mpc-win11`), please report it privately via **GitHub Security Advisories** (`Security` tab -> `Report a vulnerability`) instead of opening a public issue.

Include:
- Affected version (`MpcWin11.exe` FileVersion or commit SHA)
- Minimal reproduction steps or proof-of-concept file/URL
- Diagnostics archive (optional, from `Options -> Advanced -> Export ZIP...`, which strips `ytDlpProxy` and `ipcPipeName`)

Initial acknowledgment target: within 7 days.

## Security Hardening & Supply Chain

- **Binary mitigations (`Release|x64`):** Control Flow Guard (`CFG`), Hardware-enforced Stack Protection (`CETCompat`), `/GS`, `/sdl`, `HighEntropyVA`, `DynamicBase`, and `NXCompat` (DEP).
- **libmpv isolation:** `config=no`, `load-scripts=no`, and `ytdl=no` by default. `yt-dlp` is strictly opt-in with an allowlisted cookie browser list and validated proxy URLs (`http://`, `https://`, `socks5://`).
- **IPC hardening:** `input-ipc-server` is disabled by default and confined to `\\.\pipe\` without traversal or control characters. `WM_COPYDATA` validates size, alignment, control characters, and URL scheme allowlist (`http`, `https`, `file`, `rtsp`, `rtmp`).
- **Download integrity:** `scripts/fetch-libmpv.ps1`, `src/core/Updater.cpp`, and `scripts/ai_pipeline.py` enforce HTTPS and strict SHA256 verification before executing or extracting artifacts. `safe_extract_tar` and `safe_extract_zip` block path traversal, symlinks, hardlinks, device nodes, and zip bombs.
- **CI supply chain:** All GitHub Actions are pinned to immutable commit SHAs and tracked weekly via Dependabot. Release artifacts carry SHA256 checksums and GitHub Build Provenance Attestations (SLSA).
- **System binaries:** Internal calls to `tar.exe` and `taskkill.exe` resolve explicit paths under `System32` (`GetSystemDirectoryW`) to prevent PATH/CWD hijacking.

## Verifying Downloads

Verify SHA256 (PowerShell):

```powershell
Get-FileHash .\MpcWin11-v1.0.6-win-x64.zip -Algorithm SHA256
```

Verify GitHub Actions build provenance (GitHub CLI, for releases built with attestation):

```powershell
gh attestation verify .\MpcWin11-v1.0.6-win-x64.zip --repo msmr14/mpc-win11
```

Free Authenticode code signing has been requested from SignPath Foundation; see [CODE_SIGNING_POLICY.md](CODE_SIGNING_POLICY.md).
