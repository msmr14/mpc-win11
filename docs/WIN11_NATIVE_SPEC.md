# MPC-HC Win11 Native UI Specification (WinUI 3)

Strict mandate: **ZERO custom or hand-drawn controls.** Every UI surface in this specification uses 100% official native Windows 11 WinUI 3 controls (from the Windows App SDK) styled solely with built-in Fluent Design System templates, `ThemeResource` tokens, and `Segoe Fluent Icons`.

Foundational design reference: [Windows 11 Design Principles](https://learn.microsoft.com/en-us/windows/apps/design/design-principles) (Effortless, Calm, Personal, Familiar, Complete + Coherent).

---

## 1. Surface-to-Control Architecture Matrix

| MPC-HC Surface | Official WinUI 3 Control | Package / Ownership |
| :--- | :--- | :--- |
| Window shell & backdrop | `Window` + `AppWindow` + `MicaBackdrop` | First-party WinUI 3 |
| Title bar | `TitleBar` (`Microsoft.UI.Xaml.Controls.TitleBar`) | First-party WinUI 3 |
| Top menu bar (File/View/Play/Navigate/Favorites/Help) | `MenuBar` + `MenuBarItem` + `MenuFlyoutItem` / `ToggleMenuFlyoutItem` / `RadioMenuFlyoutItem` / `MenuFlyoutSubItem` / `MenuFlyoutSeparator` | First-party WinUI 3 |
| Video viewport (fallback / native MF) | `MediaPlayerElement` | First-party WinUI 3 |
| Video viewport (libmpv / DirectShow DXGI) | `SwapChainPanel` via `ISwapChainPanelNative` | First-party WinUI 3 |
| Transport controls (Option A: native MF) | `MediaTransportControls` | First-party WinUI 3 |
| Transport controls (Option B: custom engine) | `CommandBar` + `AppBarButton` + `AppBarToggleButton` + `AppBarSeparator` | First-party WinUI 3 |
| Seek bar & Volume | `Slider` (native thumb, track, ticks, tooltip) | First-party WinUI 3 |
| Right-click context menu | `MenuFlyout` attached via `ContextFlyout` | First-party WinUI 3 |
| Playlist side panel | `SplitView` (`PanePlacement="Right"`) + `ListView` (or `ItemsView`) | First-party WinUI 3 |
| Settings window / page (strict zero-3rd-party) | `NavigationView` + `Expander` + `ToggleSwitch` + `ComboBox` + `NumberBox` | First-party WinUI 3 |
| Settings window / page (optional toolkit match) | `NavigationView` + `SettingsCard` + `SettingsExpander` | Windows Community Toolkit (`CommunityToolkit.WinUI.Controls.SettingsControls`) |
| Status bar & inline alerts | `InfoBar` + `ProgressBar` + `TextBlock` (`CaptionTextBlockStyle`) | First-party WinUI 3 |
| Dialogs (Open URL, Properties, MediaInfo, About) | `ContentDialog` | First-party WinUI 3 |

---

## 2. Window Shell & Title Bar

**Microsoft Learn references:**
- Title bar customization: [https://learn.microsoft.com/en-us/windows/apps/develop/title-bar](https://learn.microsoft.com/en-us/windows/apps/develop/title-bar)
- `TitleBar` API reference: [https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.controls.titlebar](https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.controls.titlebar)
- Mica material: [https://learn.microsoft.com/en-us/windows/apps/design/style/mica](https://learn.microsoft.com/en-us/windows/apps/design/style/mica)

**Controls & exact properties:**
- `Window`:
  - `ExtendsContentIntoTitleBar = true`
  - `SetTitleBar(AppTitleBar)` to register drag regions automatically while preserving caption button hit-testing.
  - `SystemBackdrop`: `<MicaBackdrop Kind="Base" />` for the main window shell, or `MicaKind.BaseAlt` when using tabbed/secondary chrome with deeper wallpaper tinting.
- `AppWindow` (`Microsoft.UI.Windowing.AppWindow`):
  - Obtained via `WindowId` from `HWND` (1:1 mapping).
  - `appWindow.TitleBar.ExtendsContentIntoTitleBar = true`
  - `appWindow.TitleBar.ButtonBackgroundColor = Colors.Transparent`
  - Fullscreen toggle via `appWindow.SetPresenter(AppWindowPresenterKind.FullScreen)` and restore to `AppWindowPresenterKind.Overlapped`.
  - Always-on-top via `OverlappedPresenter.IsAlwaysOnTop = true`.
- `TitleBar` (`Microsoft.UI.Xaml.Controls.TitleBar`):
  - `Title`: Current media filename or `"MPC-HC"`.
  - `Subtitle`: Optional playback state or resolution/codec summary (e.g., `"1920x1080 HDR"`).
  - `IconSource`: `<ImageIconSource ImageSource="Assets/AppIcon.png" />` (or `FontIconSource`).
  - `IsBackButtonVisible="False"` (main player window) / `"True"` (Settings sub-pages).
  - `IsPaneToggleButtonVisible="False"` (or `"True"` if wired to `NavigationView`).
  - `Content`: Optional compact inline placement area (keep minimal to avoid clutter; MenuBar sits cleanly below or inside Row 1).

**ThemeResource tokens:**
- Do **not** paint root `<Grid>` or `<Page>` with an opaque `ApplicationPageBackgroundThemeBrush`; leave it transparent so `MicaBackdrop` renders through.
- Title text automatically uses `TextFillColorPrimaryBrush` / `TextFillColorSecondaryBrush` via the native `TitleBar` control template.

---

## 3. Top Menu Bar

**Microsoft Learn references:**
- Menus and context menus: [https://learn.microsoft.com/en-us/windows/apps/design/controls/menus-and-context-menus](https://learn.microsoft.com/en-us/windows/apps/design/controls/menus-and-context-menus)

**Controls:**
- `MenuBar` (horizontal row placed directly beneath `TitleBar` in a `Grid` row with `Height="Auto"`).
- `MenuBarItem` for top-level MPC-HC menus: **File**, **View**, **Play**, **Navigate**, **Favorites**, **Help**.
- Child items:
  - `MenuFlyoutItem`: immediate actions (Open File, Open URL, Save Image, Properties, About).
  - `ToggleMenuFlyoutItem`: boolean toggles (Caption & Menu, Seek Bar, Controls, Status, Playlist, On Top, Mute).
  - `RadioMenuFlyoutItem`: mutually exclusive options with `GroupName` (Video Frame modes, Playback Rate presets, Audio/Subtitle track selection, Repeat modes).
  - `MenuFlyoutSubItem`: cascading submenus (Open Recent, Renderer Settings, Audio Track, Subtitle Track, Shaders, On Top).
  - `MenuFlyoutSeparator`: logical grouping dividers.
- `KeyboardAccelerator`: attached to `<MenuFlyoutItem.KeyboardAccelerators>` so WinUI 3 natively renders shortcut text right-aligned in the flyout and dispatches hotkeys automatically.

**Canonical MPC-HC menu & KeyboardAccelerator mapping:**

| Menu | Item | WinUI 3 Element | `KeyboardAccelerator` | Icon (`Symbol` / Glyph) |
| :--- | :--- | :--- | :--- | :--- |
| File | Quick Open File... | `MenuFlyoutItem` | `Modifiers="Control" Key="O"` | `E8E5` (`OpenFile`) |
| File | Open File / URL... | `MenuFlyoutItem` | `Modifiers="Control" Key="Q"` | `E8A7` (`OpenInNewWindow`) |
| File | Open Directory... | `MenuFlyoutItem` | `Modifiers="Control,Shift" Key="O"` | `E838` (`FolderOpen`) |
| File | Open Recent | `MenuFlyoutSubItem` | - | - |
| File | Close | `MenuFlyoutItem` | `Modifiers="Control" Key="C"` | - |
| File | Save Image... | `MenuFlyoutItem` | `Modifiers="Menu" Key="I"` | `E722` (`Camera`) |
| File | Properties | `MenuFlyoutItem` | `Modifiers="Shift" Key="F10"` | `E946` (`Info`) |
| File | Exit | `MenuFlyoutItem` | `Modifiers="Menu" Key="X"` | - |
| View | Caption & Menu | `ToggleMenuFlyoutItem` | `Modifiers="Control" Key="Number0"` | - |
| View | Seek Bar | `ToggleMenuFlyoutItem` | `Modifiers="Control" Key="Number1"` | - |
| View | Controls | `ToggleMenuFlyoutItem` | `Modifiers="Control" Key="Number2"` | - |
| View | Playlist | `ToggleMenuFlyoutItem` | `Modifiers="Control" Key="Number7"` | `E8FD` (`BulletedList`) |
| View | Fullscreen | `ToggleMenuFlyoutItem` | `Modifiers="Menu" Key="Enter"` | `E740` (`FullScreen`) / `E73F` (`BackToWindow`) |
| View | On Top | `MenuFlyoutSubItem` (`RadioMenuFlyoutItem`) | `Modifiers="Control" Key="A"` | `E718` (`Pin`) / `E77A` (`Unpin`) |
| View | Options... | `MenuFlyoutItem` | `Key="O"` | `E713` (`Settings`) |
| Play | Play / Pause | `MenuFlyoutItem` | `Key="Space"` | `E768` (`Play`) / `E769` (`Pause`) |
| Play | Stop | `MenuFlyoutItem` | `Key="Period"` | `E71A` (`Stop`) |
| Play | Previous | `MenuFlyoutItem` | `Key="PageUp"` | `E892` (`Previous`) |
| Play | Next | `MenuFlyoutItem` | `Key="PageDown"` | `E893` (`Next`) |
| Play | Mute | `ToggleMenuFlyoutItem` | `Modifiers="Control" Key="M"` | `E74F` (`Mute`) / `E767` (`Volume`) |
| Play | Repeat | `MenuFlyoutSubItem` (`RadioMenuFlyoutItem`) | - | `E8EE` (`RepeatAll`) / `E8ED` (`RepeatOne`) |
| Play | Playback Rate | `MenuFlyoutSubItem` (`RadioMenuFlyoutItem`) | - | `EC4A` (`SpeedHigh`) |
| Navigate | Audio Track | `MenuFlyoutSubItem` (`RadioMenuFlyoutItem`) | `Key="A"` | `E90B` (`MusicInfo`) |
| Navigate | Subtitle Track | `MenuFlyoutSubItem` (`RadioMenuFlyoutItem`) | `Key="S"` | `ED1E` (`Subtitles`) |
| Help | About... | `MenuFlyoutItem` | - | `E946` (`Info`) |

Note on `ScopeOwner`: for context-menu-only shortcuts (such as Delete inside the playlist `ListView`), set `ScopeOwner="{x:Bind PlaylistListView}"` so the accelerator does not hijack global playback focus.

---

## 4. Video Viewport & Overlay

**Microsoft Learn references:**
- Media players guidance: [https://learn.microsoft.com/en-us/windows/apps/design/controls/media-playback](https://learn.microsoft.com/en-us/windows/apps/design/controls/media-playback)
- `SwapChainPanel` / `ISwapChainPanelNative` interop: [https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.controls.swapchainpanel](https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.controls.swapchainpanel)

**Controls & modes:**
1. **`MediaPlayerElement`** (when using native Windows Media Foundation backend):
   - Lightweight XAML element paired with a `MediaPlayer` instance.
   - `AreTransportControlsEnabled="True"` (uses native `MediaTransportControls`).
   - `AutoPlay="True"`, `Stretch="Uniform"`.
   - Recommend dark theme for entertainment scenarios so control surfaces do not distract from video contrast.
2. **`SwapChainPanel`** (when hosting native `libmpv` / `libplacebo` or DirectShow DXGI swap chain):
   - Include `microsoft.ui.xaml.media.dxinterop.h` in C++/WinRT.
   - Query `ISwapChainPanelNative` from the `SwapChainPanel` and call `SetSwapChain(IDXGISwapChain*)` on the **UI thread** (calling from a worker thread returns `RPC_E_WRONG_THREAD` / `0x8001010E`).
   - Pass `nullptr` to `SetSwapChain` on teardown or device-lost recovery to release swap chain and device references.
   - Because `SwapChainPanel` participates in the XAML composition tree, native `MenuFlyout`, `CommandBar`, `InfoBar`, and `ContentDialog` render seamlessly above the video with **zero airspace issues**.

**Overlay behavior:**
- Video viewport root `Grid` background uses solid black (`#000000`) behind active video frames to avoid Mica bleed-through around letterbox bars.
- Transient overlays (fullscreen transport bar, volume/seek toast) use `ThemeShadow` and `OverlayCornerRadius` (`8px`).

---

## 5. Transport Controls

**Microsoft Learn references:**
- `MediaTransportControls` & media players: [https://learn.microsoft.com/en-us/windows/apps/design/controls/media-playback](https://learn.microsoft.com/en-us/windows/apps/design/controls/media-playback)
- `CommandBar`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/command-bar](https://learn.microsoft.com/en-us/windows/apps/design/controls/command-bar)

**Option A (native Media Foundation):**
- `MediaPlayerElement.TransportControls` (`MediaTransportControls`).
- Prefer **double-row layout** (`IsCompact="False"`) when window width permits for clear separation between seek bar and action buttons across mouse, keyboard, and touch.
- Built-in buttons enabled via properties: `IsStopButtonVisible`, `IsSkipBackwardButtonVisible`, `IsSkipForwardButtonVisible`, `IsPlaybackRateButtonVisible`, `IsFullWindowButtonVisible`, `IsZoomButtonVisible`, `IsVolumeButtonVisible`.
- Note: `MediaTransportControls` cannot stand alone; it must be bound to a `MediaPlayerElement`.

**Option B (libmpv / DirectShow engine via `CommandBar`):**
- Native `CommandBar` with `DefaultLabelPosition="Collapsed"` (compact icon-only bar, tooltips via `ToolTipService.ToolTip`) and `OverflowButtonVisibility="Auto"`.
- `PrimaryCommands`:
  - `AppBarButton` Previous (`FontIcon` `E892`)
  - `AppBarButton` Play/Pause (`FontIcon` `E768` / `E769`)
  - `AppBarButton` Stop (`FontIcon` `E71A`)
  - `AppBarButton` Next (`FontIcon` `E893`)
  - `AppBarSeparator`
  - `AppBarToggleButton` Shuffle (`FontIcon` `E8B1`)
  - `AppBarToggleButton` Repeat (`FontIcon` `E8EE` / `E8ED`)
  - `AppBarSeparator`
  - `AppBarToggleButton` Subtitles (`FontIcon` `ED1E`)
  - `AppBarToggleButton` Playlist (`FontIcon` `E8FD`)
  - `AppBarToggleButton` Fullscreen (`FontIcon` `E740` / `E73F`)
- `SecondaryCommands` (automatically placed inside the native `More` `E712` overflow flyout):
  - `AppBarButton` Audio Track (`E90B`)
  - `AppBarButton` Playback Speed (`EC4A`)
  - `AppBarButton` Snapshot (`E722`)
  - `AppBarButton` Settings (`E713`)
- `CommandBar.Content`: compact elapsed / total time `TextBlock` using `CaptionTextBlockStyle` and `TextFillColorSecondaryBrush`.

---

## 6. Seek Bar & Volume

**Microsoft Learn references:**
- Sliders: [https://learn.microsoft.com/en-us/windows/apps/design/controls/sliders](https://learn.microsoft.com/en-us/windows/apps/design/controls/sliders)

**Controls & properties:**
- **Seek Bar (`Slider`):**
  - `Minimum="0"`, `Maximum="{x:Bind DurationSeconds}"`, `Value="{x:Bind PositionSeconds, Mode=TwoWay}"`.
  - `StepFrequency="1"`, `SmallChange="5"`, `LargeChange="30"`.
  - `IsThumbToolTipEnabled="True"` with a native `ThumbToolTipValueConverter` formatting seconds as `HH:MM:SS`.
  - `TickPlacement="None"` (or `"Outside"` / `"BottomRight"` when chapter markers exist).
  - Corner radius inherited from `ControlCornerRadius` (`4px`).
- **Volume Control (`Slider` + `AppBarToggleButton`):**
  - Mute toggle button (`FontIcon` `E767` Volume / `E74F` Mute).
  - `Slider` with `Width="100"` (or `120`), `Minimum="0"`, `Maximum="100"`, `StepFrequency="1"`, `IsThumbToolTipEnabled="True"`.
  - Mouse wheel over viewport or volume slider adjusts volume smoothly in native increments (e.g., 2% or 5%).

---

## 7. Context Menu

**Microsoft Learn references:**
- Menus and context menus: [https://learn.microsoft.com/en-us/windows/apps/design/controls/menus-and-context-menus](https://learn.microsoft.com/en-us/windows/apps/design/controls/menus-and-context-menus)

**Control:**
- `MenuFlyout` attached to the video viewport container (`Grid.ContextFlyout`) and playlist item container (`ListViewItem.ContextFlyout`).
- Automatically inherits native Windows 11 styling:
  - `OverlayCornerRadius` (`8px`).
  - `ThemeShadow` elevation (`32px`).
  - Fluent Acrylic backdrop inside the transient flyout surface.
- Reuse the same command structure (`MenuFlyoutItem`, `ToggleMenuFlyoutItem`, `RadioMenuFlyoutItem`, `MenuFlyoutSubItem`, `MenuFlyoutSeparator`) and `KeyboardAccelerator` definitions as the top `MenuBar` to guarantee parity with classic MPC-HC right-click ergonomics.

---

## 8. Playlist Side Panel

**Microsoft Learn references:**
- `SplitView`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/split-view](https://learn.microsoft.com/en-us/windows/apps/design/controls/split-view)
- `ListView`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/list-view](https://learn.microsoft.com/en-us/windows/apps/design/controls/list-view)
- `ItemsView`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/itemsview](https://learn.microsoft.com/en-us/windows/apps/design/controls/itemsview)

**Controls & properties:**
- Container: `SplitView`
  - `PanePlacement="Right"`
  - `DisplayMode="Inline"` on wide windows (`>= 1008px`), switching to `"Overlay"` on narrow windows (`<= 1007px`).
  - `OpenPaneLength="300"` (user-toggleable via `Ctrl+7` or toolbar button).
  - Pane background: `LayerFillColorDefaultBrush` so it layers cleanly on top of `MicaBackdrop`.
- List control:
  - **`ListView`** (recommended for classic text-heavy MPC-HC playlist):
    - `SelectionMode="Extended"`
    - `CanReorderItems="True"`, `AllowDrop="True"`, `CanDragItems="True"` for native drag-and-drop reordering.
    - `ContextFlyout` with Play, Open Containing Folder (`E8B7`), Remove (`E74D`), Clear.
    - `ItemTemplate`: concise two-line row (`BodyTextBlockStyle` title + `CaptionTextBlockStyle` duration in `TextFillColorSecondaryBrush`).
  - **`ItemsView`** (alternative if switching dynamically between list view and thumbnail grid view while preserving selection).
- Pane header: compact `CommandBar` with Add File (`E710`), Add Folder (`E838`), Remove (`E74D`), Shuffle (`E8B1`), Repeat (`E8EE`).

---

## 9. Settings Window / Page

**Microsoft Learn references:**
- `NavigationView`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/navigationview](https://learn.microsoft.com/en-us/windows/apps/design/controls/navigationview)
- `Expander`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/expander](https://learn.microsoft.com/en-us/windows/apps/design/controls/expander)
- `ToggleSwitch`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/toggle-switch](https://learn.microsoft.com/en-us/windows/apps/design/controls/toggle-switch)
- `ComboBox`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/combobox](https://learn.microsoft.com/en-us/windows/apps/design/controls/combobox)
- `NumberBox`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/number-box](https://learn.microsoft.com/en-us/windows/apps/design/controls/number-box)
- Community Toolkit `SettingsCard` / `SettingsExpander`: [https://learn.microsoft.com/en-us/windows/communitytoolkit/controls/settings](https://learn.microsoft.com/en-us/windows/communitytoolkit/controls/settings)

**Shell:**
- Secondary `Window` (with `MicaBackdrop Kind="Base"` and `TitleBar` with `IsBackButtonVisible="True"`), hosting a `NavigationView`:
  - `PaneDisplayMode="Left"` (collapses to `LeftCompact`/`LeftMinimal` on narrow widths via `"Auto"`).
  - `IsBackButtonVisible="Collapsed"` (handled by `TitleBar` if integrated) or `"Auto"`.
  - Built-in `SettingsItem` or categories matching MPC-HC: **Player**, **Playback**, **Output**, **Subtitles**, **Audio**, **Keys**, **Advanced**, **About**.

**First-party vs Community Toolkit distinction:**
- **100% First-Party WinUI 3 (zero extra NuGet dependency):**
  - Use `Expander` for collapsible setting groups.
  - Inside each row use a `Grid` with `CardBackgroundFillColorDefaultBrush` background, `ControlCornerRadius` (`4px`), `TextBlock` (`BodyTextBlockStyle` header + `CaptionTextBlockStyle` description), and right-aligned input controls:
    - `ToggleSwitch` for boolean flags (Auto-play, Remember position, Hardware decoding).
    - `ComboBox` for enums (Video renderer, Audio output device, Theme, Repeat mode).
    - `NumberBox` (`SpinButtonPlacementMode="Compact"`) for numeric values (Seek step seconds, Audio delay ms, Subtitle delay ms, Buffer MB).
- **Windows Community Toolkit (first-class Microsoft-maintained, separate NuGet package):**
  - Package: `CommunityToolkit.WinUI.Controls.SettingsControls`.
  - Provides `SettingsCard` (`Header`, `Description`, `HeaderIcon`, `Content`) and `SettingsExpander` (`Items` collection of nested `SettingsCard` items) which match Windows 11 Settings app geometry verbatim.
  - If strict zero-dependency first-party WinUI 3 is required, stay with `Expander` + `ToggleSwitch` + `ComboBox` + `NumberBox`.

---

## 10. Status Bar & Alerts

**Microsoft Learn references:**
- `InfoBar`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/infobar](https://learn.microsoft.com/en-us/windows/apps/design/controls/infobar)
- `ProgressBar`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/progress-bar](https://learn.microsoft.com/en-us/windows/apps/design/controls/progress-bar)

**Controls:**
- **Status bar:** bottom `Grid` row (`Height="Auto"`, subtle `LayerFillColorDefaultBrush` fill):
  - `TextBlock` with `Style="{StaticResource CaptionTextBlockStyle}"` and `Foreground="{ThemeResource TextFillColorSecondaryBrush}"` for state (`Playing`, `Paused`, `Stopped`), resolution/FPS, audio/subtitle codec, and `HH:MM:SS / HH:MM:SS`.
  - `ProgressBar` (`IsIndeterminate="True"` during network stream buffering; collapsed during steady playback).
- **Alerts / Errors (`InfoBar`):**
  - Placed inline directly beneath the `MenuBar` (stays in layout flow, does not float over video unless explicitly positioned).
  - `Severity` enum: `Informational`, `Success`, `Warning`, `Error` (e.g., missing codec fallback warning, failed stream URL, GPU device reset).
  - `IsClosable="True"` with optional `ActionButton` (e.g., "Retry" or "Open Output Settings").

---

## 11. Dialogs (Open URL, Properties, MediaInfo, About)

**Microsoft Learn references:**
- `ContentDialog`: [https://learn.microsoft.com/en-us/windows/apps/design/controls/content-dialog](https://learn.microsoft.com/en-us/windows/apps/design/controls/content-dialog)

**Control:** `ContentDialog` (must set `XamlRoot = this.Content.XamlRoot` in WinUI 3 desktop apps). Automatically uses `OverlayCornerRadius` (`8px`) and modal `ThemeShadow` elevation (`128px`).

- **Open URL:** `TextBox` (URI input, `PlaceholderText="https://..."`), `PrimaryButtonText="Open"`, `CloseButtonText="Cancel"`, `DefaultButton="Primary"`.
- **Properties:** `Pivot` or `TabView` (minimal) / `StackPanel` with `CaptionTextBlockStyle` labels and `TextBlock IsTextSelectionEnabled="True"` for file path, container, dimensions, duration, frame rate, and bit rate.
- **MediaInfo:** monospace read-only `TextBox` (`FontFamily="Cascadia Mono, Consolas"`, `IsReadOnly="True"`, `AcceptsReturn="True"`, `ScrollViewer.VerticalScrollBarVisibility="Auto"`) with `PrimaryButtonText="Copy"` and `CloseButtonText="Close"`.
- **About:** app icon, version string (`SubtitleTextBlockStyle`), license summary (`GPL-3.0`), engine version (`libmpv` / `FFmpeg` / Windows App SDK), and `HyperlinkButton` links.

---

## 12. Visual System: Typography, Spacing, Corners, Elevation, Materials, Motion & Accessibility

### Typography
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/style/typography](https://learn.microsoft.com/en-us/windows/apps/design/style/typography)
System font: **Segoe UI Variable**. Always use built-in `TextBlock` styles:
- `CaptionTextBlockStyle`: 12px, Regular (status bar, timestamps, helper text).
- `BodyTextBlockStyle`: 14px, Regular (default UI text, menu items, playlist rows).
- `SubtitleTextBlockStyle`: 20px, Semibold (dialog/section headers).
- `TitleTextBlockStyle`: 28px, Semibold (Settings page headers).

### Spacing & Responsive Breakpoints
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/layout/spacing-and-sizing](https://learn.microsoft.com/en-us/windows/apps/design/layout/spacing-and-sizing)
- Effective pixels (epx), all margins/paddings in **multiples of 4px**:
  - `8epx`: tight spacing between related controls, buttons, icons, labels.
  - `12epx` to `16epx`: spacing between distinct content groups and container edges.
- Window width breakpoints:
  - Small: `< 640px`
  - Medium: `641px` to `1007px` (playlist `SplitView` switches to `Overlay`)
  - Large: `>= 1008px` (playlist `SplitView` uses `Inline`)

### Corner Radius
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/style/rounded-corners](https://learn.microsoft.com/en-us/windows/apps/design/style/rounded-corners)
- `ControlCornerRadius` (default `4px`): persistent in-page controls (`Button`, `ComboBox`, `TextBox`, `ListView`, `ProgressBar`, `Slider`).
- `OverlayCornerRadius` (default `8px`): transient/top-level containers (`ContentDialog`, `MenuFlyout`, `Flyout`, `TeachingTip`, app windows). Exception: `ToolTip` uses `4px`.
- `0px`: adjacent intersecting edges (e.g., maximized or snapped window frame, attached `SplitButton` seam).

### Elevation & Shadows
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/style/elevation](https://learn.microsoft.com/en-us/windows/apps/design/style/elevation)
Native controls apply `ThemeShadow` automatically:
- App windows / modal `ContentDialog`: `128px`
- `MenuFlyout` / popup menus: `32px`
- `ToolTip`: `16px`
- Cards / content surfaces: `8px`
- Standard controls (buttons): `2px` rest/hover, `1px` pressed.

### Materials (Mica vs Acrylic)
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/style/mica](https://learn.microsoft.com/en-us/windows/apps/design/style/mica)
- **Mica (`MicaBackdrop`):** opaque, wallpaper-tinted, samples desktop once (low GPU/CPU cost). Use for long-lived window surfaces (main window shell, Settings window). Automatically falls back to solid theme color when unfocused.
  - `MicaKind.Base`: default main window background.
  - `MicaKind.BaseAlt`: deeper tint for secondary hierarchy or tabbed title bars.
- **Acrylic:** reserved for transient, light-dismiss surfaces (automatically applied inside `MenuFlyout`, `ComboBox` dropdown, `ToolTip`). Never apply Acrylic behind the video viewport.

### Color & ThemeResource Tokens
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/style/color](https://learn.microsoft.com/en-us/windows/apps/design/style/color)
Never hardcode hex colors (except `#000000` pure black letterbox backdrop behind active video):
- `ApplicationPageBackgroundThemeBrush`: solid page root fallback (omit on Mica windows so backdrop shows).
- `LayerFillColorDefaultBrush`: semi-transparent surface separating panels (playlist pane, status bar) from Mica.
- `CardBackgroundFillColorDefaultBrush`: elevated card containers (Settings rows).
- `TextFillColorPrimaryBrush` / `TextFillColorSecondaryBrush`: primary and secondary legible foreground text across Light, Dark, and High Contrast themes.

### Segoe Fluent Icons Quick Reference
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/style/segoe-fluent-icons-font](https://learn.microsoft.com/en-us/windows/apps/design/style/segoe-fluent-icons-font)

| Action | Glyph | Official Name |
| :--- | :--- | :--- |
| Play | `E768` | `Play` |
| Pause | `E769` | `Pause` |
| Stop | `E71A` | `Stop` |
| Previous | `E892` | `Previous` |
| Next | `E893` | `Next` |
| Volume | `E767` | `Volume` |
| Mute | `E74F` | `Mute` |
| FullScreen | `E740` | `FullScreen` |
| Exit FullScreen | `E73F` | `BackToWindow` |
| Subtitles | `ED1E` | `Subtitles` |
| Audio / Music Info | `E90B` | `MusicInfo` |
| Shuffle | `E8B1` | `Shuffle` |
| Repeat All | `E8EE` | `RepeatAll` |
| Repeat One | `E8ED` | `RepeatOne` |
| Speed | `EC4A` | `SpeedHigh` |
| Playlist / List | `E8FD` | `BulletedList` |
| Open File | `E8E5` | `OpenFile` |
| Open Folder | `E838` | `FolderOpen` |
| Folder | `E8B7` | `Folder` |
| Open in New Window | `E8A7` | `OpenInNewWindow` |
| Add | `E710` | `Add` |
| Delete | `E74D` | `Delete` |
| Snapshot / Camera | `E722` | `Camera` |
| Pin (On Top) | `E718` | `Pin` |
| Unpin | `E77A` | `Unpin` |
| Settings | `E713` | `Settings` |
| Info / Properties | `E946` | `Info` |
| More / Overflow | `E712` | `More` |
| Chevron Left / Right | `E76B` / `E76C` | `ChevronLeft` / `ChevronRight` |
| Document | `E8A5` | `Document` |

### Motion
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/motion/timing-and-easing](https://learn.microsoft.com/en-us/windows/apps/design/motion/timing-and-easing)
Use native WinUI 3 transition animations built into controls:
- Enter / spawn: Fast Out, Slow In (`cubic-bezier(0, 0, 0, 1)`).
- Exit / dismiss: Slow Out, Fast In (`cubic-bezier(1, 0, 1, 1)`).
- Automatically respects system "Animation effects" accessibility setting.

### Accessibility & High Contrast
Reference: [https://learn.microsoft.com/en-us/windows/apps/design/accessibility/high-contrast-themes](https://learn.microsoft.com/en-us/windows/apps/design/accessibility/high-contrast-themes)
- Every icon-only `AppBarButton` / `AppBarToggleButton` / `Button` must set `AutomationProperties.Name` and `ToolTipService.ToolTip`.
- Maintain minimum **4.5:1** luminance contrast ratio for visible text.
- Rely on `ThemeResource` semantic brushes and `ThemeDictionaries` so Windows Contrast Themes (forced colors) automatically override fills, borders, and text. Keep default `HighContrastAdjustment` enabled unless providing custom high-contrast dictionary entries.
- Full keyboard navigation via `Tab`, arrow keys, `Space`/`Enter`, and `KeyboardAccelerator` shortcuts.
