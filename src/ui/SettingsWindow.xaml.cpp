#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif

#include "../../resource.h"
#include "../core/Localization.h"
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <ShlObj.h>
#include <shellapi.h>
#include <cmath>

using namespace winrt;
using namespace Microsoft::UI;
using namespace Microsoft::UI::Windowing;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;

namespace winrt::MpcWin11::implementation
{
    SettingsWindow::SettingsWindow()
    {
        InitializeComponent();
        ConfigureWindowChrome();
        m_settingsStore.Load();
        m_working = m_settingsStore.Data();
        ::MpcWin11::Core::Localization::SetLanguage(m_working.UiLanguage);

        // Native Windows 11 SystemBackdrop (0=MicaAlt, 1=MicaBase, 2=DesktopAcrylic), as in MainWindow.
        if (m_working.BackdropMode == 1)
        {
            Media::MicaBackdrop mb;
            mb.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::Base);
            SystemBackdrop(mb);
        }
        else if (m_working.BackdropMode == 2)
        {
            SystemBackdrop(Media::DesktopAcrylicBackdrop{});
        }
        else
        {
            Media::MicaBackdrop mb;
            mb.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::BaseAlt);
            SystemBackdrop(mb);
        }

        ApplyThemeToWindow(m_working.ThemeMode);
        ApplyLocalizationToChrome();
        RenderPage(L"player_general");

        // Initial keyboard focus on the navigation view once the window is activated.
        if (auto dispatcher = DispatcherQueue())
        {
            auto weak = get_weak();
            dispatcher.TryEnqueue([weak]()
            {
                if (auto strong = weak.get())
                {
                    strong->SettingsNavView().Focus(::Microsoft::UI::Xaml::FocusState::Programmatic);
                }
            });
        }
        Closed({ this, &SettingsWindow::OnWindowClosed });
    }

    void SettingsWindow::ConfigureWindowChrome()
    {
        ExtendsContentIntoTitleBar(true);
        SetTitleBar(SettingsTitleBar());

        auto windowNative{ try_as<::IWindowNative>() };
        if (windowNative)
        {
            HWND hwnd{ nullptr };
            if (SUCCEEDED(windowNative->get_WindowHandle(&hwnd)) && hwnd)
            {
                WindowId windowId = GetWindowIdFromWindow(hwnd);
                if (auto appWindow = AppWindow::GetFromWindowId(windowId))
                {
                    auto titleBar = appWindow.TitleBar();
                    titleBar.ExtendsContentIntoTitleBar(true);
                    titleBar.ButtonBackgroundColor(Colors::Transparent());
                    titleBar.ButtonInactiveBackgroundColor(Colors::Transparent());

                    if (auto presenter = appWindow.Presenter().try_as<OverlappedPresenter>())
                    {
                        // 236px navigation pane + content column must stay usable.
                        presenter.PreferredMinimumWidth(640);
                        presenter.PreferredMinimumHeight(480);
                    }

                    HICON hIconBig = static_cast<HICON>(::LoadImageW(
                        GetModuleHandleW(nullptr),
                        MAKEINTRESOURCEW(IDI_APP_ICON),
                        IMAGE_ICON,
                        GetSystemMetrics(SM_CXICON),
                        GetSystemMetrics(SM_CYICON),
                        LR_DEFAULTCOLOR | LR_SHARED));
                    HICON hIconSmall = static_cast<HICON>(::LoadImageW(
                        GetModuleHandleW(nullptr),
                        MAKEINTRESOURCEW(IDI_APP_ICON),
                        IMAGE_ICON,
                        GetSystemMetrics(SM_CXSMICON),
                        GetSystemMetrics(SM_CYSMICON),
                        LR_DEFAULTCOLOR | LR_SHARED));
                    if (hIconBig)
                    {
                        appWindow.SetIcon(GetIconIdFromIcon(hIconBig));
                        ::SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIconBig));
                    }
                    if (hIconSmall)
                    {
                        ::SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIconSmall));
                    }

                    const double rawScale = static_cast<double>(GetDpiForWindow(hwnd)) / 96.0;
                    const double dpiScale = rawScale > 1.0 ? rawScale : 1.0;
                    int32_t physW = static_cast<int32_t>(920 * dpiScale);
                    int32_t physH = static_cast<int32_t>(660 * dpiScale);
                    if (auto displayArea = DisplayArea::GetFromWindowId(windowId, DisplayAreaFallback::Primary))
                    {
                        auto work = displayArea.WorkArea();
                        if (physW > work.Width - 40) physW = work.Width - 40;
                        if (physH > work.Height - 40) physH = work.Height - 40;
                        appWindow.MoveAndResize({
                            work.X + (work.Width - physW) / 2,
                            work.Y + (work.Height - physH) / 2,
                            physW,
                            physH
                        });
                    }
                    else
                    {
                        appWindow.Resize({ physW, physH });
                    }
                }
            }
        }
    }

    void SettingsWindow::ApplyLocalizationToChrome()
    {
        using ::MpcWin11::Core::L10n;
        SettingsTitleBar().Title(hstring{ L10n("options") });
        OkButton().Content(box_value(hstring{ L10n("ok") }));
        CancelButton().Content(box_value(hstring{ L10n("cancel") }));
        ApplyButton().Content(box_value(hstring{ L10n("apply") }));

        auto localizeItem = [](NavigationViewItem const& item)
        {
            auto tag = item.Tag().try_as<hstring>();
            if (!tag) return;
            std::wstring t{ tag->c_str() };
            if (t == L"player_general") item.Content(box_value(hstring{ L10n("nav_general") }));
            else if (t == L"player_toolbar") item.Content(box_value(hstring{ L10n("nav_toolbar") }));
            else if (t == L"player_toolbar_layout") item.Content(box_value(hstring{ L10n("nav_toolbar_layout") }));
            else if (t == L"player_ui") item.Content(box_value(hstring{ L10n("nav_ui") }));
            else if (t == L"player_formats") item.Content(box_value(hstring{ L10n("nav_formats") }));
            else if (t == L"player_keys") item.Content(box_value(hstring{ L10n("nav_keys") }));
            else if (t == L"player_mouse") item.Content(box_value(hstring{ L10n("nav_mouse") }));
            else if (t == L"player_logo") item.Content(box_value(hstring{ L10n("nav_logo") }));
            else if (t == L"player_web") item.Content(box_value(hstring{ L10n("nav_web") }));
            else if (t == L"playback_general") item.Content(box_value(hstring{ L10n("nav_general") }));
            else if (t == L"playback_dvd") item.Content(box_value(hstring{ L10n("nav_dvd") }));
            else if (t == L"playback_output") item.Content(box_value(hstring{ L10n("nav_output") }));
            else if (t == L"playback_shaders") item.Content(box_value(hstring{ L10n("nav_shaders") }));
            else if (t == L"playback_fullscreen") item.Content(box_value(hstring{ L10n("nav_fullscreen") }));
            else if (t == L"playback_capture") item.Content(box_value(hstring{ L10n("nav_capture") }));
            else if (t == L"internal_general") item.Content(box_value(hstring{ L10n("nav_general") }));
            else if (t == L"internal_audio") item.Content(box_value(hstring{ L10n("nav_audio_switcher") }));
            else if (t == L"external_filters") item.Content(box_value(hstring{ L10n("nav_external") }));
            else if (t == L"subtitles_general") item.Content(box_value(hstring{ L10n("nav_general") }));
            else if (t == L"subtitles_style") item.Content(box_value(hstring{ L10n("nav_sub_style") }));
            else if (t == L"subtitles_misc") item.Content(box_value(hstring{ L10n("nav_sub_misc") }));
            else if (t == L"subtitles_ai") item.Content(box_value(hstring{ L10n("nav_sub_ai") }));
            else if (t == L"tweaks") item.Content(box_value(hstring{ L10n("nav_tweaks") }));
            else if (t == L"miscellaneous") item.Content(box_value(hstring{ L10n("nav_misc") }));
            else if (t == L"advanced") item.Content(box_value(hstring{ L10n("nav_advanced") }));
        };

        auto topItems = SettingsNavView().MenuItems();
        const char* topKeys[] = { "nav_player", "nav_playback", "nav_internal", "nav_external", "nav_subtitles", "nav_tweaks", "nav_misc", "nav_advanced" };
        for (uint32_t i = 0; i < topItems.Size(); ++i)
        {
            if (auto top = topItems.GetAt(i).try_as<NavigationViewItem>())
            {
                if (i < 8) top.Content(box_value(hstring{ L10n(topKeys[i]) }));
                for (auto const& subObj : top.MenuItems())
                {
                    if (auto sub = subObj.try_as<NavigationViewItem>())
                    {
                        localizeItem(sub);
                    }
                }
            }
        }
    }

    void SettingsWindow::ApplyThemeToWindow(int32_t themeMode)
    {
        // Apply at both app and per-root level (per-root kept as-is).
        if (themeMode == 1)
        {
            Application::Current().RequestedTheme(ApplicationTheme::Dark);
            SettingsRootGrid().RequestedTheme(ElementTheme::Dark);
        }
        else if (themeMode == 2)
        {
            Application::Current().RequestedTheme(ApplicationTheme::Light);
            SettingsRootGrid().RequestedTheme(ElementTheme::Light);
        }
        else
        {
            // ApplicationTheme has no Default value (Light/Dark only): resolve the system
            // theme explicitly, while the per-root theme stays Default as before.
            auto uiSettings = Windows::UI::ViewManagement::UISettings{};
            auto bg = uiSettings.GetColorValue(Windows::UI::ViewManagement::UIColorType::Background);
            const bool systemDark = (static_cast<int>(bg.R) + bg.G + bg.B) / 3 < 128;
            Application::Current().RequestedTheme(systemDark ? ApplicationTheme::Dark : ApplicationTheme::Light);
            SettingsRootGrid().RequestedTheme(ElementTheme::Default);
        }

        // Caption foreground must match the effective (ActualTheme) luminance on the backdrop.
        {
            auto windowNative{ try_as<::IWindowNative>() };
            if (windowNative)
            {
                HWND hwnd{ nullptr };
                if (SUCCEEDED(windowNative->get_WindowHandle(&hwnd)) && hwnd)
                {
                    if (auto appWindow = AppWindow::GetFromWindowId(GetWindowIdFromWindow(hwnd)))
                    {
                        const bool darkCaption = themeMode == 1
                            || (themeMode != 2 && SettingsRootGrid().ActualTheme() == ElementTheme::Dark);
                        const auto captionForeground = darkCaption ? Colors::White() : Colors::Black();
                        auto captionBar = appWindow.TitleBar();
                        captionBar.ButtonForegroundColor(captionForeground);
                        captionBar.ButtonHoverForegroundColor(captionForeground);
                        captionBar.ButtonPressedForegroundColor(captionForeground);
                        captionBar.ButtonInactiveForegroundColor(captionForeground);
                    }
                }
            }
        }

        // Subtitle TextBlocks hold a Lookup() brush snapshot (MakeSettingRow); re-lookup it under
        // the new theme without rebuilding the page (which would lose focus). Rows are
        // Expander > StackPanel body > Grid(label stack, control); subtitle is labels[1].
        if (auto brush = Application::Current().Resources().Lookup(box_value(L"TextFillColorSecondaryBrush")).try_as<Media::Brush>())
        {
            for (auto const& groupObj : PageContentHost().Children())
            {
                auto expander = groupObj.try_as<Expander>();
                if (!expander) continue;
                auto body = expander.Content().try_as<StackPanel>();
                if (!body) continue;
                for (auto const& rowObj : body.Children())
                {
                    auto row = rowObj.try_as<Grid>();
                    if (!row || row.Children().Size() < 1) continue;
                    auto labels = row.Children().GetAt(0).try_as<StackPanel>();
                    if (!labels || labels.Children().Size() < 2) continue;
                    if (auto subtitle = labels.Children().GetAt(1).try_as<TextBlock>())
                    {
                        subtitle.Foreground(brush);
                    }
                }
            }
        }
    }

    void SettingsWindow::ShowSettingsStatus(InfoBarSeverity severity, hstring const& title, hstring const& message)
    {
        SettingsInfoBar().Severity(severity);
        SettingsInfoBar().Title(title);
        SettingsInfoBar().Message(message);
        SettingsInfoBar().IsOpen(true);
    }

    // ---- 100% Native WinUI 3 Control Builders ----

    StackPanel SettingsWindow::AddGroup(std::wstring const& header, bool expanded)
    {
        Expander exp;
        exp.Header(box_value(hstring{ header }));
        exp.IsExpanded(expanded);
        exp.HorizontalAlignment(HorizontalAlignment::Stretch);
        exp.HorizontalContentAlignment(HorizontalAlignment::Stretch);

        StackPanel body;
        body.Spacing(12);
        body.Padding(Thickness{ 8, 4, 8, 4 });
        exp.Content(body);
        PageContentHost().Children().Append(exp);
        return body;
    }

    static Grid MakeSettingRow(std::wstring const& title, std::wstring const& subtitle, FrameworkElement const& control)
    {
        Grid row;
        ColumnDefinition c0;
        c0.Width(GridLength{ 1, GridUnitType::Star });
        ColumnDefinition c1;
        c1.Width(GridLength{ 0, GridUnitType::Auto });
        row.ColumnDefinitions().Append(c0);
        row.ColumnDefinitions().Append(c1);

        StackPanel labels;
        labels.VerticalAlignment(VerticalAlignment::Center);
        labels.Margin(Thickness{ 0, 0, 16, 0 });

        TextBlock tbTitle;
        tbTitle.Text(hstring{ title });
        tbTitle.Style(Application::Current().Resources().Lookup(box_value(L"BodyTextBlockStyle")).try_as<Style>());
        tbTitle.TextWrapping(TextWrapping::Wrap);
        labels.Children().Append(tbTitle);

        if (!subtitle.empty())
        {
            TextBlock tbSub;
            tbSub.Text(hstring{ subtitle });
            tbSub.Style(Application::Current().Resources().Lookup(box_value(L"CaptionTextBlockStyle")).try_as<Style>());
            tbSub.Foreground(Application::Current().Resources().Lookup(box_value(L"TextFillColorSecondaryBrush")).try_as<Media::Brush>());
            tbSub.TextWrapping(TextWrapping::Wrap);
            labels.Children().Append(tbSub);
        }

        Automation::AutomationProperties::SetName(control, hstring{ title });
        if (!subtitle.empty())
        {
            Automation::AutomationProperties::SetHelpText(control, hstring{ subtitle });
        }

        Grid::SetColumn(labels, 0);
        Grid::SetColumn(control, 1);
        row.Children().Append(labels);
        row.Children().Append(control);
        return row;
    }

    void SettingsWindow::AddToggle(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, bool& field, std::function<void(bool)> extra)
    {
        ToggleSwitch ts;
        ts.IsOn(field);
        ts.VerticalAlignment(VerticalAlignment::Center);
        bool* ptr = &field;
        ts.Toggled([ptr, extra](IInspectable const& s, RoutedEventArgs const&)
        {
            bool val = s.as<ToggleSwitch>().IsOn();
            *ptr = val;
            if (extra) extra(val);
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, ts));
    }

    void SettingsWindow::AddIntBox(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, double minVal, double maxVal, double step)
    {
        NumberBox nb;
        nb.Width(148);
        nb.Minimum(minVal);
        nb.Maximum(maxVal);
        nb.SmallChange(step);
        nb.Value(static_cast<double>(field));
        nb.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Compact);
        nb.VerticalAlignment(VerticalAlignment::Center);
        int32_t* ptr = &field;
        nb.ValueChanged([ptr, minVal, maxVal](NumberBox const&, NumberBoxValueChangedEventArgs const& args)
        {
            double v = args.NewValue();
            if (std::isfinite(v) && v >= minVal && v <= maxVal)
            {
                *ptr = static_cast<int32_t>(std::lround(v));
            }
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, nb));
    }

    void SettingsWindow::AddDoubleBox(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, double& field, double minVal, double maxVal, double step)
    {
        NumberBox nb;
        nb.Width(148);
        nb.Minimum(minVal);
        nb.Maximum(maxVal);
        nb.SmallChange(step);
        nb.Value(field);
        nb.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Compact);
        nb.VerticalAlignment(VerticalAlignment::Center);
        double* ptr = &field;
        nb.ValueChanged([ptr, minVal, maxVal](NumberBox const&, NumberBoxValueChangedEventArgs const& args)
        {
            double v = args.NewValue();
            if (std::isfinite(v) && v >= minVal && v <= maxVal)
            {
                *ptr = v;
            }
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, nb));
    }

    void SettingsWindow::AddComboIndex(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, std::vector<std::wstring> const& options, std::function<void(int32_t)> extra)
    {
        ComboBox cb;
        cb.Width(210);
        cb.VerticalAlignment(VerticalAlignment::Center);
        for (auto const& opt : options)
        {
            ComboBoxItem item;
            item.Content(box_value(hstring{ opt }));
            cb.Items().Append(item);
        }
        int32_t safeIdx = (field >= 0 && field < static_cast<int32_t>(options.size())) ? field : 0;
        cb.SelectedIndex(safeIdx);
        int32_t* ptr = &field;
        cb.SelectionChanged([ptr, extra](IInspectable const& s, SelectionChangedEventArgs const&)
        {
            int32_t idx = s.as<ComboBox>().SelectedIndex();
            if (idx >= 0)
            {
                *ptr = idx;
                if (extra) extra(idx);
            }
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, cb));
    }

    void SettingsWindow::AddComboValue(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::vector<std::pair<std::wstring, std::wstring>> const& options)
    {
        ComboBox cb;
        cb.Width(220);
        cb.VerticalAlignment(VerticalAlignment::Center);
        int32_t selected = 0;
        for (size_t i = 0; i < options.size(); ++i)
        {
            ComboBoxItem item;
            item.Content(box_value(hstring{ options[i].first }));
            item.Tag(box_value(hstring{ options[i].second }));
            cb.Items().Append(item);
            if (options[i].second == field) selected = static_cast<int32_t>(i);
        }
        cb.SelectedIndex(selected);
        std::wstring* ptr = &field;
        cb.SelectionChanged([ptr](IInspectable const& s, SelectionChangedEventArgs const&)
        {
            if (auto item = s.as<ComboBox>().SelectedItem().try_as<ComboBoxItem>())
            {
                if (auto tag = item.Tag().try_as<hstring>())
                {
                    *ptr = tag->c_str();
                }
            }
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, cb));
    }

    void SettingsWindow::AddTextBox(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::wstring const& placeholder)
    {
        TextBox tb;
        tb.Width(240);
        tb.Text(hstring{ field });
        if (!placeholder.empty()) tb.PlaceholderText(hstring{ placeholder });
        tb.VerticalAlignment(VerticalAlignment::Center);
        std::wstring* ptr = &field;
        tb.TextChanged([ptr](IInspectable const& s, TextChangedEventArgs const&)
        {
            *ptr = s.as<TextBox>().Text().c_str();
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, tb));
    }

    void SettingsWindow::AddActionRow(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring const& buttonLabel, bool accent, std::function<void()> onClick)
    {
        Button btn;
        btn.Content(box_value(hstring{ buttonLabel }));
        btn.VerticalAlignment(VerticalAlignment::Center);
        if (accent)
        {
            btn.Style(Application::Current().Resources().Lookup(box_value(L"AccentButtonStyle")).try_as<Style>());
        }
        btn.Click([onClick](IInspectable const&, RoutedEventArgs const&)
        {
            if (onClick) onClick();
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, btn));
    }

    // ---- All 24 Distinct MPC-HC Options Pages ----

    void SettingsWindow::RenderPage(std::wstring const& tag)
    {
        m_activeTag = tag;
        PageContentHost().Children().Clear();

        if (tag == L"player_general")
        {
            auto g1 = AddGroup(L"Open Options & Process");
            AddToggle(g1, L"Single instance mode", L"Reuse existing player window via WM_COPYDATA when opening files", m_working.SingleInstance);
            AddToggle(g1, L"Prevent display & system sleep during playback", L"Keep screen awake via SetThreadExecutionState while playing", m_working.PreventDisplaySleep);
            AddToggle(g1, L"Use above-normal process priority", L"Reduce frame drops under heavy background CPU load", m_working.HighProcessPriority);
            AddToggle(g1, L"Pause video when minimized", L"Automatically pause playback when minimizing the window", m_working.PauseWhenMinimized);
            AddToggle(g1, L"Always on top", L"Keep player window above other windows (Ctrl+A)", m_working.AlwaysOnTop);
            AddComboIndex(g1, L"Title bar display", L"Text shown in the Windows 11 title bar", m_working.TitleBarDisplayMode,
                { L"Display file name", L"Display full path", L"Display application name only" });

            auto g2 = AddGroup(L"History & Persistence");
            AddToggle(g2, L"Remember file position", L"Resume playback from last saved timestamp in positions.json", m_working.RememberPosition);
            AddToggle(g2, L"Remember last window size", L"Restore DPI-aware logical window dimensions on startup", m_working.RememberWindowSize);
            AddToggle(g2, L"Remember last Pan-N-Scan zoom", L"Preserve video zoom level across sessions", m_working.RememberPanScanZoom);
            AddToggle(g2, L"Keep video open at end of file", L"Hold final frame instead of clearing viewport", m_working.KeepOpenAtEnd);
            AddActionRow(g2, L"Clear playback position history", L"Erase all saved timestamps from positions.json", L"Clear history", false, [this]()
            {
                m_settingsStore.ClearSavedPositions();
                if (m_onApplied)
                {
                    m_onApplied();
                }
                ShowSettingsStatus(InfoBarSeverity::Success, L"History cleared", L"All saved resume timestamps were removed.");
            });
        }
        else if (tag == L"player_toolbar")
        {
            auto g = AddGroup(L"Transport Bar Buttons");
            AddToggle(g, L"Show transport bar", L"Display floating Windows 11 Acrylic transport dock (Ctrl+2)", m_working.ShowControls);
            AddToggle(g, L"Show seek bar", L"Display timeline slider inside transport dock (Ctrl+1)", m_working.ShowSeekBar);
            AddToggle(g, L"Show Tracks & Subtitles button", L"Quick access to Video, Audio, Subtitles, Chapters, and Output Device", m_working.ShowTracksButton);
            AddToggle(g, L"Show Playback Speed button", L"Display 1.0x speed selector flyout on dock", m_working.ShowSpeedButton);
            AddToggle(g, L"Show Volume slider", L"Display compact inline volume slider next to Mute", m_working.ShowVolumeSlider);
            AddToggle(g, L"Show Playlist button", L"Display Playlist pane toggle button on dock", m_working.ShowPlaylistButton);
            AddToggle(g, L"Show Fullscreen button", L"Display Fullscreen toggle button on dock", m_working.ShowFullscreenButton);
        }
        else if (tag == L"player_toolbar_layout")
        {
            auto g = AddGroup(L"Floating Dock Geometry & Auto-Hide");
            AddToggle(g, L"Full-width transport bar", L"Stretch dock across entire window width instead of centered floating island", m_working.DockFullWidth);
            AddIntBox(g, L"Side margins (px)", L"Left and right breathing space around the floating dock", m_working.DockHorizontalMargin, 0, 80, 2);
            AddIntBox(g, L"Bottom margin (px)", L"Distance from bottom edge of window", m_working.DockBottomMargin, 0, 48, 2);
            AddToggle(g, L"Auto-hide controls & cursor", L"Fade out dock and mouse cursor during playback when idle", m_working.AutoHideControls);
            AddIntBox(g, L"Auto-hide delay (seconds)", L"Idle timeout before hiding dock and cursor", m_working.AutoHideDelaySeconds, 1, 30, 1);
        }
        else if (tag == L"player_ui")
        {
            auto g1 = AddGroup(L"Language, Theme & Windows 11 Material");
            AddComboValue(g1, ::MpcWin11::Core::L10n("language"), ::MpcWin11::Core::L10n("language_desc"), m_working.UiLanguage,
                {
                    { L"Auto (Windows 11 System)", L"auto" },
                    { L"Русский (Russian)", L"ru" },
                    { L"English", L"en" },
                    { L"Українська (Ukrainian)", L"uk" },
                    { L"Deutsch (German)", L"de" },
                    { L"Français (French)", L"fr" },
                    { L"Español (Spanish)", L"es" },
                    { L"中文 (Chinese)", L"zh" },
                    { L"日本語 (Japanese)", L"ja" }
                });
            AddComboIndex(g1, L"Theme", L"Follow Windows 11 system theme or force Dark / Light", m_working.ThemeMode,
                { L"System default", L"Dark", L"Light" }, [this](int32_t m) { ApplyThemeToWindow(m); });
            AddComboIndex(g1, L"Window backdrop material", L"Native Windows 11 DWM backdrop behind window", m_working.BackdropMode,
                { L"Mica Alt (Recommended)", L"Mica Base", L"Desktop Acrylic" });
            AddToggle(g1, L"Show legacy menu bar", L"Display classic File / View / Play / Navigate / Help bar (Ctrl+0)", m_working.ShowLegacyMenuBar);

            auto g2 = AddGroup(L"Seekbar & Time Display");
            AddToggle(g2, L"Show seekbar hover preview", L"Display timestamp and chapter title above seek slider on hover", m_working.ShowSeekHoverPreview);
            AddToggle(g2, L"Show remaining time", L"Display -MM:SS remaining instead of total duration", m_working.TimeShowRemaining);
            AddToggle(g2, L"Always show hours (HH:MM:SS)", L"Force hours column even for videos shorter than 1 hour", m_working.TimeAlwaysShowHours);

            auto g3 = AddGroup(L"Windows 11 Shell Integration");
            AddToggle(g3, L"Control via Windows UI (SMTC)", L"Integrate with Windows 11 volume flyout and hardware media keys", m_working.EnableSmtc);
            AddToggle(g3, L"Enhanced taskbar progress & thumbnail buttons", L"Show playback progress bar and Prev/Stop/Play/Next/Fullscreen taskbar buttons", m_working.EnableTaskbarProgress);
        }
        else if (tag == L"player_formats")
        {
            auto g = AddGroup(L"File Associations & Windows 11 Open With");
            AddActionRow(g,
                L"Register in Windows 11 Open With (HKCU)",
                L"Registers 18 video & audio formats (.mp4, .mkv, .avi, .mov, .webm, .ts, .m2ts, .mp3, .flac, .opus, etc.) and refreshes Explorer immediately. No admin rights required.",
                L"Register Open With", true, [this]() { RegisterOpenWithAction(); });
            AddToggle(g, L"Auto-play when opening files", L"Start playback immediately when launched from Explorer or Drag & Drop", m_working.AutoPlayOnOpen);
        }
        else if (tag == L"player_keys")
        {
            auto g = AddGroup(L"Active Keyboard Shortcuts (MPC-HC Parity)");
            TextBlock keys;
            keys.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
            keys.FontSize(12);
            keys.IsTextSelectionEnabled(true);
            keys.TextWrapping(TextWrapping::Wrap);
            keys.Text(
                L"Space            Play / Pause\n"
                L"F / Alt+Enter    Toggle Fullscreen\n"
                L"Escape           Exit Fullscreen\n"
                L"Ctrl+J           Cycle Display Stats OSD (Off / Full / Compact)\n"
                L"V                Toggle NVIDIA RTX VSR On / Off live\n"
                L"Left / Right     Seek backward / forward (normal step)\n"
                L"Shift+Left/Right Fine seek (small step)\n"
                L"Ctrl+Left/Right  Frame step backward / forward\n"
                L"Up / Down        Volume up / down\n"
                L"Ctrl+Up / Down   Playback speed +step / -step\n"
                L"Backspace        Reset playback speed to 1.0x\n"
                L"M                Mute / Unmute\n"
                L"A / S / W        Cycle Audio / Cycle Subtitles / Toggle Subtitles\n"
                L"F1 / F2          Subtitle delay -100ms / +100ms\n"
                L"+ / -            Audio delay +50ms / -50ms\n"
                L"[ / ] / \\        A-B Loop: Set A / Set B / Clear\n"
                L"Numpad 9 / 1 / 5 Video Zoom In / Out / Reset\n"
                L"Alt+R / Ctrl+R   Rotate +90 deg / Reset Frame & Speed\n"
                L"PageUp / PageDn  Previous / Next playlist item\n"
                L"Ctrl+G           Go To Timestamp\n"
                L"Alt+I / F5       Save Screenshot\n"
                L"Shift+F10        MediaInfo / Properties\n"
                L"Ctrl+O / Shift+O Open File / Open Directory\n"
                L"Ctrl+Q / Ctrl+L  Open URL / Load External Subtitle\n"
                L"Ctrl+S           Stop playback\n"
                L"Ctrl+0 / Ctrl+7  Toggle Legacy Menu Bar / Playlist\n"
                L"Ctrl+1 / Ctrl+2  Toggle Seek Bar / Controls\n"
                L"Ctrl+A           Toggle Always on Top\n"
                L"O                Open Options");
            g.Children().Append(keys);
        }
        else if (tag == L"player_mouse")
        {
            auto g = AddGroup(L"Mouse Button & Wheel Bindings");
            AddToggle(g, L"Left click video: Play / Pause", L"Debounced 220ms so double-click never causes accidental pause", m_working.SingleClickPlayPause);
            AddToggle(g, L"Double-click video: Fullscreen", L"Toggle native Windows 11 Fullscreen presenter", m_working.DoubleClickFullscreen);
            AddComboIndex(g, L"Middle click action", L"Action on mouse wheel button click", m_working.MiddleClickAction,
                { L"None", L"Toggle Fullscreen", L"Mute / Unmute", L"Play / Pause" });
            AddComboIndex(g, L"Mouse wheel action", L"Default scroll wheel behavior over video", m_working.WheelAction,
                { L"Volume", L"Seek", L"Video Zoom" });
            AddComboIndex(g, L"Ctrl + Mouse wheel action", L"Scroll wheel behavior while holding Ctrl", m_working.CtrlWheelAction,
                { L"Volume", L"Seek", L"Playback Speed" });
            AddIntBox(g, L"Volume step (%)", L"Volume change per wheel notch or Up/Down key", m_working.VolumeStep, 1, 25, 1);
        }
        else if (tag == L"player_logo")
        {
            auto g = AddGroup(L"Application Identity & Config Storage");
            TextBlock mode;
            mode.Text(m_settingsStore.IsPortable() ? L"Storage Mode: Portable (portable.flag detected)" : L"Storage Mode: Per-user (%LOCALAPPDATA%\\MpcWin11)");
            mode.Style(Application::Current().Resources().Lookup(box_value(L"BodyStrongTextBlockStyle")).try_as<Style>());
            g.Children().Append(mode);

            TextBlock pathTb;
            pathTb.Text(hstring{ L"Settings JSON: " + m_settingsStore.GetSettingsFilePath() });
            pathTb.IsTextSelectionEnabled(true);
            pathTb.TextWrapping(TextWrapping::Wrap);
            pathTb.Style(Application::Current().Resources().Lookup(box_value(L"CaptionTextBlockStyle")).try_as<Style>());
            g.Children().Append(pathTb);

            AddActionRow(g, L"Open configuration folder", L"Browse settings.json and positions.json in File Explorer", L"Open folder", false, [this]()
            {
                ShellExecuteW(nullptr, L"open", m_settingsStore.GetDataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            });
        }
        else if (tag == L"player_web")
        {
            auto g = AddGroup(L"IPC / Remote Control Interface");
            AddToggle(g, L"Enable mpv JSON IPC pipe", L"Expose local named pipe for external scripts and remote tools", m_working.EnableIpcServer);
            AddTextBox(g, L"Named pipe path", L"Windows named pipe endpoint (e.g. \\\\.\\pipe\\mpc-win11-mpv)", m_working.IpcPipeName, L"\\\\.\\pipe\\mpc-win11-mpv");
        }
        else if (tag == L"playback_general")
        {
            auto g1 = AddGroup(L"Playback & Repeat");
            AddToggle(g1, L"Auto-play on open", L"Begin playback immediately when media loads", m_working.AutoPlayOnOpen);
            AddComboIndex(g1, L"Repeat mode", L"Action at end of file or playlist", m_working.RepeatModeIndex,
                { L"Off", L"Repeat One", L"Repeat All" });
            AddDoubleBox(g1, L"Default playback speed", L"Initial playback speed multiplier (0.25x to 4.0x)", m_working.DefaultPlaybackRate, 0.25, 4.0, 0.25);
            AddDoubleBox(g1, L"Speed step (Ctrl+Up/Down)", L"Increment when adjusting playback speed", m_working.SpeedStep, 0.05, 1.0, 0.05);

            auto g2 = AddGroup(L"Preferred Track Languages");
            AddTextBox(g2, L"Preferred audio languages", L"Comma-separated ISO-639 codes (e.g. rus,ru,eng,en)", m_working.PreferredAudioLang, L"rus,ru,eng,en");
            AddTextBox(g2, L"Preferred subtitle languages", L"Comma-separated ISO-639 codes (e.g. rus,ru,eng,en)", m_working.PreferredSubLang, L"rus,ru,eng,en");
        }
        else if (tag == L"playback_dvd")
        {
            auto g = AddGroup(L"DVD / Blu-ray Defaults");
            AddTextBox(g, L"Preferred DVD menu language", L"ISO-639 language code", m_working.DvdMenuLang, L"en");
            AddToggle(g, L"Enable Closed Captions", L"Decode CEA-608/708 closed captions when present", m_working.DvdClosedCaptions);
        }
        else if (tag == L"playback_output")
        {
            auto g1 = AddGroup(L"Video Renderer & Hardware Acceleration");
            AddComboValue(g1, L"Playback backend", L"libmpv + libplacebo (D3D11) or Windows Media Foundation (restart to switch)", m_working.PreferredBackend,
                { { L"libmpv + libplacebo (D3D11)", L"mpv" }, { L"Windows Media Foundation", L"mf" } });
            AddComboValue(g1, L"Video output driver", L"gpu-next (libplacebo) or classic gpu", m_working.VideoRenderer,
                { { L"gpu-next (libplacebo)", L"gpu-next" }, { L"gpu (legacy)", L"gpu" } });
            AddComboValue(g1, L"Hardware decoding", L"d3d11va zero-copy is required for NVIDIA RTX VSR", m_working.HardwareDecoding,
                { { L"D3D11VA (Zero-copy, RTX VSR)", L"d3d11va" }, { L"Auto Safe", L"auto-safe" }, { L"Software (Disabled)", L"no" } });
            AddComboIndex(g1, L"Video scaling mode", L"Aspect behavior inside window", m_working.StretchMode,
                { L"Fit (Uniform)", L"Crop / Fill frame", L"Stretch" });

            auto g2 = AddGroup(L"NVIDIA RTX Video Enhancements");
            AddToggle(g2, L"NVIDIA RTX Video Super Resolution (VSR)", L"Hardware Tensor Core AI upscaling via d3d11vpp (hotkey: V)", m_working.EnableNvidiaVsr);
            AddComboIndex(g2, L"VSR scale factor", L"Auto matches viewport within 4K ceiling; 1.5x / 2.0x forces fixed multiplier", m_working.NvidiaVsrScaleMode,
                { L"Auto (Viewport-aware)", L"1.5x", L"2.0x" });
            AddToggle(g2, L"NVIDIA RTX Video HDR (True HDR)", L"SDR-to-HDR Tensor Core conversion (requires Windows HDR enabled)", m_working.EnableNvidiaTrueHdr);

            auto g3 = AddGroup(L"Scaling, Debanding & HDR Tone Mapping");
            AddComboValue(g3, L"Luma scaler", L"libplacebo shader kernel when not using VSR", m_working.VideoScaler,
                { { L"Spline36 (Balanced)", L"spline36" }, { L"Lanczos (Sharp)", L"lanczos" }, { L"EWA Lanczos (High quality)", L"ewa_lanczos" }, { L"Bilinear (Fastest)", L"bilinear" } });
            AddToggle(g3, L"Enable Debanding", L"Remove 8-bit color banding in dark scenes", m_working.EnableDeband);
            AddComboValue(g3, L"Dither depth", L"Output dithering precision", m_working.DitherDepth,
                { { L"Auto", L"auto" }, { L"8-bit", L"8" }, { L"10-bit", L"10" }, { L"Disabled", L"no" } });
            AddComboValue(g3, L"HDR tone mapping", L"Curve used when playing HDR on SDR display", m_working.ToneMapping,
                { { L"Auto", L"auto" }, { L"BT.2446a", L"bt.2446a" }, { L"Spline", L"spline" }, { L"Reinhard", L"reinhard" }, { L"Hable", L"hable" } });
        }
        else if (tag == L"playback_shaders")
        {
            auto g = AddGroup(L"Custom GLSL Shaders (libplacebo)");
            AddToggle(g, L"Enable custom GLSL shaders", L"Load user shader chain (e.g. Anime4K, FSRCNNX, KrigBilateral)", m_working.EnableGlslShaders);
            AddTextBox(g, L"GLSL shader paths", L"Semicolon-separated paths to .glsl shader files", m_working.ActiveShaderPreset, L"C:\\shaders\\FSRCNNX.glsl");
        }
        else if (tag == L"playback_fullscreen")
        {
            auto g = AddGroup(L"Fullscreen Behavior");
            AddToggle(g, L"Launch files in Fullscreen", L"Automatically enter Fullscreen when opening media", m_working.LaunchInFullscreen);
            AddToggle(g, L"Exit Fullscreen at end of playback", L"Return to windowed mode when playlist finishes", m_working.ExitFullscreenAtEnd);
            AddToggle(g, L"Hide title bar in Fullscreen", L"Hide floating Windows 11 title bar together with dock when idle", m_working.HideTitleBarInFullscreen);
        }
        else if (tag == L"playback_capture")
        {
            auto g = AddGroup(L"Screenshot Export (Alt+I / F5)");
            AddComboValue(g, L"Image format", L"Output file format for saved screenshots", m_working.ScreenshotFormat,
                { { L"PNG (Lossless)", L"png" }, { L"JPEG", L"jpg" }, { L"WebP", L"webp" } });
            AddIntBox(g, L"JPEG / WebP quality", L"Compression quality (1 to 100)", m_working.ScreenshotQuality, 1, 100, 5);
            AddToggle(g, L"Include subtitles in screenshot", L"Burn active subtitles into captured frame", m_working.ScreenshotIncludeSubs);
            AddTextBox(g, L"Custom output folder", L"Leave empty to save to Windows Pictures folder", m_working.ScreenshotDirectory, L"Default: Pictures");
        }
        else if (tag == L"internal_general")
        {
            auto g = AddGroup(L"Internal Demuxer & Video Processing");
            AddComboValue(g, L"Deinterlacing", L"Hardware/filter deinterlace mode for interlaced broadcasts", m_working.DeinterlaceMode,
                { { L"Auto", L"auto" }, { L"Off", L"no" }, { L"Force On", L"yes" } });
            AddIntBox(g, L"Demuxer cache size (MB)", L"Memory buffer for network streams and instant seeking", m_working.DemuxerCacheMb, 16, 2048, 16);
            AddIntBox(g, L"Read-ahead buffer (seconds)", L"How many seconds to buffer ahead", m_working.ReadAheadSeconds, 1, 600, 5);
        }
        else if (tag == L"internal_audio")
        {
            auto g = AddGroup(L"Audio Switcher & WASAPI Output");
            AddToggle(g, L"WASAPI Exclusive mode", L"Bit-exact audio output bypassing Windows mixer", m_working.AudioExclusive);
            AddToggle(g, L"Pitch correction on speed change", L"Keep natural voices when playing faster or slower (scaletempo2)", m_working.AudioPitchCorrection);
            AddToggle(g, L"Audio loudness normalization (dynaudnorm)", L"Boost quiet dialogue and level loud explosions", m_working.AudioNormalize);
            AddComboValue(g, L"Speaker channel layout", L"Output channel downmix / passthrough layout", m_working.AudioChannels,
                { { L"Auto Safe", L"auto-safe" }, { L"Stereo (2.0)", L"stereo" }, { L"Surround 5.1", L"5.1" }, { L"Surround 7.1", L"7.1" } });
            AddIntBox(g, L"Audio delay (ms)", L"Sync offset (+ / - hotkeys adjust by 50ms)", m_working.AudioDelayMs, -60000, 60000, 50);
            AddIntBox(g, L"Maximum volume boost (%)", L"Allow software amplification up to 200%", m_working.MaxVolumePercent, 100, 200, 10);
        }
        else if (tag == L"external_filters")
        {
            auto g = AddGroup(L"Custom Filter Chains (FFmpeg / libavfilter)");
            AddTextBox(g, L"Custom video filter (vf)", L"Appended after VSR (e.g. lavfi=[unsharp=5:5:0.8])", m_working.CustomVideoFilter, L"Optional mpv vf string");
            AddTextBox(g, L"Custom audio filter (af)", L"Appended to audio graph (e.g. lavfi=[equalizer=...])", m_working.CustomAudioFilter, L"Optional mpv af string");
        }
        else if (tag == L"subtitles_general")
        {
            auto g = AddGroup(L"Subtitle Loading & Sync");
            AddToggle(g, L"Auto-load external subtitles", L"Automatically discover matching .ass / .srt / .vtt files", m_working.AutoLoadSubtitles);
            AddComboValue(g, L"Auto-load matching mode", L"How strictly filenames must match the video", m_working.SubAutoMode,
                { { L"Fuzzy (Recommended)", L"fuzzy" }, { L"Exact filename only", L"exact" }, { L"All subtitles in folder", L"all" }, { L"Disabled", L"no" } });
            AddToggle(g, L"Show subtitles by default", L"Initial subtitle visibility (hotkey: W)", m_working.SubVisibleByDefault);
            AddIntBox(g, L"Subtitle delay (ms)", L"Sync offset (F1 / F2 hotkeys adjust by 100ms)", m_working.SubtitleDelayMs, -60000, 60000, 100);
            AddTextBox(g, L"Subtitle search paths", L"Semicolon-separated relative directories", m_working.SubSearchPaths, L".;subtitles;subs");
        }
        else if (tag == L"subtitles_style")
        {
            auto g = AddGroup(L"Default Subtitle Typography (libass)");
            AddTextBox(g, L"Font family", L"Font used for plain-text .srt / .vtt subtitles", m_working.SubFontFamily, L"Segoe UI");
            AddIntBox(g, L"Font size", L"Virtual 720p canvas font height (16 to 120)", m_working.SubFontSize, 16, 120, 2);
            AddToggle(g, L"Bold font", L"Render text subtitles in bold weight", m_working.SubBold);
            AddIntBox(g, L"Outline / border size", L"Thickness of text outline (0 to 10)", m_working.SubBorderSize, 0, 10, 1);
            AddIntBox(g, L"Drop shadow offset", L"Shadow depth behind subtitle text (0 to 10)", m_working.SubShadowOffset, 0, 10, 1);
            AddIntBox(g, L"Vertical position (%)", L"Screen vertical anchor (0=top, 100=bottom)", m_working.SubVerticalPos, 0, 100, 1);
            AddComboValue(g, L"Override ASS/SSA styles", L"Control whether default style overrides embedded ASS styling", m_working.SubAssOverride,
                { { L"No (Respect ASS script)", L"no" }, { L"Yes (Override font/pos)", L"yes" }, { L"Force (Full override)", L"force" }, { L"Strip all ASS tags", L"strip" } });
        }
        else if (tag == L"subtitles_misc")
        {
            auto g = AddGroup(L"Subtitle Scaling & Timing");
            AddToggle(g, L"Scale subtitles with window size", L"Keep consistent visual size regardless of video resolution", m_working.SubScaleByWindow);
            AddDoubleBox(g, L"Subtitle scale multiplier", L"Global subtitle size factor (0.25 to 3.0)", m_working.SubScaleFactor, 0.25, 3.0, 0.1);
            AddToggle(g, L"Fix subtitle timing overlaps", L"Smooth out minor timestamp gaps/overlaps in SRT files", m_working.SubFixTiming);
        }
        else if (tag == L"subtitles_ai")
        {
            auto g1 = AddGroup(L"On-Device Windows AI Stack (Parakeet v3 INT8 + Hy-MT2-1.8B + Qwen3.5-4B)");
            AddComboValue(g1, L"Target translation & chapters language", L"Auto matches your Windows 11 system language", m_working.AiTargetLanguage,
                {
                    { L"Auto (Windows System)", L"auto" },
                    { L"Русский (Russian)", L"ru" },
                    { L"English", L"en" },
                    { L"Українська (Ukrainian)", L"uk" },
                    { L"Deutsch (German)", L"de" },
                    { L"Français (French)", L"fr" },
                    { L"Español (Spanish)", L"es" },
                    { L"中文 (Chinese)", L"zh" },
                    { L"日本語 (Japanese)", L"ja" }
                });
            AddComboValue(g1, L"Compute device (llama.cpp)", L"CUDA for NVIDIA RTX GPUs, Vulkan for AMD/Intel, or CPU", m_working.AiComputeDevice,
                { { L"NVIDIA CUDA (RTX GPU)", L"cuda" }, { L"Vulkan GPU", L"vulkan" }, { L"CPU", L"cpu" } });
            AddToggle(g1, L"Translate generated subtitles (Hy-MT2-1.8B GGUF)", L"Creates translated <video>.<lang>.srt preserving exact timecodes", m_working.AiTranslateSubtitles);
            AddToggle(g1, L"Generate chapters / timecodes (Qwen3.5-4B GGUF)", L"Creates <video>.chapters.txt and loads chapters into player", m_working.AiGenerateChapters);
            AddToggle(g1, L"Export timestamped transcript (.transcript.txt)", L"Saves full speech-to-text transcript automatically", m_working.AiExportTranscript);
            AddTextBox(g1, L"Transcript export folder", L"Leave empty to save beside the video file", m_working.AiTranscriptDirectory, L"Default: Beside video");

            auto g2 = AddGroup(L"Local Model Cache (%LOCALAPPDATA%\\MpcWin11\\ai)");
            AddActionRow(g2,
                L"Download & prepare AI models (~4.7 GB total)",
                L"Parakeet TDT 0.6B v3 INT8 ONNX + Silero VAD (~600 MB), Hy-MT2-1.8B Q4_K_M (~1.1 GB), Qwen3.5-4B Q4_K_M (~3.0 GB), llama.cpp x64",
                L"Setup AI Models", true, [this]()
                {
                    std::wstring exeBuf(32768, L'\0');
                    DWORD len = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
                    exeBuf.resize(len);
                    std::filesystem::path scriptPath = std::filesystem::path(exeBuf).parent_path() / L"scripts" / L"ai_pipeline.py";
                    std::wstring dev = m_working.AiComputeDevice;
                    if (dev != L"cuda" && dev != L"vulkan" && dev != L"cpu") dev = L"cuda";
                    std::wstring cmdArgs = L"/k python \"" + scriptPath.wstring() + L"\" --setup-only --device " + dev;
                    ShellExecuteW(nullptr, L"open", L"cmd.exe", cmdArgs.c_str(), nullptr, SW_SHOWNORMAL);
                    ShowSettingsStatus(InfoBarSeverity::Informational, L"AI Model Setup started", L"Downloading ONNX & GGUF models in terminal window.");
                });
        }
        else if (tag == L"tweaks")
        {
            auto g = AddGroup(L"Seek Jumps & Responsiveness");
            AddToggle(g, L"Fast seek (on keyframe)", L"Instant seeking to nearest keyframe instead of exact frame decode", m_working.FastSeekKeyframes);
            AddIntBox(g, L"Small jump (Shift + Left/Right, sec)", L"Fine seek interval in seconds", m_working.SeekStepSmallSeconds, 1, 30, 1);
            AddIntBox(g, L"Medium jump (Left/Right, sec)", L"Standard seek interval in seconds", m_working.SeekStepSeconds, 1, 120, 1);
            AddIntBox(g, L"Large jump (sec)", L"Large seek interval in seconds", m_working.SeekStepLargeSeconds, 10, 300, 5);
        }
        else if (tag == L"miscellaneous")
        {
            auto g1 = AddGroup(L"Color Control Defaults");
            AddIntBox(g1, L"Brightness", L"-100 to +100 (0 = default)", m_working.ColorBrightness, -100, 100, 5);
            AddIntBox(g1, L"Contrast", L"-100 to +100 (0 = default)", m_working.ColorContrast, -100, 100, 5);
            AddIntBox(g1, L"Saturation", L"-100 to +100 (0 = default)", m_working.ColorSaturation, -100, 100, 5);
            AddIntBox(g1, L"Gamma", L"-100 to +100 (0 = default)", m_working.ColorGamma, -100, 100, 5);

            auto g2 = AddGroup(L"Settings Management");
            AddActionRow(g2, L"Reset all settings to factory defaults", L"Restores all 25 Options pages to clean Windows 11 defaults (click Apply or OK to save)", L"Reset defaults", false, [this]()
            {
                ContentDialog dialog;
                dialog.XamlRoot(SettingsRootGrid().XamlRoot());
                dialog.Title(box_value(L"Reset all settings?"));
                dialog.Content(box_value(L"All options will return to factory defaults. Nothing is saved until you click Apply or OK."));
                dialog.PrimaryButtonText(L"Reset defaults");
                dialog.CloseButtonText(L"Cancel");
                dialog.DefaultButton(ContentDialogButton::Close);
                dialog.PrimaryButtonClick([this](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
                {
                    m_working = ::MpcWin11::Config::AppSettings{};
                    ApplyThemeToWindow(m_working.ThemeMode);
                    RenderPage(m_activeTag);
                    ShowSettingsStatus(InfoBarSeverity::Informational, L"Defaults loaded", L"Click Apply or OK to save, or Cancel to discard.");
                });
                dialog.ShowAsync();
            });
        }
        else if (tag == L"advanced")
        {
            auto g = AddGroup(L"Advanced Synchronization & Color Management");
            AddComboValue(g, L"Video synchronization mode", L"audio (default) or display-resample (smooth motion on matching refresh rates)", m_working.VideoSyncMode,
                { { L"Audio clock (Default)", L"audio" }, { L"Display resample (Smooth)", L"display-resample" }, { L"Desync", L"desync" } });
            AddToggle(g, L"Temporal interpolation (Smooth motion)", L"Reduce judder when video-sync is display-resample", m_working.EnableInterpolation);
            AddToggle(g, L"Auto-load Windows ICC display profile", L"Enable color-managed output for wide-gamut monitors", m_working.IccProfileAuto);
            AddToggle(g, L"GPU shader cache", L"Cache compiled libplacebo shaders on disk for instant startup", m_working.GpuShaderCache);
        }
    }

    void SettingsWindow::RegisterOpenWithAction()
    {
        std::wstring exe(32768, L'\0');
        DWORD len = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        if (len == 0)
        {
            ShowSettingsStatus(InfoBarSeverity::Error, L"Registration failed", L"Could not resolve executable path.");
            return;
        }
        exe.resize(len);
        const std::wstring cmd = L"\"" + exe + L"\" \"%1\"";
        const std::wstring icon = L"\"" + exe + L"\",0";

        auto writeStr = [](const std::wstring& subKey, const wchar_t* valueName, const std::wstring& data) -> bool
        {
            HKEY hKey = nullptr;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS)
            {
                return false;
            }
            const DWORD cb = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
            LONG rc = RegSetValueExW(hKey, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()), cb);
            RegCloseKey(hKey);
            return rc == ERROR_SUCCESS;
        };

        bool ok = writeStr(L"Software\\Classes\\MpcWin11.Media", nullptr, L"MPC-HC Win11 Media File");
        ok = ok && writeStr(L"Software\\Classes\\MpcWin11.Media\\DefaultIcon", nullptr, icon);
        ok = ok && writeStr(L"Software\\Classes\\MpcWin11.Media\\shell\\open\\command", nullptr, cmd);
        ok = ok && writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe", L"FriendlyAppName", L"MPC-HC Win11");
        ok = ok && writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe\\DefaultIcon", nullptr, icon);
        ok = ok && writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe\\shell\\open\\command", nullptr, cmd);

        static constexpr const wchar_t* kExts[] = {
            L".mp4", L".m4v", L".mov", L".mkv", L".avi", L".wmv", L".webm", L".flv", L".ts", L".m2ts",
            L".mp3", L".flac", L".wav", L".aac", L".m4a", L".ogg", L".opus", L".wma"
        };
        for (const wchar_t* ext : kExts)
        {
            writeStr(std::wstring(L"Software\\Classes\\") + ext + L"\\OpenWithProgids", L"MpcWin11.Media", L"");
            writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe\\SupportedTypes", ext, L"");
        }

        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        ShowSettingsStatus(
            ok ? InfoBarSeverity::Success : InfoBarSeverity::Error,
            ok ? L"Registered in Windows 11 Open With" : L"Registration incomplete",
            ok ? hstring{ L"18 media extensions registered for " + exe } : L"Failed writing to HKCU\\Software\\Classes.");
    }

    void SettingsWindow::CommitWorkingCopy()
    {
        m_settingsStore.Data() = m_working;
        bool saved = m_settingsStore.Save();
        ::MpcWin11::Core::Localization::SetLanguage(m_working.UiLanguage);
        ApplyLocalizationToChrome();
        RenderPage(m_activeTag);
        if (m_onApplied)
        {
            m_onApplied();
        }
        if (!saved)
        {
            ShowSettingsStatus(InfoBarSeverity::Error, L"Failed to save settings", L"Check write permissions for settings.json (read-only folder?).");
        }
    }

    void SettingsWindow::SettingsRootGrid_KeyDown(IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e)
    {
        if (e.Key() == winrt::Windows::System::VirtualKey::Escape)
        {
            // Esc == Cancel (same discard semantics as Cancel button / X via OnWindowClosed).
            m_cancelled = true;
            e.Handled(true);
            Close();
        }
    }

    void SettingsWindow::Ok_Click(IInspectable const&, RoutedEventArgs const&)
    {
        CommitWorkingCopy();
        m_savedExplicitly = true;
        Close();
    }

    void SettingsWindow::Cancel_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_cancelled = true;
        Close();
    }

    void SettingsWindow::Apply_Click(IInspectable const&, RoutedEventArgs const&)
    {
        CommitWorkingCopy();
        m_savedExplicitly = true;
        ShowSettingsStatus(InfoBarSeverity::Success, L"Settings applied", L"Saved to settings.json and applied live.");
    }

    void SettingsWindow::OnWindowClosed(IInspectable const&, WindowEventArgs const&)
    {
        // Standard Windows dialog semantics: closing via X discards uncommitted changes.
        // Only OK and Apply commit m_working to disk.
        m_cancelled = true;
    }

    void SettingsWindow::SettingsNavView_SelectionChanged(NavigationView const&, NavigationViewSelectionChangedEventArgs const& args)
    {
        auto item = args.SelectedItemContainer();
        if (!item) return;

        auto tag = item.Tag().try_as<hstring>();
        if (!tag) return;

        if (auto label = item.Content().try_as<hstring>())
        {
            // Title as "Parent > Page" (bare "General" is ambiguous across sections).
            // Sub-item tags are unique per section (a parent shares its first child's tag),
            // so a sub-item tag match identifies the parent unambiguously.
            std::wstring title{ label->c_str() };
            const std::wstring selectedTag{ tag->c_str() };
            const auto topItems = SettingsNavView().MenuItems();
            for (uint32_t i = 0; i < topItems.Size() && title == label->c_str(); ++i)
            {
                if (auto top = topItems.GetAt(i).try_as<NavigationViewItem>())
                {
                    for (auto const& subObj : top.MenuItems())
                    {
                        auto sub = subObj.try_as<NavigationViewItem>();
                        if (!sub) continue;
                        auto subTag = sub.Tag().try_as<hstring>();
                        if (subTag && std::wstring{ subTag->c_str() } == selectedTag)
                        {
                            if (auto parentLabel = top.Content().try_as<hstring>())
                            {
                                title = std::wstring{ parentLabel->c_str() } + L" > " + title;
                            }
                            break;
                        }
                    }
                }
            }
            SectionTitleText().Text(hstring{ title });
        }
        RenderPage(std::wstring{ tag->c_str() });
    }
}
