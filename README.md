# MPC-Win11

A modern, native Windows 11 x64 rewrite of MPC-HC built with 100% first-party WinUI 3 controls (Windows App SDK `2.7.2`) and C++/WinRT (`C++20`).

## Architecture & Docs

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): NuGet stack, C++/WinRT vs C# NativeAOT decision matrix, `libmpv` (`gpu-next` D3D11 + `SwapChainPanel`) vs DirectShow vs Media Foundation comparison, MVP module boundaries, and GPL-3.0 notes.
- [docs/WIN11_NATIVE_SPEC.md](docs/WIN11_NATIVE_SPEC.md): Strict native WinUI 3 control mapping, icons, typography, materials, and keyboard accelerators.

## Repository Layout

- `src/core/`: `CommandDispatcher` (canonical MPC-HC commands & hotkeys), `PlaylistManager` (`.m3u`, `.m3u8`, `.mpcpl`).
- `src/config/`: `SettingsStore` (portable-aware atomic JSON config; drop `portable.flag` next to `MpcWin11.exe` for portable mode).
- `src/playback/`: `IPlaybackBackend` interface, `MpvBackend` (`libmpv` + `gpu-next` D3D11 guarded by `MPC_HAS_LIBMPV`), `MfFallbackBackend` (zero-dependency Media Foundation baseline).
- `src/ui/`: Native WinUI 3 XAML and C++/WinRT shell (`App`, `MainWindow`, `SettingsWindow`).
- `scripts/install-toolchain.ps1`: Elevated Chocolatey script to install VS 2022 Build Tools (`VCTools` + Windows 11 SDK 26100).

## Build (Windows 11 x64)

1. Install toolchain (Administrator PowerShell):
   ```powershell
   .\scripts\install-toolchain.ps1
   ```
2. Build unpackaged self-contained x64 Release:
   ```powershell
   msbuild MpcWin11.sln -restore -p:Configuration=Release -p:Platform=x64 -p:WindowsPackageType=None -p:WindowsAppSDKSelfContained=true
   ```
3. Optional `libmpv` integration:
   - Place `libmpv` headers (`include/mpv/client.h`, `render.h`, `render_d3d11.h`) and `libmpv-2.dll` / import library under `third_party/mpv/`.
   - Define `MPC_HAS_LIBMPV` and add include/library paths in `MpcWin11.vcxproj`.

## License

Licensed under GNU General Public License v3.0. See [LICENSE](LICENSE).
