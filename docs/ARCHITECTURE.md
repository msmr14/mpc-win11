# MPC-Win11 Architecture Specification

Target platform: Windows 11 x64 (tested target: Windows 11 IoT Enterprise LTSC, Build 10.0.26100, x64).
UI mandate: 100% native WinUI 3 (Windows App SDK) with zero custom-drawn controls.
Document date: December 2026.

---

## 1. Windows App SDK Stack & NuGet Packages (Late 2026)

As of December 2026, use the following latest stable NuGet packages:

| Package | Latest Stable Version | Notes | Official URL |
| :--- | :--- | :--- | :--- |
| `Microsoft.WindowsAppSDK` | `2.7.2` (released Dec 8, 2026) | Latest stable 2.x release. Builds on `2.7.0` (Nov 17, 2026) and `2.0` (Apr 29, 2026). Includes `Microsoft.Windows.Storage.ApplicationData.GetForUnpackaged()`, improved `TitleBar` drag region walking, and WinUI 3 startup/layout fixes. | https://www.nuget.org/packages/Microsoft.WindowsAppSDK |
| `Microsoft.Windows.CppWinRT` | `3.1.261203.4` (stable `3.1.x`) | Generates standard C++20 projections for WinRT and WinUI 3 APIs with zero managed runtime overhead. | https://www.nuget.org/packages/Microsoft.Windows.CppWinRT |
| `Microsoft.Windows.SDK.BuildTools` | `10.0.28000.3231` (stable) | Required MSBuild/WinRT tooling (`cppwinrt.exe`, `midl`, `makepri`, manifest tools) for desktop WinUI 3 builds. | https://www.nuget.org/packages/Microsoft.Windows.SDK.BuildTools |

Key Microsoft Learn references:
- Windows App SDK release notes (2.x stable channel): https://learn.microsoft.com/en-us/windows/apps/windows-app-sdk/release-channels
- Unpackaged / self-contained deployment overview: https://learn.microsoft.com/en-us/windows/apps/windows-app-sdk/deploy-unpackaged-apps
- WinUI 3 `SwapChainPanel` & `ISwapChainPanelNative`: https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.controls.swapchainpanel
- WinUI 3 `MediaPlayerElement`: https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.controls.mediaplayerelement

> **Note on NuGet configuration for C++/WinRT `.vcxproj`:**
> ```xml
> <ItemGroup>
>   <PackageReference Include="Microsoft.Windows.SDK.BuildTools" Version="10.0.28000.3231" />
>   <PackageReference Include="Microsoft.Windows.CppWinRT" Version="3.1.261203.4" />
>   <PackageReference Include="Microsoft.WindowsAppSDK" Version="2.7.2" />
> </ItemGroup>
> ```

---

## 2. Language & Deployment Strategy: C++/WinRT vs C# NativeAOT

### 2.1 Decision Matrix

| Criterion | C++/WinRT (C++20, MSVC) | C# with NativeAOT (WinAppSDK 1.6 to 2.7+) |
| :--- | :--- | :--- |
| **Cold start time** | Fastest. Compiles directly to native x64 machine code with zero VM or runtime bootstrap. | Fast (~40% to 50% faster than CoreCLR JIT), close to C++ only when using strict `{x:Bind}`, zero reflection, and `x:Load`. |
| **Idle memory (RAM)** | Lowest baseline footprint (no GC heap, no managed runtime structures). | Low-to-medium (still carries NativeAOT runtime/GC overhead). |
| **Binary size (self-contained x64)** | Smallest app executable; carries only Windows App SDK runtime DLLs + playback engine DLLs. | Larger executable due to compiled NativeAOT runtime bundle in addition to Windows App SDK DLLs. |
| **Native interop (`libmpv`, D3D11, DXGI, COM, DirectShow, `MediaInfoLib`)** | First-class, zero-marshaling direct header calls (`<mpv/client.h>`, `<mpv/render_d3d11.h>`, `<microsoft.ui.xaml.media.dxinterop.h>`, DirectShow COM). | Requires P/Invoke, `LibraryImport`, manual COM vtable wrappers, and strict trimming/AOT annotations. |
| **UI tooling & developer velocity** | More verbose XAML/IDL boilerplate (`.idl`, `.h`, `.cpp`), slower incremental rebuilds than C#. | Fastest UI iteration and richer community libraries (if AOT/trim-safe). |
| **Build toolchain requirement on target dev box** | Visual Studio Build Tools (`VCTools` + Windows 11 SDK 26100). | .NET SDK + Visual Studio Build Tools (`VCTools` + Windows 11 SDK 26100) are still required for NativeAOT native linking. |

**Recommendation:** Use **C++/WinRT (C++20)** for the production MPC-Win11 rewrite.
Rationale:
1. A media player inspired by MPC-HC lives and dies on instant cold start, low idle RAM, and zero-overhead interop with C/COM APIs (`libmpv`, `IDXGISwapChain`, `ISwapChainPanelNative`, `MediaInfoLib`, and optional DirectShow filters).
2. On Windows 11, NativeAOT still requires the C++ linker (`VCTools` + Windows SDK) anyway, so C++/WinRT introduces no extra toolchain burden over NativeAOT.
3. For rapid UI prototyping on a machine without VS Build Tools yet, a thin C# JIT WinUI 3 prototype can compile with only `dotnet-sdk`, though production builds should target C++/WinRT.

### 2.2 Packaging & Distribution: Unpackaged vs MSIX vs Portable ZIP

| Mode | Configuration | Tradeoffs |
| :--- | :--- | :--- |
| **Unpackaged Self-Contained (Recommended for Portable ZIP & traditional EXE installer)** | `<WindowsPackageType>None</WindowsPackageType>` + `<WindowsAppSDKSelfContained>true</WindowsAppSDKSelfContained>` | Extracts all Windows App SDK framework DLLs app-local. No MSIX, no Microsoft Store dependency, no external `WindowsAppRuntimeInstall.exe` required on LTSC or clean Windows 11 machines. Works cleanly as a portable ZIP (xcopy deploy). |
| **Unpackaged Framework-Dependent** | `<WindowsPackageType>None</WindowsPackageType>` (default) | Smaller download, uses Windows App SDK Bootstrapper auto-init, but requires bundling/running `WindowsAppRuntimeInstall.exe` on target machines. |
| **MSIX Packaged** | Standard packaged build | Clean Store updates, automatic file associations and identity, but breaks pure portable ZIP usage and complicates user-dropped external DLLs/shaders (`portable.flag`, custom GLSL shaders). |

**Portable mode contract:**
- On startup, check for `portable.flag` next to `MpcWin11.exe` (or `--portable` CLI argument).
- If present: store `settings.json`, `playlists\`, and `shaders\` relative to the executable directory.
- If absent: store user data under `%LOCALAPPDATA%\MpcWin11\` (or via `Microsoft.Windows.Storage.ApplicationData.GetForUnpackaged()`).

### 2.3 Cold Start Optimization Checklist

1. Compile all XAML bindings strictly with `{x:Bind}` (avoid runtime reflection).
2. Defer non-essential visual trees (playlist side panel, MediaInfo dialog, settings page) with `x:Load="False"` until opened.
3. Initialize the playback engine (`libmpv` / `MediaInfoLib`) lazily or asynchronously after the main window frame is presented.
4. Keep `MainWindow` construction free of synchronous disk scans or network requests; load `settings.json` once from memory-mapped/buffered read.
5. Enable MSVC `/O2`, `/GL` (LTCG) and `/Gy` + `/OPT:REF,ICF` for Release x64 builds.

### 2.4 Proposed Repository & Build Structure (x64 Release)

```text
mpc-win11/
├── docs/
│   ├── ARCHITECTURE.md
│   └── WIN11_NATIVE_SPEC.md
├── src/
│   ├── MpcWin11.sln
│   └── MpcWin11.App/
│       ├── MpcWin11.App.vcxproj          # C++/WinRT, WinAppSDK 2.7.2, Self-Contained x64
│       ├── app.manifest                  # DPI PerMonitorV2, Win11 OS compatibility
│       ├── App.xaml / App.idl / App.h / App.cpp
│       ├── Core/
│       │   ├── CommandDispatcher.h/.cpp  # MPC-HC command IDs & hotkey routing
│       │   ├── SettingsStore.h/.cpp      # Atomic JSON load/save (portable + AppData)
│       │   └── PlaylistManager.h/.cpp    # M3U/M3U8/MPCPL queue & playback order
│       ├── Playback/
│       │   ├── IPlaybackBackend.h        # Pure virtual backend interface
│       │   ├── MpvBackend.h/.cpp         # Option A: libmpv + gpu-next D3D11
│       │   ├── DirectShowBackend.h/.cpp  # Option B (optional/future): LAV + MPC VR
│       │   └── MediaFoundationBackend.h/.cpp # Option C: MediaPlayerElement baseline
│       ├── Metadata/
│       │   └── MediaInfoReader.h/.cpp    # Dynamic MediaInfo.dll loader + async worker
│       ├── UI/
│       │   ├── WindowManager.h/.cpp      # AppWindow, MicaBackdrop, TitleBar, Fullscreen
│       │   ├── MainWindow.xaml/.idl/.h/.cpp
│       │   ├── PlaylistPanel.xaml/.cpp
│       │   ├── SettingsPage.xaml/.cpp
│       │   └── MediaInfoDialog.xaml/.cpp
│       └── Assets/                       # App icon & fallback resources
├── third_party/
│   ├── mpv/                              # libmpv-2.dll + include/mpv/{client,render,render_d3d11}.h
│   ├── mediainfo/                        # MediaInfo.dll + MediaInfoDLL.h
│   └── licenses/                         # GPL-3.0, LGPL-2.1+, BSD-2-Clause texts
└── dist/
    └── build-release-x64.ps1             # MSBuild Release x64 + portable ZIP packager
```

Build command (requires VS Build Tools with `VCTools` + Windows 11 SDK 26100):
```powershell
msbuild src\MpcWin11.sln -restore -p:Configuration=Release -p:Platform=x64 -p:WindowsPackageType=None -p:WindowsAppSDKSelfContained=true
```

---

## 3. Playback Engine Integration Options

### 3.1 Option A: `libmpv` + `libplacebo` (`gpu-next`) in WinUI 3 (Recommended Primary Engine)

Repository: https://github.com/mpv-player/mpv

There are three ways to attach `libmpv` video output to a WinUI 3 window:

1. **Sub-option A1: Win32 child `HWND` via `--wid=<hwnd>`**
   - `libmpv` creates and owns a child Win32 window and runs its own render loop directly inside it.
   - **Fatal WinUI 3 flaw:** Severe **HWND airspace violation**. A child `HWND` always renders on top of WinUI 3 XAML elements, blocking overlaid transport controls, `MenuFlyout` transparency, rounded corner clipping, Mica/Acrylic surfaces, and smooth layout animations.
2. **Sub-option A2: `SwapChainPanel` + `--d3d11-output-mode=composition` + `ISwapChainPanelNative`**
   - Configure `libmpv` with:
     - `vo=gpu-next` (powered by `libplacebo`)
     - `gpu-context=d3d11`
     - `d3d11-output-mode=composition`
     - `d3d11-composition-size=<pixelW>x<pixelH>` (scaled by `XamlRoot.RasterizationScale`)
   - Query the `display-swapchain` property for the underlying `IDXGISwapChain*`.
   - Bind to WinUI 3 `SwapChainPanel` using `ISwapChainPanelNative::SetSwapChain` from **`<microsoft.ui.xaml.media.dxinterop.h>`** (never the legacy UWP `<windows.ui.xaml.media.dxinterop.h>`, which causes `E_NOINTERFACE` / `InvalidCastException`).
   - `SetSwapChain` **must** be called on the UI thread owning the `SwapChainPanel`; pass `nullptr` on teardown or device-lost recovery.
3. **Sub-option A3: `SwapChainPanel` + `mpv_render_context` Native D3D11 Backend (`render_d3d11.h`)**
   - **New in mpv 0.42.0 (November 2026):** `libmpv` added an official native Direct3D 11 render API backend (`include/mpv/render_d3d11.h`) with `MPV_RENDER_API_TYPE_D3D11`, `MPV_RENDER_PARAM_D3D11_INIT_PARAMS`, and `MPV_RENDER_PARAM_D3D11_FBO`.
   - The host app owns the `ID3D11Device` and `IDXGISwapChain1`, calls `mpv_render_context_render()` on mpv's update callback, and presents cleanly to `SwapChainPanel`.

#### Exact Tradeoff Comparison (`HWND` child vs `SwapChainPanel`)

| Feature / Constraint | `HWND` Child (`--wid`) | `SwapChainPanel` (`ISwapChainPanelNative`, D3D11) |
| :--- | :--- | :--- |
| **Airspace & XAML overlay** | Broken. Native `HWND` clips/occludes XAML overlays, rounded menus, and animations. | Clean. Full XAML composition above the video (transport bar, OSD, context menus). Note: `SwapChainPanel` still cannot be dynamically sampled by `CompositionBackdropBrush` (e.g., live Acrylic blur over moving video). |
| **HDR & tonemapping (`libplacebo`)** | Works natively via DXGI swap chain. | Full `gpu-next` / `libplacebo` HDR10/HLG/Dolby Vision tonemapping. Ensure swap chain format supports `R10G10B10A2_UNORM` or `R16G16B16A16_FLOAT` and color space metadata when presenting HDR. |
| **ASS/SSA subtitles (`libass`)** | Native rendering inside mpv frame. | Identical native `libass` rendering inside the rendered frame before present (zero overlay sync drift). |
| **Anime4K / custom GLSL shaders** | Supported via `glsl-shaders` option. | Fully supported via `glsl-shaders` inside `gpu-next`. Heavy multi-pass CNN shaders run on GPU; pair carefully with `hwdec` (`d3d11va` vs `d3d11va-copy`) if texture mapping conflicts occur. |
| **Frame stepping (`frame-step` / `frame-back-step`)** | Managed by mpv's internal window loop. | Deterministic and instant when driven by `mpv_render_update_fn`: on callback, immediately invoke `mpv_render_context_render()` and present instead of waiting on a blind VSync timer. |
| **DPI & resize handling** | Automatic via Win32 window size. | Host must handle `SizeChanged` and `CompositionScaleChanged`, multiply by `XamlRoot.RasterizationScale`, and update `d3d11-composition-size` or resize swap chain buffers. |

### 3.2 Option B: DirectShow + LAV Filters + MPC Video Renderer

Repositories:
- `clsid2/mpc-hc`: https://github.com/clsid2/mpc-hc
- `Nevcairiel/LAVFilters`: https://github.com/Nevcairiel/LAVFilters
- `Aleksoid1978/VideoRenderer` (MPC Video Renderer): https://github.com/Aleksoid1978/VideoRenderer

- **Architecture:** C++20 COM filter graph (`IGraphBuilder`, `IMediaControl`, `IMediaSeeking`, `IBasicAudio`, `IVideoWindow`) combining `LAV Splitter`, `LAV Video Decoder`, `LAV Audio Decoder`, and `MPC Video Renderer`.
- **Rendering constraint:** DirectShow video renderers (`MPC Video Renderer`, EVR) expect an `HWND` target by default, which reintroduces WinUI 3 airspace issues unless you implement a custom Direct3D 11 presenter / texture-sharing surface bridge feeding `ISwapChainPanelNative`.
- **Pros:** Faithful legacy MPC-HC parity, familiar filter configuration, excellent Windows DXVA2/D3D11 hardware deinterlacing and Super Resolution via MPC Video Renderer.
- **Cons:** Heavy COM boilerplate, fragile filter registration/merit interactions (or complex reg-free COM activation), and high engineering cost to eliminate WinUI 3 airspace issues compared to `libmpv` D3D11.
- **Role:** Keep behind `IPlaybackBackend` as an optional future backend for purist DirectShow users, **not** MVP v0.1.

### 3.3 Option C: Native `MediaPlayerElement` (Windows Media Foundation)

- **Architecture:** First-party WinUI 3 control wrapping `Windows.Media.Playback.MediaPlayer` and `IMediaPlaybackSource` (`MediaSource::CreateFromUri`, `MediaSource::CreateFromStorageFile`).
- **Pros:** Zero external DLLs, instant first-party XAML integration, built-in `MediaTransportControls`, lowest maintenance, zero copyleft license impact.
- **Cons:** No Anime4K/GLSL shaders, limited ASS/SSA subtitle fidelity, no MPC-HC-grade frame-accurate backward stepping, and poor out-of-the-box codec coverage (MKV/HEVC/AV1/FLAC/DTS/Opus) especially on Windows 11 IoT Enterprise LTSC without Store codec extensions.
- **Unpackaged quirk:** Avoid raw `ms-appx:///` strings directly on `MediaPlayerElement.Source` in unpackaged builds; resolve to absolute `file:///` URIs or `StorageFile`.
- **Role:** Zero-dependency smoke-test baseline and graceful fallback if `libmpv-2.dll` is missing.

### 3.4 Playback Engine Decision Summary

| Dimension | Option A (`libmpv` + `gpu-next` D3D11) | Option B (DirectShow + LAV + MPC VR) | Option C (`MediaPlayerElement` / MF) |
| :--- | :--- | :--- | :--- |
| **WinUI 3 airspace safety** | High (`SwapChainPanel`) | Low (requires custom presenter) | Perfect (native XAML control) |
| **Codec coverage out of the box** | Excellent (FFmpeg) | Excellent (FFmpeg via LAV) | Weak on LTSC without extensions |
| **HDR tonemapping** | Best-in-class (`libplacebo`) | Very good (MPC Video Renderer) | Basic OS/driver pipeline |
| **ASS/SSA subtitles** | Best-in-class (`libass`) | Good (requires XY-VSFilter/assfilter/MPC sub) | Minimal |
| **Anime4K / GLSL shaders** | Native (`glsl-shaders`) | HLSL shaders via MPC VR only | None |
| **MVP v0.1 effort** | Medium (clean C API + `render_d3d11.h`) | High (COM graph + custom presenter) | Very low |

**Verdict:** Implement **Option C** only as a minimal fallback/test harness, and build MVP v0.1 around **Option A (`libmpv` + `gpu-next` D3D11 via `SwapChainPanel`)**.

---

## 4. Recommended MVP v0.1 Architecture & Module Boundaries

```mermaid
flowchart TD
    UI["UI Thread (WinUI 3 XAML)"]
    App["App Shell (Single-Instance & CLI Args)"]
    WinMgr["Window / Mica Manager (AppWindow, TitleBar, Fullscreen)"]
    Cmd["Menu / Command Dispatcher (MPC-HC Hotkeys)"]
    Playlist["Playlist Manager (M3U / M3U8 / MPCPL)"]
    Settings["Settings Store (JSON, Portable / AppData)"]
    Backend["IPlaybackBackend Interface"]
    Mpv["MpvBackend (libmpv + gpu-next D3D11)"]
    MF["MediaFoundationBackend (Fallback)"]
    MI["MediaInfoReader (Async Worker Thread)"]
    SCP["SwapChainPanel (ISwapChainPanelNative)"]

    App --> WinMgr
    App --> Settings
    App --> Cmd
    UI --> Cmd
    Cmd --> Backend
    Cmd --> Playlist
    Cmd --> WinMgr
    Playlist --> Backend
    Settings --> Mpv
    Backend --> Mpv
    Backend --> MF
    Mpv --> SCP
    MI --> UI
```

### 4.1 Module Responsibilities

1. **App Shell (`App.xaml` / `App.cpp`)**
   - Bootstraps single-instance activation (or optional multi-instance via settings).
   - Parses CLI file paths and flags (`--portable`, `--fullscreen`, `--backend=mpv|mf`).
   - Loads `SettingsStore`, creates `MainWindow`, wires dependency instances, handles clean shutdown.
2. **Window / Mica Manager (`WindowManager`)**
   - Wraps `Microsoft.UI.Windowing.AppWindow` and `Window`.
   - Configures `ExtendsContentIntoTitleBar = true`, WinUI 3 `TitleBar` control, `MicaBackdrop` (fallback solid brush in High Contrast).
   - Manages Always-on-Top (`OverlappedPresenter::IsAlwaysOnTop`), Fullscreen (`AppWindowPresenterKind::FullScreen`), Minimal View (hide menu/toolbar/status bar), and window geometry restore.
3. **Menu / Command Dispatcher (`CommandDispatcher`)**
   - Central registry mapping canonical MPC-HC command IDs and default hotkeys to handlers:
     - Playback: `Space` (Play/Pause), `Left`/`Right` (Seek medium), `Shift+Left`/`Shift+Right` (Keyframe seek), `Ctrl+Left`/`Ctrl+Right` (Frame step back/forward), `Ctrl+Up`/`Ctrl+Down` (Rate +/-), `Ctrl+R` (Rate reset), `[` / `]` (A-B repeat).
     - Audio & Volume: `Up`/`Down` (Volume +/-), `Ctrl+M` (Mute).
     - View & Window: `Alt+Enter` (Fullscreen), `1` (Minimal view), `3` (Normal 100% view), `Ctrl+A` (Always on top), `Ctrl+1`/`2`/`3` (Toggle Seek Bar / Controls / Info panel).
     - Subtitles: `Ctrl+L` (Load subtitle), `F1`/`F2` (Subtitle delay -/+).
     - File & App: `Ctrl+O` (Open file), `Ctrl+Q` (Quick open), `Ctrl+E` (Reopen), `Alt+I` (Save image), `O` (Options), `Alt+X` (Exit).
   - Loads user overrides from `settings.json` so shortcuts stay customizable like classic MPC-HC.
4. **`IPlaybackBackend` Interface**
   ```cpp
   #pragma once
   #include <cstdint>
   #include <functional>
   #include <string>
   #include <vector>

   namespace MpcWin11::Playback
   {
       enum class PlaybackState { Idle, Loading, Playing, Paused, Stopped, Error };

       struct TrackInfo
       {
           int64_t Id = 0;
           std::wstring Kind;     // L"video", L"audio", L"sub"
           std::wstring Title;
           std::wstring Language;
           std::wstring Codec;
           bool IsSelected = false;
       };

       struct PlaybackCallbacks
       {
           std::function<void(PlaybackState)> OnStateChanged;
           std::function<void(double seconds, double duration)> OnPositionChanged;
           std::function<void(const std::vector<TrackInfo>&)> OnTracksChanged;
           std::function<void(const std::wstring& message)> OnError;
       };

       struct IPlaybackBackend
       {
           virtual ~IPlaybackBackend() = default;

           virtual bool Initialize(void* swapChainPanelInspectable, const PlaybackCallbacks& callbacks) = 0;
           virtual void Resize(uint32_t pixelWidth, uint32_t pixelHeight, float dpiScale) = 0;
           virtual void Open(const std::wstring& uriOrPath, bool autoPlay) = 0;
           virtual void Play() = 0;
           virtual void Pause() = 0;
           virtual void Stop() = 0;
           virtual void Seek(double seconds, bool exact) = 0;
           virtual void FrameStep(int delta) = 0; // +1 forward, -1 backward
           virtual void SetVolume(double percent) = 0; // 0.0 to 100.0 (or higher boost)
           virtual void SetMuted(bool muted) = 0;
           virtual void SetRate(double rate) = 0;
           virtual void SelectTrack(const std::wstring& kind, int64_t trackId) = 0;
           virtual void LoadExternalSubtitle(const std::wstring& path) = 0;
           virtual void SetGlslShaders(const std::vector<std::wstring>& shaderPaths) = 0;
           virtual void Shutdown() = 0;
       };
   }
   ```
5. **Playlist Manager (`PlaylistManager`)**
   - In-memory ordered list of items with current index, repeat mode (`None`, `One`, `All`), and shuffle state.
   - Reads/writes `.m3u`, `.m3u8` (UTF-8), and `.mpcpl` (classic MPC-HC playlist format).
   - Emits change notifications for `ListView` binding in the Playlist side panel.
6. **Settings Store (`SettingsStore`)**
   - Single JSON file (`settings.json`) with `schemaVersion` integer for forward migrations.
   - Portable path (`<exeDir>\settings.json`) when `portable.flag` exists; otherwise `%LOCALAPPDATA%\MpcWin11\settings.json`.
   - Atomic writes: serialize to `settings.json.tmp`, flush, and replace via `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)`.
7. **MediaInfo Integration (`MediaInfoReader`)**
   - Dynamically loads `MediaInfo.dll` (`MediaArea/MediaInfoLib`, https://github.com/MediaArea/MediaInfoLib) so the player still launches cleanly if the DLL is absent.
   - Executes parsing exclusively on a background worker thread and marshals formatted stream metadata back to the UI thread for the `MediaInfoDialog`.

### 4.2 Threading Rules

- **UI Thread:** All XAML updates, `ISwapChainPanelNative::SetSwapChain`, `MenuBar`/`MenuFlyout` commands, `SettingsStore` UI binds.
- **Playback / Render Thread:** `mpv_wait_event` loop, `mpv_render_context_render`, DXGI `Present`. Never block the UI thread on decode/seek/shader compilation.
- **Worker Thread Pool:** `MediaInfo.dll` inspection, playlist directory enumeration, thumbnail/save-image I/O.

---

## 5. GPL-3.0 Licensing Notes & Compliance

Reference upstream licenses:

| Component | Repository | License |
| :--- | :--- | :--- |
| **MPC-HC (clsid2 fork)** | https://github.com/clsid2/mpc-hc | **GPL-3.0** |
| **MPC Video Renderer** | https://github.com/Aleksoid1978/VideoRenderer | **GPL-3.0** |
| **LAV Filters** | https://github.com/Nevcairiel/LAVFilters | **GPL-2.0+** |
| **`mpv` / `libmpv`** | https://github.com/mpv-player/mpv | **LGPL-2.1+** core (becomes **GPL-2.0+** or **GPL-3.0** if built with GPL/version3 FFmpeg or optional GPL components) |
| **FFmpeg** | https://github.com/FFmpeg/FFmpeg | **LGPL-2.1+** default, **GPL-2.0+** / **GPL-3.0** depending on configure flags (`--enable-gpl`, `--enable-version3`) |
| **`MediaInfoLib`** | https://github.com/MediaArea/MediaInfoLib | **BSD-2-Clause** |

**Licensing consequences for MPC-Win11:**
1. If MPC-Win11 ships cleanly written WinUI 3 code and dynamically links only an **LGPL-2.1+ build** of `libmpv` + FFmpeg plus BSD-2-Clause `MediaInfo.dll`, you could choose any compatible license (including MIT or GPL-3.0).
2. However, the moment you:
   - Reuse source code from `clsid2/mpc-hc` or `Aleksoid1978/VideoRenderer`, **or**
   - Bundle a **GPL-3.0 build** of `libmpv`/FFmpeg (standard Windows community builds often enable GPLv3 flags for full codec/filter sets), **or**
   - Bundle `MPC Video Renderer` (GPL-3.0),
   the combined distributed work **must be licensed under GPL-3.0**.
3. **Recommended license choice:** License the MPC-Win11 repository under **GPL-3.0** from day one to stay compatible with `clsid2/mpc-hc`, `MPC Video Renderer`, `LAV Filters` (GPL-2.0+ upgraded under "or later" to GPL-3.0), and GPLv3 `libmpv`/FFmpeg builds.
4. **Distribution checklist:**
   - Include full `LICENSE` (GPL-3.0) and `THIRD_PARTY_NOTICES.md` in every release ZIP/installer.
   - Provide corresponding source code (or a written offer per GPL-3.0 Section 6) for the exact commit/tag and any modified `libmpv`/FFmpeg binaries shipped.
   - Preserve all upstream copyright notices from `MediaInfoLib` (BSD-2-Clause), `mpv`, `FFmpeg`, and `clsid2/mpc-hc`.
