# Code Signing Policy

This project intends to use free code signing provided by [SignPath.io](https://signpath.io/) and a certificate by the [SignPath Foundation](https://signpath.org/).

## Project Information
- **Repository:** https://github.com/msmr14/lightgate-player
- **License:** GNU General Public License v3.0 (see [LICENSE](LICENSE))
- **Build System:** GitHub Actions (`.github/workflows/build.yml`) building directly from tagged commits on `main`.

## Team Roles
- **Committer / Reviewer / Approver:** [@msmr14](https://github.com/msmr14) (`steaveramires@gmail.com`)

## Scope of Signed Artifacts
Only release builds of `MpcWin11.exe` produced reproducibly from tagged source commits in `msmr14/lightgate-player` via `.github/workflows/build.yml` are eligible for signing.

## Privacy Policy
This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.
- Optional update checks (`Options -> General -> Check for updates automatically`, disabled in Microsoft Store MSIX builds) send an HTTPS GET request to `api.github.com` at most once per UTC day and can be disabled.
- Optional AI subtitle/chapter generation (`scripts/ai_pipeline.py`) runs only when explicitly triggered by the user.
- Zero telemetry, analytics, or advertising.
