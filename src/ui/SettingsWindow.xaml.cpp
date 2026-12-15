#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif

#include "../../resource.h"
#include "../core/Localization.h"
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <ShlObj.h>
#include <shellapi.h>
#include <cmath>
#include <cwctype>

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
        ::MpcWin11::Core::Localization::SetLanguage(m_settingsStore.Data().UiLanguage);

        // Instant apply: a single debounced timer coalesces bursts of edits
        // (typing, spinning) into one Save + ApplySettings round-trip.
        m_instantTimer = DispatcherTimer{};
        m_instantTimer.Interval(std::chrono::milliseconds(400));
        {
            auto weak = get_weak();
            m_instantTimer.Tick([weak](IInspectable const&, IInspectable const&)
            {
                if (auto strong = weak.get())
                {
                    strong->m_instantTimer.Stop();
                    bool saved = strong->m_settingsStore.Save();
                    if (!saved)
                    {
                        strong->ShowSettingsStatus(InfoBarSeverity::Error, L"Failed to save settings", L"Check write permissions for settings.json (read-only folder?).");
                    }
                    if (strong->m_onApplied)
                    {
                        strong->m_onApplied();
                    }
                }
            });
        }

        ApplyBackdropToWindow(m_settingsStore.Data().BackdropMode);
        ApplyThemeToWindow(m_settingsStore.Data().ThemeMode);
        ApplyLocalizationToChrome();
        RenderPage(L"general");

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

    void SettingsWindow::ApplyBackdropToWindow(int32_t backdropMode)
    {
        // Native Windows 11 SystemBackdrop (0=MicaAlt, 1=MicaBase, 2=DesktopAcrylic), as in MainWindow.
        if (backdropMode == 1)
        {
            Media::MicaBackdrop mb;
            mb.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::Base);
            SystemBackdrop(mb);
        }
        else if (backdropMode == 2)
        {
            SystemBackdrop(Media::DesktopAcrylicBackdrop{});
        }
        else
        {
            Media::MicaBackdrop mb;
            mb.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::BaseAlt);
            SystemBackdrop(mb);
        }
    }

    void SettingsWindow::ApplyLocalizationToChrome()
    {
        using ::MpcWin11::Core::L10n;
        SettingsTitleBar().Title(hstring{ L10n("options") });
        SettingsSearchBox().PlaceholderText(hstring{ L10n("settings_search") });

        auto topItems = SettingsNavView().MenuItems();
        const char* topKeys[] = { "nav_general", "nav_interface", "nav_playback", "nav_video", "nav_audio", "nav_subtitles", "nav_advanced" };
        for (uint32_t i = 0; i < topItems.Size(); ++i)
        {
            if (auto top = topItems.GetAt(i).try_as<NavigationViewItem>())
            {
                if (i < 7) top.Content(box_value(hstring{ L10n(topKeys[i]) }));
                for (auto const& subObj : top.MenuItems())
                {
                    if (auto sub = subObj.try_as<NavigationViewItem>())
                    {
                        auto tag = sub.Tag().try_as<hstring>();
                        if (!tag) continue;
                        std::wstring t{ tag->c_str() };
                        const char* key = nullptr;
                        if (t == L"general") key = "nav_general";
                        else if (t == L"iface_appearance") key = "nav_appearance";
                        else if (t == L"iface_toolbar") key = "nav_toolbar";
                        else if (t == L"iface_input") key = "nav_input";
                        else if (t == L"playback_main") key = "nav_playback";
                        else if (t == L"playback_capture") key = "nav_capture";
                        else if (t == L"video_main") key = "nav_video";
                        else if (t == L"audio_main") key = "nav_audio";
                        else if (t == L"subs_main") key = "nav_subtitles";
                        else if (t == L"subs_ai") key = "nav_sub_ai";
                        else if (t == L"adv_tuning") key = "nav_tuning";
                        else if (t == L"about") key = "nav_about";
                        if (key) sub.Content(box_value(hstring{ L10n(key) }));
                    }
                }
            }
        }
    }

    void SettingsWindow::ApplyThemeToWindow(int32_t themeMode)
    {
        // Per-root only: Application::Current().RequestedTheme is gated by
        // LimitedAccessFeatures in unpackaged apps and throws (see MainWindow).
        if (themeMode == 1) SettingsRootGrid().RequestedTheme(ElementTheme::Dark);
        else if (themeMode == 2) SettingsRootGrid().RequestedTheme(ElementTheme::Light);
        else SettingsRootGrid().RequestedTheme(ElementTheme::Default);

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

        // Subtitle TextBlocks hold a Lookup() brush snapshot (MakeSettingRow, tagged
        // "subtitle"); re-lookup it under the new theme by walking the page content
        // recursively, without rebuilding the page (which would lose focus).
        if (auto brush = Application::Current().Resources().Lookup(box_value(L"TextFillColorSecondaryBrush")).try_as<Media::Brush>())
        {
            std::function<void(DependencyObject const&)> walk = [&](DependencyObject const& node)
            {
                if (auto tb = node.try_as<TextBlock>())
                {
                    if (auto tag = tb.Tag().try_as<hstring>())
                    {
                        if (std::wstring{ tag->c_str() } == L"subtitle")
                        {
                            tb.Foreground(brush);
                        }
                    }
                }
                const int32_t count = Media::VisualTreeHelper::GetChildrenCount(node);
                for (int32_t i = 0; i < count; ++i)
                {
                    walk(Media::VisualTreeHelper::GetChild(node, i));
                }
            };
            walk(PageContentHost());
        }
    }

    void SettingsWindow::ShowSettingsStatus(InfoBarSeverity severity, hstring const& title, hstring const& message)
    {
        SettingsInfoBar().Severity(severity);
        SettingsInfoBar().Title(title);
        SettingsInfoBar().Message(message);
        SettingsInfoBar().IsOpen(true);
    }

    void SettingsWindow::ScheduleInstantApply()
    {
        // Debounce: restart the 400ms timer so a burst of edits coalesces into
        // a single Save + MainWindow ApplySettings call.
        if (m_instantTimer)
        {
            m_instantTimer.Stop();
            m_instantTimer.Start();
        }
    }

    static FrameworkElement FindByAutomationId(DependencyObject const& root, std::wstring const& automationId)
    {
        if (!root || automationId.empty()) return nullptr;
        if (auto fe = root.try_as<FrameworkElement>())
        {
            if (std::wstring{ Automation::AutomationProperties::GetAutomationId(fe).c_str() } == automationId)
            {
                return fe;
            }
        }
        const int32_t count = Media::VisualTreeHelper::GetChildrenCount(root);
        for (int32_t i = 0; i < count; ++i)
        {
            if (auto found = FindByAutomationId(Media::VisualTreeHelper::GetChild(root, i), automationId))
            {
                return found;
            }
        }
        return nullptr;
    }

    std::wstring SettingsWindow::GetFocusedAutomationId()
    {
        auto focused = Microsoft::UI::Xaml::Input::FocusManager::GetFocusedElement(SettingsRootGrid().XamlRoot());
        if (!focused) return {};
        if (auto fe = focused.try_as<FrameworkElement>())
        {
            return Automation::AutomationProperties::GetAutomationId(fe).c_str();
        }
        return {};
    }

    void SettingsWindow::FocusByAutomationId(std::wstring const& automationId)
    {
        if (automationId.empty()) return;
        if (auto el = FindByAutomationId(PageContentHost(), automationId))
        {
            el.StartBringIntoView();
            el.Focus(FocusState::Programmatic);
        }
    }

    // ---- 100% Native WinUI 3 Control Builders ----

    StackPanel SettingsWindow::AddGroup(std::wstring const& header, bool expanded)
    {
        (void)expanded; // groups are always visible card sections now (no Expander)

        StackPanel group;
        group.Spacing(6);
        group.HorizontalAlignment(HorizontalAlignment::Stretch);

        TextBlock headerTb;
        headerTb.Text(hstring{ header });
        headerTb.Style(Application::Current().Resources().Lookup(box_value(L"BodyStrongTextBlockStyle")).try_as<Style>());
        headerTb.Margin(Thickness{ 0, 6, 0, 2 });
        group.Children().Append(headerTb);

        StackPanel body;
        body.Spacing(10);
        body.HorizontalAlignment(HorizontalAlignment::Stretch);
        group.Children().Append(body);

        PageContentHost().Children().Append(group);
        return body;
    }

    static Border MakeSettingRow(std::wstring const& title, std::wstring const& subtitle, FrameworkElement const& control)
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
            tbSub.Tag(box_value(L"subtitle"));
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

        Border card;
        card.Child(row);
        card.Background(Application::Current().Resources().Lookup(box_value(L"CardBackgroundFillColorDefaultBrush")).try_as<Media::Brush>());
        card.BorderBrush(Application::Current().Resources().Lookup(box_value(L"CardStrokeColorDefaultBrush")).try_as<Media::Brush>());
        card.BorderThickness(Thickness{ 1, 1, 1, 1 });
        card.CornerRadius(CornerRadius{ 8, 8, 8, 8 });
        card.Padding(Thickness{ 14, 10, 14, 10 });
        card.HorizontalAlignment(HorizontalAlignment::Stretch);
        return card;
    }

    static StackPanel RowLabels(Border const& card)
    {
        if (auto grid = card.Child().try_as<Grid>())
        {
            if (grid.Children().Size() > 0)
            {
                return grid.Children().GetAt(0).try_as<StackPanel>();
            }
        }
        return nullptr;
    }

    // No TextFillColorCriticalBrush exists in this WinUI version (Lookup throws and
    // fail-fasts the process), so validation errors use a theme-aware solid brush.
    static Media::Brush MakeErrorBrush(bool darkTheme)
    {
        Media::SolidColorBrush brush;
        Windows::UI::Color color{};
        color.A = 255;
        if (darkTheme)
        {
            color.R = 255;
            color.G = 153;
            color.B = 164;
        }
        else
        {
            color.R = 196;
            color.G = 43;
            color.B = 28;
        }
        brush.Color(color);
        return brush;
    }

    static std::wstring FormatBound(double value)
    {
        if (std::isfinite(value) && value == std::floor(value) && std::abs(value) < 1e9)
        {
            return std::to_wstring(static_cast<int64_t>(value));
        }
        wchar_t buf[64]{};
        swprintf_s(buf, L"%.2f", std::isfinite(value) ? value : 0.0);
        std::wstring s{ buf };
        while (!s.empty() && (s.back() == L'0' || s.back() == L'.'))
        {
            if (s.back() == L'.')
            {
                s.pop_back();
                break;
            }
            s.pop_back();
        }
        return s;
    }

    void SettingsWindow::AddToggle(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, bool& field, std::wstring const& automationId, std::function<void(bool)> extra)
    {
        ToggleSwitch ts;
        ts.IsOn(field);
        ts.VerticalAlignment(VerticalAlignment::Center);
        if (!automationId.empty()) Automation::AutomationProperties::SetAutomationId(ts, hstring{ automationId });
        bool* ptr = &field;
        ts.Toggled([this, ptr, extra](IInspectable const& s, RoutedEventArgs const&)
        {
            bool val = s.as<ToggleSwitch>().IsOn();
            *ptr = val;
            if (extra) extra(val);
            ScheduleInstantApply();
        });
        Border row = MakeSettingRow(title, subtitle, ts);
        // Clicking the label column flips the switch (same Toggled -> instant apply
        // path). Clicking the switch itself is handled by the switch, not duplicated.
        if (auto labels = RowLabels(row))
        {
            labels.Tapped([ts](IInspectable const&, Microsoft::UI::Xaml::Input::TappedRoutedEventArgs const&)
            {
                ts.IsOn(!ts.IsOn());
            });
        }
        parent.Children().Append(row);
    }

    void SettingsWindow::AddIntBox(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, double minVal, double maxVal, double step, std::wstring const& automationId)
    {
        NumberBox nb;
        nb.MinWidth(148);
        nb.Minimum(minVal);
        nb.Maximum(maxVal);
        nb.SmallChange(step);
        nb.Value(static_cast<double>(field));
        nb.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Compact);
        nb.VerticalAlignment(VerticalAlignment::Center);
        if (!automationId.empty()) Automation::AutomationProperties::SetAutomationId(nb, hstring{ automationId });
        int32_t* ptr = &field;

        TextBlock errorTb;
        errorTb.Style(Application::Current().Resources().Lookup(box_value(L"CaptionTextBlockStyle")).try_as<Style>());
        errorTb.Foreground(MakeErrorBrush(SettingsRootGrid().ActualTheme() == ElementTheme::Dark));
        errorTb.TextWrapping(TextWrapping::Wrap);
        errorTb.Visibility(Visibility::Collapsed);

        nb.ValueChanged([this, ptr, errorTb, minVal, maxVal](NumberBox const&, NumberBoxValueChangedEventArgs const& args)
        {
            double v = args.NewValue();
            if (std::isfinite(v) && v >= minVal && v <= maxVal)
            {
                *ptr = static_cast<int32_t>(std::lround(v));
                errorTb.Visibility(Visibility::Collapsed);
                ScheduleInstantApply();
            }
        });
        nb.LostFocus([this, ptr, errorTb, minVal, maxVal](IInspectable const& s, RoutedEventArgs const&)
        {
            auto box = s.as<NumberBox>();
            double v = box.Value();
            if (!std::isfinite(v) || v < minVal || v > maxVal)
            {
                // Roll back first: setting Value re-enters ValueChanged, which hides the error.
                box.Value(static_cast<double>(*ptr));
                errorTb.Text(L"Must be between " + hstring{ FormatBound(minVal) } + L" and " + hstring{ FormatBound(maxVal) } + L" \u2014 not saved");
                errorTb.Visibility(Visibility::Visible);
            }
            else
            {
                *ptr = static_cast<int32_t>(std::lround(v));
                errorTb.Visibility(Visibility::Collapsed);
                ScheduleInstantApply();
            }
        });

        StackPanel wrapper;
        wrapper.Spacing(2);
        wrapper.HorizontalAlignment(HorizontalAlignment::Stretch);
        wrapper.Children().Append(MakeSettingRow(title, subtitle, nb));
        wrapper.Children().Append(errorTb);
        parent.Children().Append(wrapper);
    }

    void SettingsWindow::AddDoubleBox(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, double& field, double minVal, double maxVal, double step, std::wstring const& automationId)
    {
        NumberBox nb;
        nb.MinWidth(148);
        nb.Minimum(minVal);
        nb.Maximum(maxVal);
        nb.SmallChange(step);
        nb.Value(field);
        nb.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Compact);
        nb.VerticalAlignment(VerticalAlignment::Center);
        if (!automationId.empty()) Automation::AutomationProperties::SetAutomationId(nb, hstring{ automationId });
        double* ptr = &field;

        TextBlock errorTb;
        errorTb.Style(Application::Current().Resources().Lookup(box_value(L"CaptionTextBlockStyle")).try_as<Style>());
        errorTb.Foreground(MakeErrorBrush(SettingsRootGrid().ActualTheme() == ElementTheme::Dark));
        errorTb.TextWrapping(TextWrapping::Wrap);
        errorTb.Visibility(Visibility::Collapsed);

        nb.ValueChanged([this, ptr, errorTb, minVal, maxVal](NumberBox const&, NumberBoxValueChangedEventArgs const& args)
        {
            double v = args.NewValue();
            if (std::isfinite(v) && v >= minVal && v <= maxVal)
            {
                *ptr = v;
                errorTb.Visibility(Visibility::Collapsed);
                ScheduleInstantApply();
            }
        });
        nb.LostFocus([this, ptr, errorTb, minVal, maxVal](IInspectable const& s, RoutedEventArgs const&)
        {
            auto box = s.as<NumberBox>();
            double v = box.Value();
            if (!std::isfinite(v) || v < minVal || v > maxVal)
            {
                // Roll back first: setting Value re-enters ValueChanged, which hides the error.
                box.Value(*ptr);
                errorTb.Text(L"Must be between " + hstring{ FormatBound(minVal) } + L" and " + hstring{ FormatBound(maxVal) } + L" \u2014 not saved");
                errorTb.Visibility(Visibility::Visible);
            }
            else
            {
                *ptr = v;
                errorTb.Visibility(Visibility::Collapsed);
                ScheduleInstantApply();
            }
        });

        StackPanel wrapper;
        wrapper.Spacing(2);
        wrapper.HorizontalAlignment(HorizontalAlignment::Stretch);
        wrapper.Children().Append(MakeSettingRow(title, subtitle, nb));
        wrapper.Children().Append(errorTb);
        parent.Children().Append(wrapper);
    }

    void SettingsWindow::AddComboIndex(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, std::vector<std::wstring> const& options, std::wstring const& automationId, std::function<void(int32_t)> extra)
    {
        ComboBox cb;
        cb.MinWidth(200);
        cb.MaxWidth(320);
        cb.HorizontalAlignment(HorizontalAlignment::Right);
        cb.VerticalAlignment(VerticalAlignment::Center);
        if (!automationId.empty()) Automation::AutomationProperties::SetAutomationId(cb, hstring{ automationId });
        for (auto const& opt : options)
        {
            ComboBoxItem item;
            item.Content(box_value(hstring{ opt }));
            cb.Items().Append(item);
        }
        int32_t safeIdx = (field >= 0 && field < static_cast<int32_t>(options.size())) ? field : 0;
        cb.SelectedIndex(safeIdx);
        int32_t* ptr = &field;
        cb.SelectionChanged([this, ptr, extra](IInspectable const& s, SelectionChangedEventArgs const&)
        {
            int32_t idx = s.as<ComboBox>().SelectedIndex();
            if (idx >= 0)
            {
                *ptr = idx;
                if (extra) extra(idx);
                ScheduleInstantApply();
            }
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, cb));
    }

    void SettingsWindow::AddComboValue(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::vector<std::pair<std::wstring, std::wstring>> const& options, std::wstring const& automationId, std::function<void(std::wstring const&)> extra)
    {
        ComboBox cb;
        cb.MinWidth(200);
        cb.MaxWidth(320);
        cb.HorizontalAlignment(HorizontalAlignment::Right);
        cb.VerticalAlignment(VerticalAlignment::Center);
        if (!automationId.empty()) Automation::AutomationProperties::SetAutomationId(cb, hstring{ automationId });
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
        cb.SelectionChanged([this, ptr, extra](IInspectable const& s, SelectionChangedEventArgs const&)
        {
            if (auto item = s.as<ComboBox>().SelectedItem().try_as<ComboBoxItem>())
            {
                if (auto tag = item.Tag().try_as<hstring>())
                {
                    *ptr = tag->c_str();
                    if (extra) extra(*ptr);
                    ScheduleInstantApply();
                }
            }
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, cb));
    }

    void SettingsWindow::AddTextBox(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::wstring const& placeholder, std::wstring const& automationId)
    {
        TextBox tb;
        tb.MinWidth(200);
        tb.MaxWidth(360);
        tb.Text(hstring{ field });
        if (!placeholder.empty()) tb.PlaceholderText(hstring{ placeholder });
        tb.VerticalAlignment(VerticalAlignment::Center);
        if (!automationId.empty()) Automation::AutomationProperties::SetAutomationId(tb, hstring{ automationId });
        std::wstring* ptr = &field;
        tb.TextChanged([this, ptr](IInspectable const& s, TextChangedEventArgs const&)
        {
            *ptr = s.as<TextBox>().Text().c_str();
            ScheduleInstantApply();
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, tb));
    }

    void SettingsWindow::AddActionRow(StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring const& buttonLabel, bool accent, std::wstring const& automationId, std::function<void()> onClick)
    {
        Button btn;
        btn.Content(box_value(hstring{ buttonLabel }));
        btn.VerticalAlignment(VerticalAlignment::Center);
        if (!automationId.empty()) Automation::AutomationProperties::SetAutomationId(btn, hstring{ automationId });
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

    // ---- Settings search index ----
    // terms: lowercase title words + English synonyms; tag: new page tag;
    // automationId: control id set by the builders; display: unique suggestion text.
    struct SearchEntry
    {
        const wchar_t* terms;
        const wchar_t* tag;
        const wchar_t* automationId;
        const wchar_t* display;
    };

    static const SearchEntry kSearchIndex[] =
    {
        // General > General
        { L"autoplay auto-play auto play start playback open files launch", L"general", L"AutoPlayOnOpen", L"General \u2014 Auto-play on open" },
        { L"single instance reuse window existing wm_copydata one instance restart", L"general", L"SingleInstance", L"General \u2014 Single instance mode" },
        { L"open with associate file association register explorer formats extensions", L"general", L"RegisterOpenWith", L"General \u2014 Register in Windows 11 Open With" },
        { L"always on top ontop above windows ctrl+a", L"general", L"AlwaysOnTop", L"General \u2014 Always on top" },
        { L"title bar display filename full path app name caption", L"general", L"TitleBarDisplayMode", L"General \u2014 Title bar display" },
        { L"remember window size dimensions startup next launch resize", L"general", L"RememberWindowSize", L"General \u2014 Remember last window size" },
        { L"pause minimized minimize pausewhenminimized automatic pause", L"general", L"PauseWhenMinimized", L"General \u2014 Pause video when minimized" },
        { L"remember position resume history timestamp positions", L"general", L"RememberPosition", L"General \u2014 Remember file position" },
        { L"clear history positions timestamps erase saved resume", L"general", L"ClearSavedPositions", L"General \u2014 Clear playback position history" },
        { L"prevent display sleep system sleep screen awake setthreadexecutionstate", L"general", L"PreventDisplaySleep", L"General \u2014 Prevent display & system sleep" },
        { L"process priority above normal high priority frame drops cpu", L"general", L"HighProcessPriority", L"General \u2014 Above-normal process priority" },
        // Interface > Appearance
        { L"language locale ui language system auto russian english", L"iface_appearance", L"UiLanguage", L"Appearance \u2014 Language" },
        { L"theme dark light system mode color", L"iface_appearance", L"ThemeMode", L"Appearance \u2014 Theme" },
        { L"backdrop mica micaalt acrylic material dwm background", L"iface_appearance", L"BackdropMode", L"Appearance \u2014 Window backdrop material" },
        { L"legacy menu bar classic menu file view play", L"iface_appearance", L"ShowLegacyMenuBar", L"Appearance \u2014 Show legacy menu bar" },
        { L"seekbar seek hover preview timestamp chapter slider", L"iface_appearance", L"ShowSeekHoverPreview", L"Appearance \u2014 Show seekbar hover preview" },
        { L"remaining time duration show remaining elapsed", L"iface_appearance", L"TimeShowRemaining", L"Appearance \u2014 Show remaining time" },
        { L"hours hh:mm:ss always show hours time format", L"iface_appearance", L"TimeAlwaysShowHours", L"Appearance \u2014 Always show hours" },
        { L"smtc windows ui media keys volume flyout transport controls", L"iface_appearance", L"EnableSmtc", L"Appearance \u2014 Control via Windows UI (SMTC)" },
        { L"taskbar progress thumbnail buttons enhanced taskbar", L"iface_appearance", L"EnableTaskbarProgress", L"Appearance \u2014 Taskbar progress & thumbnail buttons" },
        // Interface > Toolbar
        { L"transport bar controls dock show controls ctrl+2", L"iface_toolbar", L"ShowControls", L"Toolbar \u2014 Show transport bar" },
        { L"seek bar timeline slider show seekbar ctrl+1", L"iface_toolbar", L"ShowSeekBar", L"Toolbar \u2014 Show seek bar" },
        { L"tracks subtitles button show tracks chapters menu", L"iface_toolbar", L"ShowTracksButton", L"Toolbar \u2014 Show Tracks & Subtitles button" },
        { L"speed button playback speed selector show rate 1.0x", L"iface_toolbar", L"ShowSpeedButton", L"Toolbar \u2014 Show Playback Speed button" },
        { L"volume slider show volume mute slider", L"iface_toolbar", L"ShowVolumeSlider", L"Toolbar \u2014 Show Volume slider" },
        { L"playlist button show playlist pane toggle", L"iface_toolbar", L"ShowPlaylistButton", L"Toolbar \u2014 Show Playlist button" },
        { L"fullscreen button show fullscreen toggle button", L"iface_toolbar", L"ShowFullscreenButton", L"Toolbar \u2014 Show Fullscreen button" },
        { L"dock full width stretch full-width transport geometry", L"iface_toolbar", L"DockFullWidth", L"Toolbar \u2014 Full-width transport bar" },
        { L"dock side margins horizontal margin px floating island", L"iface_toolbar", L"DockHorizontalMargin", L"Toolbar \u2014 Side margins (px)" },
        { L"dock bottom margin distance bottom edge", L"iface_toolbar", L"DockBottomMargin", L"Toolbar \u2014 Bottom margin (px)" },
        { L"auto-hide controls cursor fade idle hide dock", L"iface_toolbar", L"AutoHideControls", L"Toolbar \u2014 Auto-hide controls & cursor" },
        { L"auto-hide delay seconds idle timeout hide delay", L"iface_toolbar", L"AutoHideDelaySeconds", L"Toolbar \u2014 Auto-hide delay (seconds)" },
        // Interface > Input
        { L"single click play pause left click video playpause debounce", L"iface_input", L"SingleClickPlayPause", L"Input \u2014 Left click video: Play / Pause" },
        { L"double click fullscreen toggle double-click", L"iface_input", L"DoubleClickFullscreen", L"Input \u2014 Double-click video: Fullscreen" },
        { L"middle click wheel button action mute fullscreen play pause", L"iface_input", L"MiddleClickAction", L"Input \u2014 Middle click action" },
        { L"wheel action mouse wheel scroll volume seek zoom behavior", L"iface_input", L"WheelAction", L"Input \u2014 Mouse wheel action" },
        { L"ctrl wheel mouse wheel action scroll speed seek volume", L"iface_input", L"CtrlWheelAction", L"Input \u2014 Ctrl + Mouse wheel action" },
        { L"volume step wheel notch percent keys volume change", L"iface_input", L"VolumeStep", L"Input \u2014 Volume step (%)" },
        { L"keyboard shortcuts hotkeys keys reference space play pause fullscreen", L"iface_input", L"KeyboardShortcuts", L"Input \u2014 Keyboard shortcuts reference" },
        // Playback > Playback
        { L"repeat mode loop repeat one all off end playlist", L"playback_main", L"RepeatModeIndex", L"Playback \u2014 Repeat mode" },
        { L"default playback speed rate newly opened files multiplier", L"playback_main", L"DefaultPlaybackRate", L"Playback \u2014 Default playback speed" },
        { L"speed step increment ctrl+up ctrl+down adjust rate", L"playback_main", L"SpeedStep", L"Playback \u2014 Speed step" },
        { L"keep open end file final frame hold keepopenatend", L"playback_main", L"KeepOpenAtEnd", L"Playback \u2014 Keep video open at end of file" },
        { L"fast seek keyframe keyframes instant exact frame", L"playback_main", L"FastSeekKeyframes", L"Playback \u2014 Fast seek (on keyframe)" },
        { L"seek small jump fine seek shift seconds interval", L"playback_main", L"SeekStepSmallSeconds", L"Playback \u2014 Small jump (sec)" },
        { L"seek jump medium standard seconds skip interval", L"playback_main", L"SeekStepSeconds", L"Playback \u2014 Medium jump (sec)" },
        { L"launch fullscreen automatically enter fullscreen opening start", L"playback_main", L"LaunchInFullscreen", L"Playback \u2014 Launch files in Fullscreen" },
        { L"exit fullscreen end playback finish return windowed", L"playback_main", L"ExitFullscreenAtEnd", L"Playback \u2014 Exit Fullscreen at end of playback" },
        { L"hide title bar fullscreen floating dock idle", L"playback_main", L"HideTitleBarInFullscreen", L"Playback \u2014 Hide title bar in Fullscreen" },
        { L"preferred audio languages track language iso codes rus eng", L"playback_main", L"PreferredAudioLang", L"Playback \u2014 Preferred audio languages" },
        { L"preferred subtitle languages track language iso codes rus eng subs", L"playback_main", L"PreferredSubLang", L"Playback \u2014 Preferred subtitle languages" },
        // Playback > Capture
        { L"screenshot format image png jpg jpeg webp capture", L"playback_capture", L"ScreenshotFormat", L"Capture \u2014 Image format" },
        { L"screenshot quality jpeg webp quality compression percent", L"playback_capture", L"ScreenshotQuality", L"Capture \u2014 JPEG / WebP quality" },
        { L"screenshot include subtitles burn captured frame subs", L"playback_capture", L"ScreenshotIncludeSubs", L"Capture \u2014 Include subtitles in screenshot" },
        { L"screenshot directory output folder pictures custom folder save", L"playback_capture", L"ScreenshotDirectory", L"Capture \u2014 Custom output folder" },
        // Video > Video
        { L"playback backend preferred mpv media foundation mf restart libmpv libplacebo", L"video_main", L"PreferredBackend", L"Video \u2014 Playback backend" },
        { L"hardware decoding d3d11va auto safe software decode zero-copy vsr", L"video_main", L"HardwareDecoding", L"Video \u2014 Hardware decoding" },
        { L"stretch mode scaling aspect fit fill crop media foundation uniform", L"video_main", L"StretchMode", L"Video \u2014 Video scaling mode" },
        { L"video scaler luma scaler spline lanczos ewa bilinear shader kernel upscale", L"video_main", L"VideoScaler", L"Video \u2014 Luma scaler" },
        { L"deband debanding banding dark scenes 8-bit color", L"video_main", L"EnableDeband", L"Video \u2014 Enable Debanding" },
        { L"dither depth dithering precision output 8-bit 10-bit", L"video_main", L"DitherDepth", L"Video \u2014 Dither depth" },
        { L"tone mapping hdr curve sdr display bt.2446a reinhard hable", L"video_main", L"ToneMapping", L"Video \u2014 HDR tone mapping" },
        { L"deinterlace deinterlacing interlaced broadcasts filter mode", L"video_main", L"DeinterlaceMode", L"Video \u2014 Deinterlacing" },
        { L"nvidia vsr video super resolution upscale tensor core ai hotkey v rtx", L"video_main", L"EnableNvidiaVsr", L"Video \u2014 NVIDIA RTX Video Super Resolution (VSR)" },
        { L"vsr scale factor upscale 1.5x 2.0x auto multiplier nvidia", L"video_main", L"NvidiaVsrScaleMode", L"Video \u2014 VSR scale factor" },
        { L"nvidia true hdr hdr sdr-to-hdr tensor core conversion rtx", L"video_main", L"EnableNvidiaTrueHdr", L"Video \u2014 NVIDIA RTX Video HDR (True HDR)" },
        { L"color brightness -100 +100 default adjustments", L"video_main", L"ColorBrightness", L"Video \u2014 Brightness" },
        { L"color contrast -100 +100 default adjustments", L"video_main", L"ColorContrast", L"Video \u2014 Contrast" },
        { L"color saturation -100 +100 vivid default adjustments", L"video_main", L"ColorSaturation", L"Video \u2014 Saturation" },
        { L"color gamma -100 +100 default adjustments", L"video_main", L"ColorGamma", L"Video \u2014 Gamma" },
        { L"glsl shaders custom shader chain anime4k fsrcnnx libplacebo enable", L"video_main", L"EnableGlslShaders", L"Video \u2014 Enable custom GLSL shaders" },
        { L"glsl shader paths preset active shader files semicolon", L"video_main", L"ActiveShaderPreset", L"Video \u2014 GLSL shader paths" },
        { L"custom video filter vf lavfi unsharp mpv filter chain", L"video_main", L"CustomVideoFilter", L"Video \u2014 Custom video filter (vf)" },
        // Audio > Audio
        { L"audio exclusive wasapi bit-exact bypass mixer wasapiexclusive", L"audio_main", L"AudioExclusive", L"Audio \u2014 WASAPI Exclusive mode" },
        { L"audio channels speaker layout stereo surround 5.1 7.1 downmix passthrough", L"audio_main", L"AudioChannels", L"Audio \u2014 Speaker channel layout" },
        { L"max volume percent maximum volume boost amplification 200 sound", L"audio_main", L"MaxVolumePercent", L"Audio \u2014 Maximum volume boost (%)" },
        { L"pitch correction speed change voices scaletempo2 natural", L"audio_main", L"AudioPitchCorrection", L"Audio \u2014 Pitch correction on speed change" },
        { L"audio normalize loudness normalization dynaudnorm dialogue explosions sound", L"audio_main", L"AudioNormalize", L"Audio \u2014 Audio loudness normalization" },
        { L"custom audio filter af lavfi equalizer mpv filter chain sound", L"audio_main", L"CustomAudioFilter", L"Audio \u2014 Custom audio filter (af)" },
        { L"audio delay ms sync offset sound lag hotkeys", L"audio_main", L"AudioDelayMs", L"Audio \u2014 Audio delay (ms)" },
        // Subtitles > Subtitles
        { L"auto-load subtitles external auto discover srt ass vtt subs captions", L"subs_main", L"AutoLoadSubtitles", L"Subtitles \u2014 Auto-load external subtitles" },
        { L"subtitle auto-load matching mode fuzzy exact filename folder", L"subs_main", L"SubAutoMode", L"Subtitles \u2014 Auto-load matching mode" },
        { L"show subtitles default default visibility subs captions visible", L"subs_main", L"SubVisibleByDefault", L"Subtitles \u2014 Show subtitles by default" },
        { L"subtitle delay ms sync offset f1 f2 subs captions timing", L"subs_main", L"SubtitleDelayMs", L"Subtitles \u2014 Subtitle delay (ms)" },
        { L"subtitle search paths directories semicolon relative folders", L"subs_main", L"SubSearchPaths", L"Subtitles \u2014 Subtitle search paths" },
        { L"subtitle font family font srt vtt typeface subs", L"subs_main", L"SubFontFamily", L"Subtitles \u2014 Font family" },
        { L"subtitle font size canvas height 720p style subs", L"subs_main", L"SubFontSize", L"Subtitles \u2014 Font size" },
        { L"subtitle bold font weight text bold subs style", L"subs_main", L"SubBold", L"Subtitles \u2014 Bold font" },
        { L"subtitle border outline size thickness text outline", L"subs_main", L"SubBorderSize", L"Subtitles \u2014 Outline / border size" },
        { L"subtitle shadow offset drop shadow depth text", L"subs_main", L"SubShadowOffset", L"Subtitles \u2014 Drop shadow offset" },
        { L"subtitle vertical position percent anchor top bottom align", L"subs_main", L"SubVerticalPos", L"Subtitles \u2014 Vertical position (%)" },
        { L"subtitle ass ssa override styles embedded script force strip", L"subs_main", L"SubAssOverride", L"Subtitles \u2014 Override ASS/SSA styles" },
        { L"scale subtitles window size visual resolution subs scalebywindow", L"subs_main", L"SubScaleByWindow", L"Subtitles \u2014 Scale subtitles with window size" },
        { L"subtitle scale multiplier factor global size subs", L"subs_main", L"SubScaleFactor", L"Subtitles \u2014 Subtitle scale multiplier" },
        { L"fix subtitle timing overlaps timestamps gaps srt subs", L"subs_main", L"SubFixTiming", L"Subtitles \u2014 Fix subtitle timing overlaps" },
        // Subtitles > AI subtitles
        { L"ai target language translation chapters auto system language subtitles", L"subs_ai", L"AiTargetLanguage", L"AI subtitles \u2014 Target translation & chapters language" },
        { L"ai compute device cuda vulkan cpu llama.cpp gpu ai subtitles", L"subs_ai", L"AiComputeDevice", L"AI subtitles \u2014 Compute device (llama.cpp)" },
        { L"ai translate subtitles generated hy-mt2 timecodes translate", L"subs_ai", L"AiTranslateSubtitles", L"AI subtitles \u2014 Translate generated subtitles" },
        { L"ai generate chapters timecodes qwen chapters txt", L"subs_ai", L"AiGenerateChapters", L"AI subtitles \u2014 Generate chapters / timecodes" },
        { L"ai export transcript timestamped transcript txt speech", L"subs_ai", L"AiExportTranscript", L"AI subtitles \u2014 Export timestamped transcript" },
        { L"ai transcript export directory folder beside video save", L"subs_ai", L"AiTranscriptDirectory", L"AI subtitles \u2014 Transcript export folder" },
        { L"ai setup models download prepare parakeet hy-mt2 qwen gguf onnx install", L"subs_ai", L"SetupAIModels", L"AI subtitles \u2014 Setup AI Models" },
        // Advanced > Tuning
        { L"demuxer cache size mb buffer network streams buffering cache", L"adv_tuning", L"DemuxerCacheMb", L"Tuning \u2014 Demuxer cache size (MB)" },
        { L"read-ahead buffer seconds buffered ahead readahead cache buffering", L"adv_tuning", L"ReadAheadSeconds", L"Tuning \u2014 Read-ahead buffer (seconds)" },
        { L"video sync mode synchronization audio clock display-resample desync sync", L"adv_tuning", L"VideoSyncMode", L"Tuning \u2014 Video synchronization mode" },
        { L"temporal interpolation smooth motion judder display-resample frame", L"adv_tuning", L"EnableInterpolation", L"Tuning \u2014 Temporal interpolation (Smooth motion)" },
        { L"icc profile auto load windows icc display profile color-managed wide-gamut", L"adv_tuning", L"IccProfileAuto", L"Tuning \u2014 Auto-load Windows ICC display profile" },
        { L"gpu shader cache compiled libplacebo shaders disk cache startup", L"adv_tuning", L"GpuShaderCache", L"Tuning \u2014 GPU shader cache" },
        { L"enable ipc server mpv json named pipe remote scripts ipcpipe", L"adv_tuning", L"EnableIpcServer", L"Tuning \u2014 Enable mpv JSON IPC pipe" },
        { L"ipc pipe name named pipe path endpoint remote control pipe", L"adv_tuning", L"IpcPipeName", L"Tuning \u2014 Named pipe path" },
        // Advanced > About
        { L"storage mode portable settings file path folder localappdata config location", L"about", L"StorageInfo", L"About \u2014 Storage mode & settings file path" },
        { L"open folder config folder explorer settings.json positions.json browse", L"about", L"OpenFolder", L"About \u2014 Open configuration folder" },
        { L"reset settings factory defaults restore defaults resetall clean", L"about", L"ResetAll", L"About \u2014 Reset all settings to factory defaults" },
    };

    void SettingsWindow::SettingsSearchBox_TextChanged(AutoSuggestBox const& sender, AutoSuggestBoxTextChangedEventArgs const& args)
    {
        // Filter on typing and on programmatic sets (e.g. assistive tech via UIA);
        // skip only SuggestionChosen, where the box already took the chosen text.
        if (args.Reason() == AutoSuggestionBoxTextChangeReason::SuggestionChosen)
        {
            return;
        }
        std::wstring query{ sender.Text().c_str() };
        for (auto& c : query) c = static_cast<wchar_t>(std::towlower(c));
        // Terms are English; a user typing on the Russian ЙЦУКЕН layout produces
        // Cyrillic ("мык" for "vsr"). Map those keys back to the Latin keys typed.
        {
            static const std::pair<wchar_t, wchar_t> kLayoutMap[] = {
                { L'\u0430', L'f' }, { L'\u0431', L',' }, { L'\u0432', L'd' }, { L'\u0433', L'u' },
                { L'\u0434', L'l' }, { L'\u0435', L't' }, { L'\u0451', L'`' }, { L'\u0436', L';' },
                { L'\u0437', L'p' }, { L'\u0438', L'b' }, { L'\u0439', L'q' }, { L'\u043a', L'r' },
                { L'\u043b', L'k' }, { L'\u043c', L'v' }, { L'\u043d', L'y' }, { L'\u043e', L'j' },
                { L'\u043f', L'g' }, { L'\u0440', L'h' }, { L'\u0441', L'c' }, { L'\u0442', L'n' },
                { L'\u0443', L'e' }, { L'\u0444', L'a' }, { L'\u0445', L'[' }, { L'\u0446', L'w' },
                { L'\u0447', L'x' }, { L'\u0448', L'i' }, { L'\u0449', L'o' }, { L'\u044a', L']' },
                { L'\u044b', L's' }, { L'\u044c', L'm' }, { L'\u044d', L'\'' }, { L'\u044e', L'.' },
                { L'\u044f', L'z' },
            };
            for (auto& c : query)
            {
                for (auto const& pair : kLayoutMap)
                {
                    if (c == pair.first)
                    {
                        c = pair.second;
                        break;
                    }
                }
            }
        }

        // IVector<IInspectable> of boxed strings: AutoSuggestBox rejects
        // IVector<hstring> with E_INVALIDARG (distinct generic instantiation).
        auto results = winrt::single_threaded_vector<IInspectable>();
        if (!query.empty())
        {
            for (auto const& entry : kSearchIndex)
            {
                if (std::wstring{ entry.terms }.find(query) != std::wstring::npos)
                {
                    results.Append(box_value(hstring{ entry.display }));
                    if (results.Size() >= 12) break;
                }
            }
        }
        sender.ItemsSource(results);
    }

    void SettingsWindow::SettingsSearchBox_SuggestionChosen(AutoSuggestBox const&, AutoSuggestBoxSuggestionChosenEventArgs const& args)
    {
        auto chosen = args.SelectedItem().try_as<hstring>();
        if (!chosen) return;
        std::wstring display{ chosen->c_str() };
        for (auto const& entry : kSearchIndex)
        {
            if (display == entry.display)
            {
                NavigateTo(entry.tag, entry.automationId);
                break;
            }
        }
    }

    void SettingsWindow::NavigateTo(std::wstring const& tag, std::wstring const& focusAutomationId)
    {
        NavigationViewItem found{ nullptr };
        auto topItems = SettingsNavView().MenuItems();
        for (uint32_t i = 0; i < topItems.Size() && !found; ++i)
        {
            if (auto top = topItems.GetAt(i).try_as<NavigationViewItem>())
            {
                // Check leaf items first: a section header shares its first
                // child's tag, so matching the header first would lose the leaf.
                for (auto const& subObj : top.MenuItems())
                {
                    if (auto sub = subObj.try_as<NavigationViewItem>())
                    {
                        if (auto subTag = sub.Tag().try_as<hstring>())
                        {
                            if (std::wstring{ subTag->c_str() } == tag)
                            {
                                found = sub;
                                break;
                            }
                        }
                    }
                }
                if (!found)
                {
                    if (auto topTag = top.Tag().try_as<hstring>())
                    {
                        if (std::wstring{ topTag->c_str() } == tag)
                        {
                            found = top;
                        }
                    }
                }
            }
        }
        if (!found) return;

        auto current = SettingsNavView().SelectedItem().try_as<NavigationViewItem>();
        if (current != found)
        {
            // SelectionChanged renders the page and sets the "Parent > Page" title.
            SettingsNavView().SelectedItem(found);
            if (m_activeTag != tag)
            {
                RenderPage(tag);
            }
        }
        else
        {
            RenderPage(tag);
        }

        if (!focusAutomationId.empty())
        {
            if (auto dispatcher = DispatcherQueue())
            {
                auto weak = get_weak();
                dispatcher.TryEnqueue([weak, focusAutomationId]()
                {
                    if (auto strong = weak.get())
                    {
                        strong->FocusByAutomationId(focusAutomationId);
                    }
                });
            }
            else
            {
                FocusByAutomationId(focusAutomationId);
            }
        }
    }

    // ---- Settings pages: 7 sections / 12 pages ----

    void SettingsWindow::RenderPage(std::wstring const& tag)
    {
        m_activeTag = tag;
        PageContentHost().Children().Clear();
        auto& d = m_settingsStore.Data();

        if (tag == L"general")
        {
            auto g1 = AddGroup(L"Opening");
            AddToggle(g1, L"Auto-play on open", L"Begin playback immediately when media loads", d.AutoPlayOnOpen, L"AutoPlayOnOpen");
            AddToggle(g1, L"Single instance mode", L"Reuse existing player window via WM_COPYDATA when opening files \u2014 Restart required", d.SingleInstance, L"SingleInstance");
            AddActionRow(g1,
                L"Register in Windows 11 Open With (HKCU)",
                L"Registers 18 video & audio formats (.mp4, .mkv, .avi, .mov, .webm, .ts, .m2ts, .mp3, .flac, .opus, etc.) and refreshes Explorer immediately. No admin rights required.",
                L"Register Open With", true, L"RegisterOpenWith", [this]() { RegisterOpenWithAction(); });

            auto g2 = AddGroup(L"Window");
            AddToggle(g2, L"Always on top", L"Keep player window above other windows (Ctrl+A)", d.AlwaysOnTop, L"AlwaysOnTop");
            AddComboIndex(g2, L"Title bar display", L"Text shown in the Windows 11 title bar", d.TitleBarDisplayMode,
                { L"Display file name", L"Display full path", L"Display application name only" }, L"TitleBarDisplayMode");
            AddToggle(g2, L"Remember last window size", L"Restore DPI-aware logical window dimensions at next startup", d.RememberWindowSize, L"RememberWindowSize");
            AddToggle(g2, L"Pause video when minimized", L"Automatically pause playback when minimizing the window", d.PauseWhenMinimized, L"PauseWhenMinimized");

            auto g3 = AddGroup(L"History");
            AddToggle(g3, L"Remember file position", L"Resume playback from last saved timestamp in positions.json", d.RememberPosition, L"RememberPosition");
            AddActionRow(g3, L"Clear playback position history", L"Erase all saved timestamps from positions.json", L"Clear history", false, L"ClearSavedPositions", [this]()
            {
                m_settingsStore.ClearSavedPositions();
                if (m_onApplied)
                {
                    m_onApplied();
                }
                ShowSettingsStatus(InfoBarSeverity::Success, L"History cleared", L"All saved resume timestamps were removed.");
            });

            auto g4 = AddGroup(L"System");
            AddToggle(g4, L"Prevent display & system sleep during playback", L"Keep screen awake via SetThreadExecutionState while playing", d.PreventDisplaySleep, L"PreventDisplaySleep");
            AddToggle(g4, L"Use above-normal process priority", L"Reduce frame drops under heavy background CPU load", d.HighProcessPriority, L"HighProcessPriority");
        }
        else if (tag == L"iface_appearance")
        {
            auto g1 = AddGroup(L"Language & Theme");
            AddComboValue(g1, ::MpcWin11::Core::L10n("language"), ::MpcWin11::Core::L10n("language_desc"), d.UiLanguage,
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
                }, L"UiLanguage", [this](std::wstring const& newLang)
                {
                    std::wstring focusId = GetFocusedAutomationId();
                    ::MpcWin11::Core::Localization::SetLanguage(newLang);
                    ApplyLocalizationToChrome();
                    RenderPage(m_activeTag);
                    if (focusId.empty()) focusId = L"UiLanguage";
                    FocusByAutomationId(focusId);
                });
            AddComboIndex(g1, L"Theme", L"Follow Windows 11 system theme or force Dark / Light", d.ThemeMode,
                { L"System default", L"Dark", L"Light" }, L"ThemeMode", [this](int32_t m) { ApplyThemeToWindow(m); });
            AddComboIndex(g1, L"Window backdrop material", L"Native Windows 11 DWM backdrop behind window", d.BackdropMode,
                { L"Mica Alt (Recommended)", L"Mica Base", L"Desktop Acrylic" }, L"BackdropMode", [this](int32_t m) { ApplyBackdropToWindow(m); });

            auto g2 = AddGroup(L"Display & Time");
            AddToggle(g2, L"Show legacy menu bar", L"Display classic File / View / Play / Navigate / Help bar (Ctrl+0)", d.ShowLegacyMenuBar, L"ShowLegacyMenuBar");
            AddToggle(g2, L"Show seekbar hover preview", L"Display timestamp and chapter title above seek slider on hover", d.ShowSeekHoverPreview, L"ShowSeekHoverPreview");
            AddToggle(g2, L"Show remaining time", L"Display -MM:SS remaining instead of total duration", d.TimeShowRemaining, L"TimeShowRemaining");
            AddToggle(g2, L"Always show hours (HH:MM:SS)", L"Force hours column even for videos shorter than 1 hour", d.TimeAlwaysShowHours, L"TimeAlwaysShowHours");

            auto g3 = AddGroup(L"Windows Integration");
            AddToggle(g3, L"Control via Windows UI (SMTC)", L"Integrate with Windows 11 volume flyout and hardware media keys", d.EnableSmtc, L"EnableSmtc");
            AddToggle(g3, L"Enhanced taskbar progress & thumbnail buttons", L"Show playback progress bar and Prev/Stop/Play/Next/Fullscreen taskbar buttons", d.EnableTaskbarProgress, L"EnableTaskbarProgress");
        }
        else if (tag == L"iface_toolbar")
        {
            auto g1 = AddGroup(L"Transport Bar");
            AddToggle(g1, L"Show transport bar", L"Display floating Windows 11 Acrylic transport dock (Ctrl+2)", d.ShowControls, L"ShowControls");
            AddToggle(g1, L"Show seek bar", L"Display timeline slider inside transport dock (Ctrl+1)", d.ShowSeekBar, L"ShowSeekBar");
            AddToggle(g1, L"Show Tracks & Subtitles button", L"Quick access to Video, Audio, Subtitles, Chapters, and Output Device", d.ShowTracksButton, L"ShowTracksButton");
            AddToggle(g1, L"Show Playback Speed button", L"Display 1.0x speed selector flyout on dock", d.ShowSpeedButton, L"ShowSpeedButton");
            AddToggle(g1, L"Show Volume slider", L"Display compact inline volume slider next to Mute", d.ShowVolumeSlider, L"ShowVolumeSlider");
            AddToggle(g1, L"Show Playlist button", L"Display Playlist pane toggle button on dock", d.ShowPlaylistButton, L"ShowPlaylistButton");
            AddToggle(g1, L"Show Fullscreen button", L"Display Fullscreen toggle button on dock", d.ShowFullscreenButton, L"ShowFullscreenButton");

            auto g2 = AddGroup(L"Layout & Auto-hide");
            AddToggle(g2, L"Full-width transport bar", L"Stretch dock across entire window width instead of centered floating island", d.DockFullWidth, L"DockFullWidth");
            AddIntBox(g2, L"Side margins (px)", L"Left and right breathing space around the floating dock", d.DockHorizontalMargin, 0, 80, 2, L"DockHorizontalMargin");
            AddIntBox(g2, L"Bottom margin (px)", L"Distance from bottom edge of window", d.DockBottomMargin, 0, 48, 2, L"DockBottomMargin");
            AddToggle(g2, L"Auto-hide controls & cursor", L"Fade out dock and mouse cursor during playback when idle", d.AutoHideControls, L"AutoHideControls");
            AddIntBox(g2, L"Auto-hide delay (seconds)", L"Idle timeout before hiding dock and cursor", d.AutoHideDelaySeconds, 1, 30, 1, L"AutoHideDelaySeconds");
        }
        else if (tag == L"iface_input")
        {
            auto g1 = AddGroup(L"Mouse");
            AddToggle(g1, L"Left click video: Play / Pause", L"Debounced 220ms so double-click never causes accidental pause", d.SingleClickPlayPause, L"SingleClickPlayPause");
            AddToggle(g1, L"Double-click video: Fullscreen", L"Toggle native Windows 11 Fullscreen presenter", d.DoubleClickFullscreen, L"DoubleClickFullscreen");
            AddComboIndex(g1, L"Middle click action", L"Action on mouse wheel button click", d.MiddleClickAction,
                { L"None", L"Toggle Fullscreen", L"Mute / Unmute", L"Play / Pause" }, L"MiddleClickAction");
            AddComboIndex(g1, L"Mouse wheel action", L"Default scroll wheel behavior over video", d.WheelAction,
                { L"Volume", L"Seek", L"Video Zoom" }, L"WheelAction");
            AddComboIndex(g1, L"Ctrl + Mouse wheel action", L"Scroll wheel behavior while holding Ctrl", d.CtrlWheelAction,
                { L"Volume", L"Seek", L"Playback Speed" }, L"CtrlWheelAction");
            AddIntBox(g1, L"Volume step (%)", L"Volume change per wheel notch or Up/Down key", d.VolumeStep, 1, 25, 1, L"VolumeStep");

            auto g2 = AddGroup(L"Keyboard Shortcuts");
            TextBlock keys;
            keys.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
            keys.FontSize(12);
            keys.IsTextSelectionEnabled(true);
            keys.IsTabStop(true);
            Automation::AutomationProperties::SetAutomationId(keys, L"KeyboardShortcuts");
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
            g2.Children().Append(keys);
        }
        else if (tag == L"playback_main")
        {
            auto g1 = AddGroup(L"Basics");
            AddComboIndex(g1, L"Repeat mode", L"Action at end of file or playlist", d.RepeatModeIndex,
                { L"Off", L"Repeat One", L"Repeat All" }, L"RepeatModeIndex");
            AddDoubleBox(g1, L"Default playback speed", L"Speed for newly opened files (0.25x to 4.0x)", d.DefaultPlaybackRate, 0.25, 4.0, 0.25, L"DefaultPlaybackRate");
            AddDoubleBox(g1, L"Speed step (Ctrl+Up/Down)", L"Increment when adjusting playback speed", d.SpeedStep, 0.05, 1.0, 0.05, L"SpeedStep");
            AddToggle(g1, L"Keep video open at end of file", L"Hold final frame instead of clearing viewport", d.KeepOpenAtEnd, L"KeepOpenAtEnd");

            auto g2 = AddGroup(L"Seeking");
            AddToggle(g2, L"Fast seek (on keyframe)", L"Instant seeking to nearest keyframe instead of exact frame decode", d.FastSeekKeyframes, L"FastSeekKeyframes");
            AddIntBox(g2, L"Small jump (Shift + Left/Right, sec)", L"Fine seek interval in seconds", d.SeekStepSmallSeconds, 1, 30, 1, L"SeekStepSmallSeconds");
            AddIntBox(g2, L"Medium jump (Left/Right, sec)", L"Standard seek interval in seconds", d.SeekStepSeconds, 1, 120, 1, L"SeekStepSeconds");

            auto g3 = AddGroup(L"Fullscreen");
            AddToggle(g3, L"Launch files in Fullscreen", L"Automatically enter Fullscreen when opening media", d.LaunchInFullscreen, L"LaunchInFullscreen");
            AddToggle(g3, L"Exit Fullscreen at end of playback", L"Return to windowed mode when playlist finishes", d.ExitFullscreenAtEnd, L"ExitFullscreenAtEnd");
            AddToggle(g3, L"Hide title bar in Fullscreen", L"Hide floating Windows 11 title bar together with dock when idle", d.HideTitleBarInFullscreen, L"HideTitleBarInFullscreen");

            auto g4 = AddGroup(L"Preferred Tracks");
            AddTextBox(g4, L"Preferred audio languages", L"Comma-separated ISO-639 codes (e.g. rus,ru,eng,en)", d.PreferredAudioLang, L"rus,ru,eng,en", L"PreferredAudioLang");
            AddTextBox(g4, L"Preferred subtitle languages", L"Comma-separated ISO-639 codes (e.g. rus,ru,eng,en)", d.PreferredSubLang, L"rus,ru,eng,en", L"PreferredSubLang");
        }
        else if (tag == L"playback_capture")
        {
            auto g = AddGroup(L"Screenshot Export (Alt+I / F5)");
            AddComboValue(g, L"Image format", L"Output file format for saved screenshots", d.ScreenshotFormat,
                { { L"PNG (Lossless)", L"png" }, { L"JPEG", L"jpg" }, { L"WebP", L"webp" } }, L"ScreenshotFormat");
            AddIntBox(g, L"JPEG / WebP quality", L"Compression quality (1 to 100)", d.ScreenshotQuality, 1, 100, 5, L"ScreenshotQuality");
            AddToggle(g, L"Include subtitles in screenshot", L"Burn active subtitles into captured frame", d.ScreenshotIncludeSubs, L"ScreenshotIncludeSubs");
            AddTextBox(g, L"Custom output folder", L"Leave empty to save to Windows Pictures folder", d.ScreenshotDirectory, L"Default: Pictures", L"ScreenshotDirectory");
        }
        else if (tag == L"video_main")
        {
            auto g1 = AddGroup(L"Output");
            AddComboValue(g1, L"Playback backend", L"libmpv + libplacebo (D3D11) or Windows Media Foundation \u2014 Restart required", d.PreferredBackend,
                { { L"libmpv + libplacebo (D3D11)", L"mpv" }, { L"Windows Media Foundation", L"mf" } }, L"PreferredBackend");
            AddComboValue(g1, L"Hardware decoding", L"d3d11va zero-copy is required for NVIDIA RTX VSR", d.HardwareDecoding,
                { { L"D3D11VA (Zero-copy, RTX VSR)", L"d3d11va" }, { L"Auto Safe", L"auto-safe" }, { L"Software (Disabled)", L"no" } }, L"HardwareDecoding");
            AddComboIndex(g1, L"Video scaling mode", L"Aspect behavior inside window (Media Foundation backend)", d.StretchMode,
                { L"Fit (Uniform)", L"Crop / Fill frame", L"Stretch" }, L"StretchMode");

            auto g2 = AddGroup(L"Scaling & Quality");
            AddComboValue(g2, L"Luma scaler", L"libplacebo shader kernel when not using VSR", d.VideoScaler,
                { { L"Spline36 (Balanced)", L"spline36" }, { L"Lanczos (Sharp)", L"lanczos" }, { L"EWA Lanczos (High quality)", L"ewa_lanczos" }, { L"Bilinear (Fastest)", L"bilinear" } }, L"VideoScaler");
            AddToggle(g2, L"Enable Debanding", L"Remove 8-bit color banding in dark scenes", d.EnableDeband, L"EnableDeband");
            AddComboValue(g2, L"Dither depth", L"Output dithering precision", d.DitherDepth,
                { { L"Auto", L"auto" }, { L"8-bit", L"8" }, { L"10-bit", L"10" }, { L"Disabled", L"no" } }, L"DitherDepth");
            AddComboValue(g2, L"HDR tone mapping", L"Curve used when playing HDR on SDR display", d.ToneMapping,
                { { L"Auto", L"auto" }, { L"BT.2446a", L"bt.2446a" }, { L"Spline", L"spline" }, { L"Reinhard", L"reinhard" }, { L"Hable", L"hable" } }, L"ToneMapping");
            AddComboValue(g2, L"Deinterlacing", L"Hardware/filter deinterlace mode for interlaced broadcasts", d.DeinterlaceMode,
                { { L"Auto", L"auto" }, { L"Off", L"no" }, { L"Force On", L"yes" } }, L"DeinterlaceMode");

            auto g3 = AddGroup(L"NVIDIA RTX");
            AddToggle(g3, L"NVIDIA RTX Video Super Resolution (VSR)", L"Hardware Tensor Core AI upscaling via d3d11vpp (hotkey: V)", d.EnableNvidiaVsr, L"EnableNvidiaVsr");
            AddComboIndex(g3, L"VSR scale factor", L"Auto matches viewport within 4K ceiling; 1.5x / 2.0x forces fixed multiplier", d.NvidiaVsrScaleMode,
                { L"Auto (Viewport-aware)", L"1.5x", L"2.0x" }, L"NvidiaVsrScaleMode");
            AddToggle(g3, L"NVIDIA RTX Video HDR (True HDR)", L"SDR-to-HDR Tensor Core conversion (requires Windows HDR enabled)", d.EnableNvidiaTrueHdr, L"EnableNvidiaTrueHdr");

            auto g4 = AddGroup(L"Color");
            AddIntBox(g4, L"Brightness", L"-100 to +100 (0 = default)", d.ColorBrightness, -100, 100, 5, L"ColorBrightness");
            AddIntBox(g4, L"Contrast", L"-100 to +100 (0 = default)", d.ColorContrast, -100, 100, 5, L"ColorContrast");
            AddIntBox(g4, L"Saturation", L"-100 to +100 (0 = default)", d.ColorSaturation, -100, 100, 5, L"ColorSaturation");
            AddIntBox(g4, L"Gamma", L"-100 to +100 (0 = default)", d.ColorGamma, -100, 100, 5, L"ColorGamma");

            auto g5 = AddGroup(L"Custom Shaders");
            AddToggle(g5, L"Enable custom GLSL shaders", L"Load user shader chain (e.g. Anime4K, FSRCNNX, KrigBilateral)", d.EnableGlslShaders, L"EnableGlslShaders");
            AddTextBox(g5, L"GLSL shader paths", L"Semicolon-separated paths to .glsl shader files", d.ActiveShaderPreset, L"C:\\shaders\\FSRCNNX.glsl", L"ActiveShaderPreset");
            AddTextBox(g5, L"Custom video filter (vf)", L"Appended after VSR (e.g. lavfi=[unsharp=5:5:0.8])", d.CustomVideoFilter, L"Optional mpv vf string", L"CustomVideoFilter");
        }
        else if (tag == L"audio_main")
        {
            auto g1 = AddGroup(L"Output");
            AddToggle(g1, L"WASAPI Exclusive mode", L"Bit-exact audio output bypassing Windows mixer", d.AudioExclusive, L"AudioExclusive");
            AddComboValue(g1, L"Speaker channel layout", L"Output channel downmix / passthrough layout", d.AudioChannels,
                { { L"Auto Safe", L"auto-safe" }, { L"Stereo (2.0)", L"stereo" }, { L"Surround 5.1", L"5.1" }, { L"Surround 7.1", L"7.1" } }, L"AudioChannels");
            AddIntBox(g1, L"Maximum volume boost (%)", L"Allow software amplification up to 200%", d.MaxVolumePercent, 100, 200, 10, L"MaxVolumePercent");

            auto g2 = AddGroup(L"Processing");
            AddToggle(g2, L"Pitch correction on speed change", L"Keep natural voices when playing faster or slower (scaletempo2)", d.AudioPitchCorrection, L"AudioPitchCorrection");
            AddToggle(g2, L"Audio loudness normalization (dynaudnorm)", L"Boost quiet dialogue and level loud explosions", d.AudioNormalize, L"AudioNormalize");
            AddTextBox(g2, L"Custom audio filter (af)", L"Appended to audio graph (e.g. lavfi=[equalizer=...])", d.CustomAudioFilter, L"Optional mpv af string", L"CustomAudioFilter");

            auto g3 = AddGroup(L"Sync");
            AddIntBox(g3, L"Audio delay (ms)", L"Sync offset (+ / - hotkeys adjust by 50ms)", d.AudioDelayMs, -60000, 60000, 50, L"AudioDelayMs");
        }
        else if (tag == L"subs_main")
        {
            auto g1 = AddGroup(L"Loading");
            AddToggle(g1, L"Auto-load external subtitles", L"Automatically discover matching .ass / .srt / .vtt files", d.AutoLoadSubtitles, L"AutoLoadSubtitles");
            AddComboValue(g1, L"Auto-load matching mode", L"How strictly filenames must match the video", d.SubAutoMode,
                { { L"Fuzzy (Recommended)", L"fuzzy" }, { L"Exact filename only", L"exact" }, { L"All subtitles in folder", L"all" }, { L"Disabled", L"no" } }, L"SubAutoMode");
            AddToggle(g1, L"Show subtitles by default", L"Initial subtitle visibility (hotkey: W)", d.SubVisibleByDefault, L"SubVisibleByDefault");
            AddIntBox(g1, L"Subtitle delay (ms)", L"Sync offset (F1 / F2 hotkeys adjust by 100ms)", d.SubtitleDelayMs, -60000, 60000, 100, L"SubtitleDelayMs");
            AddTextBox(g1, L"Subtitle search paths", L"Semicolon-separated relative directories", d.SubSearchPaths, L".;subtitles;subs", L"SubSearchPaths");

            auto g2 = AddGroup(L"Style");
            AddTextBox(g2, L"Font family", L"Font used for plain-text .srt / .vtt subtitles", d.SubFontFamily, L"Segoe UI", L"SubFontFamily");
            AddIntBox(g2, L"Font size", L"Virtual 720p canvas font height (16 to 120)", d.SubFontSize, 16, 120, 2, L"SubFontSize");
            AddToggle(g2, L"Bold font", L"Render text subtitles in bold weight", d.SubBold, L"SubBold");
            AddIntBox(g2, L"Outline / border size", L"Thickness of text outline (0 to 10)", d.SubBorderSize, 0, 10, 1, L"SubBorderSize");
            AddIntBox(g2, L"Drop shadow offset", L"Shadow depth behind subtitle text (0 to 10)", d.SubShadowOffset, 0, 10, 1, L"SubShadowOffset");
            AddIntBox(g2, L"Vertical position (%)", L"Screen vertical anchor (0=top, 100=bottom)", d.SubVerticalPos, 0, 100, 1, L"SubVerticalPos");
            AddComboValue(g2, L"Override ASS/SSA styles", L"Control whether default style overrides embedded ASS styling", d.SubAssOverride,
                { { L"No (Respect ASS script)", L"no" }, { L"Yes (Override font/pos)", L"yes" }, { L"Force (Full override)", L"force" }, { L"Strip all ASS tags", L"strip" } }, L"SubAssOverride");

            auto g3 = AddGroup(L"Scale & Timing");
            AddToggle(g3, L"Scale subtitles with window size", L"Keep consistent visual size regardless of video resolution", d.SubScaleByWindow, L"SubScaleByWindow");
            AddDoubleBox(g3, L"Subtitle scale multiplier", L"Global subtitle size factor (0.25 to 3.0)", d.SubScaleFactor, 0.25, 3.0, 0.1, L"SubScaleFactor");
            AddToggle(g3, L"Fix subtitle timing overlaps", L"Smooth out minor timestamp gaps/overlaps in SRT files", d.SubFixTiming, L"SubFixTiming");
        }
        else if (tag == L"subs_ai")
        {
            auto g1 = AddGroup(L"On-Device Windows AI Stack (Parakeet v3 INT8 + Hy-MT2-1.8B + Qwen3.5-4B)");
            AddComboValue(g1, L"Target translation & chapters language", L"Auto matches your Windows 11 system language", d.AiTargetLanguage,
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
                }, L"AiTargetLanguage");
            AddComboValue(g1, L"Compute device (llama.cpp)", L"CUDA for NVIDIA RTX GPUs, Vulkan for AMD/Intel, or CPU", d.AiComputeDevice,
                { { L"NVIDIA CUDA (RTX GPU)", L"cuda" }, { L"Vulkan GPU", L"vulkan" }, { L"CPU", L"cpu" } }, L"AiComputeDevice");
            AddToggle(g1, L"Translate generated subtitles (Hy-MT2-1.8B GGUF)", L"Creates translated <video>.<lang>.srt preserving exact timecodes", d.AiTranslateSubtitles, L"AiTranslateSubtitles");
            AddToggle(g1, L"Generate chapters / timecodes (Qwen3.5-4B GGUF)", L"Creates <video>.chapters.txt and loads chapters into player", d.AiGenerateChapters, L"AiGenerateChapters");
            AddToggle(g1, L"Export timestamped transcript (.transcript.txt)", L"Saves full speech-to-text transcript automatically", d.AiExportTranscript, L"AiExportTranscript");
            AddTextBox(g1, L"Transcript export folder", L"Leave empty to save beside the video file", d.AiTranscriptDirectory, L"Default: Beside video", L"AiTranscriptDirectory");

            auto g2 = AddGroup(L"Local Model Cache (%LOCALAPPDATA%\\MpcWin11\\ai)");
            AddActionRow(g2,
                L"Download & prepare AI models (~4.7 GB total)",
                L"Parakeet TDT 0.6B v3 INT8 ONNX + Silero VAD (~600 MB), Hy-MT2-1.8B Q4_K_M (~1.1 GB), Qwen3.5-4B Q4_K_M (~3.0 GB), llama.cpp x64",
                L"Setup AI Models", true, L"SetupAIModels", [this]()
                {
                    std::wstring exeBuf(32768, L'\0');
                    DWORD len = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
                    exeBuf.resize(len);
                    std::filesystem::path scriptPath = std::filesystem::path(exeBuf).parent_path() / L"scripts" / L"ai_pipeline.py";
                    std::wstring dev = m_settingsStore.Data().AiComputeDevice;
                    if (dev != L"cuda" && dev != L"vulkan" && dev != L"cpu") dev = L"cuda";
                    std::wstring cmdArgs = L"/k python \"" + scriptPath.wstring() + L"\" --setup-only --device " + dev;
                    ShellExecuteW(nullptr, L"open", L"cmd.exe", cmdArgs.c_str(), nullptr, SW_SHOWNORMAL);
                    ShowSettingsStatus(InfoBarSeverity::Informational, L"AI Model Setup started", L"Downloading ONNX & GGUF models in terminal window.");
                });
        }
        else if (tag == L"adv_tuning")
        {
            auto g1 = AddGroup(L"Buffering");
            AddIntBox(g1, L"Demuxer cache size (MB)", L"Memory buffer for network streams and instant seeking", d.DemuxerCacheMb, 16, 2048, 16, L"DemuxerCacheMb");
            AddIntBox(g1, L"Read-ahead buffer (seconds)", L"How many seconds to buffer ahead", d.ReadAheadSeconds, 1, 600, 5, L"ReadAheadSeconds");

            auto g2 = AddGroup(L"Sync & Color Management");
            AddComboValue(g2, L"Video synchronization mode", L"audio (default) or display-resample (smooth motion on matching refresh rates)", d.VideoSyncMode,
                { { L"Audio clock (Default)", L"audio" }, { L"Display resample (Smooth)", L"display-resample" }, { L"Desync", L"desync" } }, L"VideoSyncMode");
            AddToggle(g2, L"Temporal interpolation (Smooth motion)", L"Reduce judder when video-sync is display-resample", d.EnableInterpolation, L"EnableInterpolation");
            AddToggle(g2, L"Auto-load Windows ICC display profile", L"Enable color-managed output for wide-gamut monitors", d.IccProfileAuto, L"IccProfileAuto");
            AddToggle(g2, L"GPU shader cache", L"Cache compiled libplacebo shaders on disk for instant startup", d.GpuShaderCache, L"GpuShaderCache");

            auto g3 = AddGroup(L"Remote Control");
            AddToggle(g3, L"Enable mpv JSON IPC pipe", L"Expose local named pipe for external scripts and remote tools", d.EnableIpcServer, L"EnableIpcServer");
            AddTextBox(g3, L"Named pipe path", L"Windows named pipe endpoint (e.g. \\\\.\\pipe\\mpc-win11-mpv)", d.IpcPipeName, L"\\\\.\\pipe\\mpc-win11-mpv", L"IpcPipeName");
        }
        else if (tag == L"about")
        {
            auto g1 = AddGroup(L"Storage");
            TextBlock mode;
            mode.Text(m_settingsStore.IsPortable() ? L"Storage Mode: Portable (portable.flag detected)" : L"Storage Mode: Per-user (%LOCALAPPDATA%\\MpcWin11)");
            mode.Style(Application::Current().Resources().Lookup(box_value(L"BodyStrongTextBlockStyle")).try_as<Style>());
            mode.IsTabStop(true);
            Automation::AutomationProperties::SetAutomationId(mode, L"StorageInfo");
            g1.Children().Append(mode);

            TextBlock pathTb;
            pathTb.Text(hstring{ L"Settings JSON: " + m_settingsStore.GetSettingsFilePath() });
            pathTb.IsTextSelectionEnabled(true);
            pathTb.TextWrapping(TextWrapping::Wrap);
            pathTb.Style(Application::Current().Resources().Lookup(box_value(L"CaptionTextBlockStyle")).try_as<Style>());
            g1.Children().Append(pathTb);

            AddActionRow(g1, L"Open configuration folder", L"Browse settings.json and positions.json in File Explorer", L"Open folder", false, L"OpenFolder", [this]()
            {
                ShellExecuteW(nullptr, L"open", m_settingsStore.GetDataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            });

            auto g2 = AddGroup(L"Reset Settings");
            AddActionRow(g2, L"Reset all settings to factory defaults", L"Restore all settings to factory defaults and save immediately", L"Reset defaults", false, L"ResetAll", [this]()
            {
                std::wstring focusId = GetFocusedAutomationId();
                if (focusId.empty()) focusId = L"ResetAll";
                ContentDialog dialog;
                dialog.XamlRoot(SettingsRootGrid().XamlRoot());
                dialog.Title(box_value(L"Reset all settings?"));
                dialog.Content(box_value(L"All options will return to factory defaults and be saved immediately. This cannot be undone."));
                dialog.PrimaryButtonText(L"Reset defaults");
                dialog.CloseButtonText(L"Cancel");
                dialog.DefaultButton(ContentDialogButton::Close);
                dialog.PrimaryButtonClick([this, focusId](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
                {
                    m_settingsStore.Data() = ::MpcWin11::Config::AppSettings{};
                    bool saved = m_settingsStore.Save();
                    ::MpcWin11::Core::Localization::SetLanguage(m_settingsStore.Data().UiLanguage);
                    ApplyLocalizationToChrome();
                    ApplyThemeToWindow(m_settingsStore.Data().ThemeMode);
                    ApplyBackdropToWindow(m_settingsStore.Data().BackdropMode);
                    if (m_onApplied)
                    {
                        m_onApplied();
                    }
                    RenderPage(m_activeTag);
                    FocusByAutomationId(focusId);
                    if (!saved)
                    {
                        ShowSettingsStatus(InfoBarSeverity::Error, L"Failed to save settings", L"Check write permissions for settings.json (read-only folder?).");
                    }
                    else
                    {
                        ShowSettingsStatus(InfoBarSeverity::Informational, L"Defaults restored", L"All settings were reset to factory defaults and saved.");
                    }
                });
                dialog.ShowAsync();
            });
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

    void SettingsWindow::SettingsRootGrid_KeyDown(IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e)
    {
        if (e.Key() == winrt::Windows::System::VirtualKey::Escape)
        {
            // Editors (open ComboBox, TextBox, NumberBox, search box) consume Esc
            // themselves; only close the window when no editor has focus.
            auto focused = Microsoft::UI::Xaml::Input::FocusManager::GetFocusedElement(SettingsRootGrid().XamlRoot());
            auto fe = focused ? focused.try_as<FrameworkElement>() : nullptr;
            if (fe)
            {
                if (auto cb = fe.try_as<ComboBox>())
                {
                    if (cb.IsDropDownOpen()) return;
                }
                if (fe.try_as<TextBox>() || fe.try_as<NumberBox>() || fe.try_as<AutoSuggestBox>())
                {
                    return;
                }
            }
            e.Handled(true);
            Close();
        }
    }

    void SettingsWindow::OnWindowClosed(IInspectable const&, WindowEventArgs const&)
    {
        // Instant apply: every edit was already saved (debounced) and applied
        // to MainWindow, so closing has nothing to commit or discard.
        if (m_instantTimer)
        {
            m_instantTimer.Stop();
        }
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
            // A section header shares its first child's tag and label with the
            // section itself; title it after that first leaf page instead of
            // duplicating the section name ("Advanced > Advanced").
            for (uint32_t i = 0; i < topItems.Size(); ++i)
            {
                if (auto top = topItems.GetAt(i).try_as<NavigationViewItem>())
                {
                    if (top == item && top.MenuItems().Size() > 0)
                    {
                        if (auto first = top.MenuItems().GetAt(0).try_as<NavigationViewItem>())
                        {
                            if (auto firstLabel = first.Content().try_as<hstring>())
                            {
                                title = std::wstring{ label->c_str() } + L" > " + std::wstring{ firstLabel->c_str() };
                            }
                        }
                        break;
                    }
                }
            }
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
