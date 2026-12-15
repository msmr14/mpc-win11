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
                        strong->ShowSettingsStatus(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("settings_save_failed") }, hstring{ ::MpcWin11::Core::L10n("settings_save_failed_hint") });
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

        // Refresh the static "Parent > Page" section title from the localized
        // nav contents (the XAML default is the English literal). Resolve by
        // the active page tag: at construction SelectedItem is not set yet.
        for (uint32_t i = 0; i < topItems.Size(); ++i)
        {
            if (auto top = topItems.GetAt(i).try_as<NavigationViewItem>())
            {
                bool done = false;
                for (auto const& subObj : top.MenuItems())
                {
                    if (auto sub = subObj.try_as<NavigationViewItem>())
                    {
                        if (auto subTag = sub.Tag().try_as<hstring>())
                        {
                            if (std::wstring{ subTag->c_str() } == m_activeTag)
                            {
                                if (auto parentLabel = top.Content().try_as<hstring>())
                                {
                                    if (auto leafLabel = sub.Content().try_as<hstring>())
                                    {
                                        SectionTitleText().Text(hstring{ std::wstring{ parentLabel->c_str() } + L" > " + std::wstring{ leafLabel->c_str() } });
                                    }
                                }
                                done = true;
                                break;
                            }
                        }
                    }
                }
                if (done) break;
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

    static std::wstring FormatRangeError(double minVal, double maxVal)
    {
        std::wstring msg = ::MpcWin11::Core::L10n("settings_range_error");
        auto sub = [&msg](const wchar_t* token, std::wstring const& val)
        {
            size_t pos = msg.find(token);
            if (pos != std::wstring::npos) msg.replace(pos, std::char_traits<wchar_t>::length(token), val);
        };
        sub(L"{0}", FormatBound(minVal));
        sub(L"{1}", FormatBound(maxVal));
        return msg;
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
                errorTb.Text(hstring{ FormatRangeError(minVal, maxVal) });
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
                errorTb.Text(hstring{ FormatRangeError(minVal, maxVal) });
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
        const char* titleKey;
    };

    static const SearchEntry kSearchIndex[] =
    {
        // General > General
        { L"autoplay auto-play auto play start playback open files launch", L"general", L"AutoPlayOnOpen", L"General \u2014 Auto-play on open", "settings_autoplay" },
        { L"single instance reuse window existing wm_copydata one instance restart", L"general", L"SingleInstance", L"General \u2014 Single instance mode", "settings_single_instance" },
        { L"open with associate file association register explorer formats extensions", L"general", L"RegisterOpenWith", L"General \u2014 Register in Windows 11 Open With", "settings_register_openwith" },
        { L"always on top ontop above windows ctrl+a", L"general", L"AlwaysOnTop", L"General \u2014 Always on top", "settings_always_on_top" },
        { L"title bar display filename full path app name caption", L"general", L"TitleBarDisplayMode", L"General \u2014 Title bar display", "settings_titlebar_display" },
        { L"remember window size dimensions startup next launch resize", L"general", L"RememberWindowSize", L"General \u2014 Remember last window size", "settings_remember_window_size" },
        { L"pause minimized minimize pausewhenminimized automatic pause", L"general", L"PauseWhenMinimized", L"General \u2014 Pause video when minimized", "settings_pause_minimized" },
        { L"remember position resume history timestamp positions", L"general", L"RememberPosition", L"General \u2014 Remember file position", "settings_remember_position" },
        { L"clear history positions timestamps erase saved resume", L"general", L"ClearSavedPositions", L"General \u2014 Clear playback position history", "settings_clear_positions" },
        { L"prevent display sleep system sleep screen awake setthreadexecutionstate", L"general", L"PreventDisplaySleep", L"General \u2014 Prevent display & system sleep", "settings_prevent_sleep" },
        { L"process priority above normal high priority frame drops cpu", L"general", L"HighProcessPriority", L"General \u2014 Above-normal process priority", "settings_high_priority" },
        // Interface > Appearance
        { L"language locale ui language system auto russian english", L"iface_appearance", L"UiLanguage", L"Appearance \u2014 Language", "language" },
        { L"theme dark light system mode color", L"iface_appearance", L"ThemeMode", L"Appearance \u2014 Theme", "settings_theme" },
        { L"backdrop mica micaalt acrylic material dwm background", L"iface_appearance", L"BackdropMode", L"Appearance \u2014 Window backdrop material", "settings_backdrop" },
        { L"legacy menu bar classic menu file view play", L"iface_appearance", L"ShowLegacyMenuBar", L"Appearance \u2014 Show legacy menu bar", "settings_show_menu_bar" },
        { L"seekbar seek hover preview timestamp chapter slider", L"iface_appearance", L"ShowSeekHoverPreview", L"Appearance \u2014 Show seekbar hover preview", "settings_show_seek_preview" },
        { L"remaining time duration show remaining elapsed", L"iface_appearance", L"TimeShowRemaining", L"Appearance \u2014 Show remaining time", "settings_show_remaining" },
        { L"hours hh:mm:ss always show hours time format", L"iface_appearance", L"TimeAlwaysShowHours", L"Appearance \u2014 Always show hours", "settings_always_hours" },
        { L"smtc windows ui media keys volume flyout transport controls", L"iface_appearance", L"EnableSmtc", L"Appearance \u2014 Control via Windows UI (SMTC)", "settings_enable_smtc" },
        { L"taskbar progress thumbnail buttons enhanced taskbar", L"iface_appearance", L"EnableTaskbarProgress", L"Appearance \u2014 Taskbar progress & thumbnail buttons", "settings_taskbar_progress" },
        // Interface > Toolbar
        { L"transport bar controls dock show controls ctrl+2", L"iface_toolbar", L"ShowControls", L"Toolbar \u2014 Show transport bar", "settings_show_controls" },
        { L"seek bar timeline slider show seekbar ctrl+1", L"iface_toolbar", L"ShowSeekBar", L"Toolbar \u2014 Show seek bar", "settings_show_seekbar" },
        { L"tracks subtitles button show tracks chapters menu", L"iface_toolbar", L"ShowTracksButton", L"Toolbar \u2014 Show Tracks & Subtitles button", "settings_show_tracks_btn" },
        { L"speed button playback speed selector show rate 1.0x", L"iface_toolbar", L"ShowSpeedButton", L"Toolbar \u2014 Show Playback Speed button", "settings_show_speed_btn" },
        { L"volume slider show volume mute slider", L"iface_toolbar", L"ShowVolumeSlider", L"Toolbar \u2014 Show Volume slider", "settings_show_volume_slider" },
        { L"playlist button show playlist pane toggle", L"iface_toolbar", L"ShowPlaylistButton", L"Toolbar \u2014 Show Playlist button", "settings_show_playlist_btn" },
        { L"fullscreen button show fullscreen toggle button", L"iface_toolbar", L"ShowFullscreenButton", L"Toolbar \u2014 Show Fullscreen button", "settings_show_fullscreen_btn" },
        { L"dock full width stretch full-width transport geometry", L"iface_toolbar", L"DockFullWidth", L"Toolbar \u2014 Full-width transport bar", "settings_dock_full_width" },
        { L"dock side margins horizontal margin px floating island", L"iface_toolbar", L"DockHorizontalMargin", L"Toolbar \u2014 Side margins (px)", "settings_dock_side_margin" },
        { L"dock bottom margin distance bottom edge", L"iface_toolbar", L"DockBottomMargin", L"Toolbar \u2014 Bottom margin (px)", "settings_dock_bottom_margin" },
        { L"auto-hide controls cursor fade idle hide dock", L"iface_toolbar", L"AutoHideControls", L"Toolbar \u2014 Auto-hide controls & cursor", "settings_autohide_controls" },
        { L"auto-hide delay seconds idle timeout hide delay", L"iface_toolbar", L"AutoHideDelaySeconds", L"Toolbar \u2014 Auto-hide delay (seconds)", "settings_autohide_delay" },
        // Interface > Input
        { L"single click play pause left click video playpause debounce", L"iface_input", L"SingleClickPlayPause", L"Input \u2014 Left click video: Play / Pause", "settings_single_click" },
        { L"double click fullscreen toggle double-click", L"iface_input", L"DoubleClickFullscreen", L"Input \u2014 Double-click video: Fullscreen", "settings_double_click_fs" },
        { L"middle click wheel button action mute fullscreen play pause", L"iface_input", L"MiddleClickAction", L"Input \u2014 Middle click action", "settings_middle_click" },
        { L"wheel action mouse wheel scroll volume seek zoom behavior", L"iface_input", L"WheelAction", L"Input \u2014 Mouse wheel action", "settings_wheel_action" },
        { L"ctrl wheel mouse wheel action scroll speed seek volume", L"iface_input", L"CtrlWheelAction", L"Input \u2014 Ctrl + Mouse wheel action", "settings_ctrl_wheel" },
        { L"volume step wheel notch percent keys volume change", L"iface_input", L"VolumeStep", L"Input \u2014 Volume step (%)", "settings_volume_step" },
        { L"keyboard shortcuts hotkeys keys reference space play pause fullscreen", L"iface_input", L"KeyboardShortcuts", L"Input \u2014 Keyboard shortcuts reference", "settings_grp_keyboard" },
        // Playback > Playback
        { L"repeat mode loop repeat one all off end playlist", L"playback_main", L"RepeatModeIndex", L"Playback \u2014 Repeat mode", "settings_repeat_mode" },
        { L"default playback speed rate newly opened files multiplier", L"playback_main", L"DefaultPlaybackRate", L"Playback \u2014 Default playback speed", "settings_default_speed" },
        { L"speed step increment ctrl+up ctrl+down adjust rate", L"playback_main", L"SpeedStep", L"Playback \u2014 Speed step", "settings_speed_step" },
        { L"keep open end file final frame hold keepopenatend", L"playback_main", L"KeepOpenAtEnd", L"Playback \u2014 Keep video open at end of file", "settings_keep_open_end" },
        { L"fast seek keyframe keyframes instant exact frame", L"playback_main", L"FastSeekKeyframes", L"Playback \u2014 Fast seek (on keyframe)", "settings_fast_seek" },
        { L"seek small jump fine seek shift seconds interval", L"playback_main", L"SeekStepSmallSeconds", L"Playback \u2014 Small jump (sec)", "settings_seek_small" },
        { L"seek jump medium standard seconds skip interval", L"playback_main", L"SeekStepSeconds", L"Playback \u2014 Medium jump (sec)", "settings_seek_medium" },
        { L"launch fullscreen automatically enter fullscreen opening start", L"playback_main", L"LaunchInFullscreen", L"Playback \u2014 Launch files in Fullscreen", "settings_launch_fs" },
        { L"exit fullscreen end playback finish return windowed", L"playback_main", L"ExitFullscreenAtEnd", L"Playback \u2014 Exit Fullscreen at end of playback", "settings_exit_fs_end" },
        { L"hide title bar fullscreen floating dock idle", L"playback_main", L"HideTitleBarInFullscreen", L"Playback \u2014 Hide title bar in Fullscreen", "settings_hide_title_fs" },
        { L"preferred audio languages track language iso codes rus eng", L"playback_main", L"PreferredAudioLang", L"Playback \u2014 Preferred audio languages", "settings_preferred_audio" },
        { L"preferred subtitle languages track language iso codes rus eng subs", L"playback_main", L"PreferredSubLang", L"Playback \u2014 Preferred subtitle languages", "settings_preferred_subs" },
        // Playback > Capture
        { L"screenshot format image png jpg jpeg webp capture", L"playback_capture", L"ScreenshotFormat", L"Capture \u2014 Image format", "settings_image_format" },
        { L"screenshot quality jpeg webp quality compression percent", L"playback_capture", L"ScreenshotQuality", L"Capture \u2014 JPEG / WebP quality", "settings_screenshot_quality" },
        { L"screenshot include subtitles burn captured frame subs", L"playback_capture", L"ScreenshotIncludeSubs", L"Capture \u2014 Include subtitles in screenshot", "settings_screenshot_subs" },
        { L"screenshot directory output folder pictures custom folder save", L"playback_capture", L"ScreenshotDirectory", L"Capture \u2014 Custom output folder", "settings_screenshot_dir" },
        // Video > Video
        { L"playback backend preferred mpv media foundation mf restart libmpv libplacebo", L"video_main", L"PreferredBackend", L"Video \u2014 Playback backend", "settings_backend" },
        { L"hardware decoding d3d11va auto safe software decode zero-copy vsr", L"video_main", L"HardwareDecoding", L"Video \u2014 Hardware decoding", "settings_hw_decoding" },
        { L"stretch mode scaling aspect fit fill crop media foundation uniform", L"video_main", L"StretchMode", L"Video \u2014 Video scaling mode", "settings_stretch_mode" },
        { L"video scaler luma scaler spline lanczos ewa bilinear shader kernel upscale", L"video_main", L"VideoScaler", L"Video \u2014 Luma scaler", "settings_luma_scaler" },
        { L"deband debanding banding dark scenes 8-bit color", L"video_main", L"EnableDeband", L"Video \u2014 Enable Debanding", "settings_enable_deband" },
        { L"dither depth dithering precision output 8-bit 10-bit", L"video_main", L"DitherDepth", L"Video \u2014 Dither depth", "settings_dither_depth" },
        { L"tone mapping hdr curve sdr display bt.2446a reinhard hable", L"video_main", L"ToneMapping", L"Video \u2014 HDR tone mapping", "settings_tone_mapping" },
        { L"deinterlace deinterlacing interlaced broadcasts filter mode", L"video_main", L"DeinterlaceMode", L"Video \u2014 Deinterlacing", "settings_deinterlace" },
        { L"nvidia vsr video super resolution upscale tensor core ai hotkey v rtx", L"video_main", L"EnableNvidiaVsr", L"Video \u2014 NVIDIA RTX Video Super Resolution (VSR)", "settings_nvidia_vsr" },
        { L"vsr scale factor upscale 1.5x 2.0x auto multiplier nvidia", L"video_main", L"NvidiaVsrScaleMode", L"Video \u2014 VSR scale factor", "settings_vsr_scale" },
        { L"nvidia true hdr hdr sdr-to-hdr tensor core conversion rtx", L"video_main", L"EnableNvidiaTrueHdr", L"Video \u2014 NVIDIA RTX Video HDR (True HDR)", "settings_nvidia_truehdr" },
        { L"color brightness -100 +100 default adjustments", L"video_main", L"ColorBrightness", L"Video \u2014 Brightness", "main_brightness" },
        { L"color contrast -100 +100 default adjustments", L"video_main", L"ColorContrast", L"Video \u2014 Contrast", "main_contrast" },
        { L"color saturation -100 +100 vivid default adjustments", L"video_main", L"ColorSaturation", L"Video \u2014 Saturation", "main_saturation" },
        { L"color gamma -100 +100 default adjustments", L"video_main", L"ColorGamma", L"Video \u2014 Gamma", "main_gamma" },
        { L"glsl shaders custom shader chain anime4k fsrcnnx libplacebo enable", L"video_main", L"EnableGlslShaders", L"Video \u2014 Enable custom GLSL shaders", "settings_enable_glsl" },
        { L"glsl shader paths preset active shader files semicolon", L"video_main", L"ActiveShaderPreset", L"Video \u2014 GLSL shader paths", "settings_glsl_paths" },
        { L"custom video filter vf lavfi unsharp mpv filter chain", L"video_main", L"CustomVideoFilter", L"Video \u2014 Custom video filter (vf)", "settings_custom_vf" },
        // Audio > Audio
        { L"audio exclusive wasapi bit-exact bypass mixer wasapiexclusive", L"audio_main", L"AudioExclusive", L"Audio \u2014 WASAPI Exclusive mode", "settings_wasapi_exclusive" },
        { L"audio channels speaker layout stereo surround 5.1 7.1 downmix passthrough", L"audio_main", L"AudioChannels", L"Audio \u2014 Speaker channel layout", "settings_speaker_layout" },
        { L"max volume percent maximum volume boost amplification 200 sound", L"audio_main", L"MaxVolumePercent", L"Audio \u2014 Maximum volume boost (%)", "settings_max_volume" },
        { L"pitch correction speed change voices scaletempo2 natural", L"audio_main", L"AudioPitchCorrection", L"Audio \u2014 Pitch correction on speed change", "settings_pitch_correction" },
        { L"audio normalize loudness normalization dynaudnorm dialogue explosions sound", L"audio_main", L"AudioNormalize", L"Audio \u2014 Audio loudness normalization", "settings_audio_normalize" },
        { L"custom audio filter af lavfi equalizer mpv filter chain sound", L"audio_main", L"CustomAudioFilter", L"Audio \u2014 Custom audio filter (af)", "settings_custom_af" },
        { L"audio delay ms sync offset sound lag hotkeys", L"audio_main", L"AudioDelayMs", L"Audio \u2014 Audio delay (ms)", "settings_audio_delay_ms" },
        // Subtitles > Subtitles
        { L"auto-load subtitles external auto discover srt ass vtt subs captions", L"subs_main", L"AutoLoadSubtitles", L"Subtitles \u2014 Auto-load external subtitles", "settings_autoload_subs" },
        { L"subtitle auto-load matching mode fuzzy exact filename folder", L"subs_main", L"SubAutoMode", L"Subtitles \u2014 Auto-load matching mode", "settings_sub_automode" },
        { L"show subtitles default default visibility subs captions visible", L"subs_main", L"SubVisibleByDefault", L"Subtitles \u2014 Show subtitles by default", "settings_subs_visible_default" },
        { L"subtitle delay ms sync offset f1 f2 subs captions timing", L"subs_main", L"SubtitleDelayMs", L"Subtitles \u2014 Subtitle delay (ms)", "settings_sub_delay_ms" },
        { L"subtitle search paths directories semicolon relative folders", L"subs_main", L"SubSearchPaths", L"Subtitles \u2014 Subtitle search paths", "settings_sub_search_paths" },
        { L"subtitle font family font srt vtt typeface subs", L"subs_main", L"SubFontFamily", L"Subtitles \u2014 Font family", "settings_sub_font_family" },
        { L"subtitle font size canvas height 720p style subs", L"subs_main", L"SubFontSize", L"Subtitles \u2014 Font size", "settings_sub_font_size" },
        { L"subtitle bold font weight text bold subs style", L"subs_main", L"SubBold", L"Subtitles \u2014 Bold font", "settings_sub_bold" },
        { L"subtitle border outline size thickness text outline", L"subs_main", L"SubBorderSize", L"Subtitles \u2014 Outline / border size", "settings_sub_border" },
        { L"subtitle shadow offset drop shadow depth text", L"subs_main", L"SubShadowOffset", L"Subtitles \u2014 Drop shadow offset", "settings_sub_shadow" },
        { L"subtitle vertical position percent anchor top bottom align", L"subs_main", L"SubVerticalPos", L"Subtitles \u2014 Vertical position (%)", "settings_sub_vpos" },
        { L"subtitle ass ssa override styles embedded script force strip", L"subs_main", L"SubAssOverride", L"Subtitles \u2014 Override ASS/SSA styles", "settings_sub_ass_override" },
        { L"scale subtitles window size visual resolution subs scalebywindow", L"subs_main", L"SubScaleByWindow", L"Subtitles \u2014 Scale subtitles with window size", "settings_sub_scale_window" },
        { L"subtitle scale multiplier factor global size subs", L"subs_main", L"SubScaleFactor", L"Subtitles \u2014 Subtitle scale multiplier", "settings_sub_scale_factor" },
        { L"fix subtitle timing overlaps timestamps gaps srt subs", L"subs_main", L"SubFixTiming", L"Subtitles \u2014 Fix subtitle timing overlaps", "settings_sub_fix_timing" },
        // Subtitles > AI subtitles
        { L"ai target language translation chapters auto system language subtitles", L"subs_ai", L"AiTargetLanguage", L"AI subtitles \u2014 Target translation & chapters language", "settings_ai_target_lang" },
        { L"ai compute device cuda vulkan cpu llama.cpp gpu ai subtitles", L"subs_ai", L"AiComputeDevice", L"AI subtitles \u2014 Compute device (llama.cpp)", "settings_ai_compute" },
        { L"ai translate subtitles generated hy-mt2 timecodes translate", L"subs_ai", L"AiTranslateSubtitles", L"AI subtitles \u2014 Translate generated subtitles", "settings_ai_translate" },
        { L"ai generate chapters timecodes qwen chapters txt", L"subs_ai", L"AiGenerateChapters", L"AI subtitles \u2014 Generate chapters / timecodes", "settings_ai_chapters" },
        { L"ai export transcript timestamped transcript txt speech", L"subs_ai", L"AiExportTranscript", L"AI subtitles \u2014 Export timestamped transcript", "settings_ai_transcript" },
        { L"ai transcript export directory folder beside video save", L"subs_ai", L"AiTranscriptDirectory", L"AI subtitles \u2014 Transcript export folder", "settings_ai_transcript_dir" },
        { L"ai setup models download prepare parakeet hy-mt2 qwen gguf onnx install", L"subs_ai", L"SetupAIModels", L"AI subtitles \u2014 Setup AI Models", "settings_ai_setup_title" },
        // Advanced > Tuning
        { L"demuxer cache size mb buffer network streams buffering cache", L"adv_tuning", L"DemuxerCacheMb", L"Tuning \u2014 Demuxer cache size (MB)", "settings_demuxer_cache" },
        { L"read-ahead buffer seconds buffered ahead readahead cache buffering", L"adv_tuning", L"ReadAheadSeconds", L"Tuning \u2014 Read-ahead buffer (seconds)", "settings_readahead" },
        { L"video sync mode synchronization audio clock display-resample desync sync", L"adv_tuning", L"VideoSyncMode", L"Tuning \u2014 Video synchronization mode", "settings_video_sync" },
        { L"temporal interpolation smooth motion judder display-resample frame", L"adv_tuning", L"EnableInterpolation", L"Tuning \u2014 Temporal interpolation (Smooth motion)", "settings_interpolation" },
        { L"icc profile auto load windows icc display profile color-managed wide-gamut", L"adv_tuning", L"IccProfileAuto", L"Tuning \u2014 Auto-load Windows ICC display profile", "settings_icc_auto" },
        { L"gpu shader cache compiled libplacebo shaders disk cache startup", L"adv_tuning", L"GpuShaderCache", L"Tuning \u2014 GPU shader cache", "settings_gpu_shader_cache" },
        { L"enable ipc server mpv json named pipe remote scripts ipcpipe", L"adv_tuning", L"EnableIpcServer", L"Tuning \u2014 Enable mpv JSON IPC pipe", "settings_ipc_enable" },
        { L"ipc pipe name named pipe path endpoint remote control pipe", L"adv_tuning", L"IpcPipeName", L"Tuning \u2014 Named pipe path", "settings_ipc_pipe_name" },
        // Advanced > About
        { L"storage mode portable settings file path folder localappdata config location", L"about", L"StorageInfo", L"About \u2014 Storage mode & settings file path", "settings_grp_storage" },
        { L"open folder config folder explorer settings.json positions.json browse", L"about", L"OpenFolder", L"About \u2014 Open configuration folder", "settings_open_config_folder" },
        { L"reset settings factory defaults restore defaults resetall clean", L"about", L"ResetAll", L"About \u2014 Reset all settings to factory defaults", "settings_reset_all_title" },
    };

    // Search helpers: match the English synonym terms plus the localized
    // setting title in the current UI language (e.g. Russian titles in RU mode).
    static std::wstring LowerSearchText(std::wstring s)
    {
        for (auto& c : s)
        {
            if (c >= L'\u0410' && c <= L'\u042F') c = static_cast<wchar_t>(c + 32);
            else if (c == L'\u0401') c = L'\u0451';
            else c = static_cast<wchar_t>(std::towlower(c));
        }
        return s;
    }

    static const char* SectionKeyForTag(const wchar_t* tag)
    {
        std::wstring t{ tag };
        if (t == L"general") return "nav_general";
        if (t == L"iface_appearance") return "nav_appearance";
        if (t == L"iface_toolbar") return "nav_toolbar";
        if (t == L"iface_input") return "nav_input";
        if (t == L"playback_main") return "nav_playback";
        if (t == L"playback_capture") return "nav_capture";
        if (t == L"video_main") return "nav_video";
        if (t == L"audio_main") return "nav_audio";
        if (t == L"subs_main") return "nav_subtitles";
        if (t == L"subs_ai") return "nav_sub_ai";
        if (t == L"adv_tuning") return "nav_tuning";
        if (t == L"about") return "nav_about";
        return nullptr;
    }

    static std::wstring SearchDisplayFor(SearchEntry const& entry)
    {
        const char* sectionKey = SectionKeyForTag(entry.tag);
        std::wstring section = sectionKey ? ::MpcWin11::Core::L10n(sectionKey) : std::wstring{ entry.tag };
        return section + L" \u2014 " + ::MpcWin11::Core::L10n(entry.titleKey);
    }

    void SettingsWindow::SettingsSearchBox_TextChanged(AutoSuggestBox const& sender, AutoSuggestBoxTextChangedEventArgs const& args)
    {
        // Filter on typing and on programmatic sets (e.g. assistive tech via UIA);
        // skip only SuggestionChosen, where the box already took the chosen text.
        if (args.Reason() == AutoSuggestionBoxTextChangeReason::SuggestionChosen)
        {
            return;
        }
        std::wstring query = LowerSearchText(std::wstring{ sender.Text().c_str() });
        std::wstring mappedQuery = query;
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
            for (auto& c : mappedQuery)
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
                std::wstring haystack = LowerSearchText(std::wstring{ entry.terms } + L" " + ::MpcWin11::Core::L10n(entry.titleKey));
                bool matches = haystack.find(query) != std::wstring::npos
                    || (!mappedQuery.empty() && mappedQuery != query && haystack.find(mappedQuery) != std::wstring::npos);
                if (matches)
                {
                    results.Append(box_value(hstring{ SearchDisplayFor(entry) }));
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
            if (display == SearchDisplayFor(entry) || display == entry.display)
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
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_opening"));
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_autoplay"), ::MpcWin11::Core::L10n("settings_autoplay_desc"), d.AutoPlayOnOpen, L"AutoPlayOnOpen");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_single_instance"), ::MpcWin11::Core::L10n("settings_single_instance_desc"), d.SingleInstance, L"SingleInstance");
            AddActionRow(g1,
                ::MpcWin11::Core::L10n("settings_register_openwith"),
                ::MpcWin11::Core::L10n("settings_register_openwith_desc"),
                ::MpcWin11::Core::L10n("settings_register_btn"), true, L"RegisterOpenWith", [this]() { RegisterOpenWithAction(); });

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_window"));
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_always_on_top"), ::MpcWin11::Core::L10n("settings_always_on_top_desc"), d.AlwaysOnTop, L"AlwaysOnTop");
            AddComboIndex(g2, ::MpcWin11::Core::L10n("settings_titlebar_display"), ::MpcWin11::Core::L10n("settings_titlebar_display_desc"), d.TitleBarDisplayMode,
                { ::MpcWin11::Core::L10n("settings_titlebar_filename"), ::MpcWin11::Core::L10n("settings_titlebar_fullpath"), ::MpcWin11::Core::L10n("settings_titlebar_appname") }, L"TitleBarDisplayMode");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_remember_window_size"), ::MpcWin11::Core::L10n("settings_remember_window_size_desc"), d.RememberWindowSize, L"RememberWindowSize");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_pause_minimized"), ::MpcWin11::Core::L10n("settings_pause_minimized_desc"), d.PauseWhenMinimized, L"PauseWhenMinimized");

            auto g3 = AddGroup(::MpcWin11::Core::L10n("settings_grp_history"));
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_remember_position"), ::MpcWin11::Core::L10n("settings_remember_position_desc"), d.RememberPosition, L"RememberPosition");
            AddActionRow(g3, ::MpcWin11::Core::L10n("settings_clear_positions"), ::MpcWin11::Core::L10n("settings_clear_positions_desc"), ::MpcWin11::Core::L10n("settings_clear_history_btn"), false, L"ClearSavedPositions", [this]()
            {
                m_settingsStore.ClearSavedPositions();
                if (m_onApplied)
                {
                    m_onApplied();
                }
                ShowSettingsStatus(InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("settings_history_cleared") }, hstring{ ::MpcWin11::Core::L10n("settings_history_cleared_msg") });
            });

            auto g4 = AddGroup(::MpcWin11::Core::L10n("settings_grp_system"));
            AddToggle(g4, ::MpcWin11::Core::L10n("settings_prevent_sleep"), ::MpcWin11::Core::L10n("settings_prevent_sleep_desc"), d.PreventDisplaySleep, L"PreventDisplaySleep");
            AddToggle(g4, ::MpcWin11::Core::L10n("settings_high_priority"), ::MpcWin11::Core::L10n("settings_high_priority_desc"), d.HighProcessPriority, L"HighProcessPriority");
        }
        else if (tag == L"iface_appearance")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_lang_theme"));
            AddComboValue(g1, ::MpcWin11::Core::L10n("language"), ::MpcWin11::Core::L10n("language_desc"), d.UiLanguage,
                {
                    { ::MpcWin11::Core::L10n("settings_lang_auto_win11"), L"auto" },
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
            AddComboIndex(g1, ::MpcWin11::Core::L10n("settings_theme"), ::MpcWin11::Core::L10n("settings_theme_desc"), d.ThemeMode,
                { ::MpcWin11::Core::L10n("settings_theme_system"), ::MpcWin11::Core::L10n("settings_theme_dark"), ::MpcWin11::Core::L10n("settings_theme_light") }, L"ThemeMode", [this](int32_t m) { ApplyThemeToWindow(m); });
            AddComboIndex(g1, ::MpcWin11::Core::L10n("settings_backdrop"), ::MpcWin11::Core::L10n("settings_backdrop_desc"), d.BackdropMode,
                { ::MpcWin11::Core::L10n("settings_backdrop_mica_alt"), ::MpcWin11::Core::L10n("settings_backdrop_mica_base"), ::MpcWin11::Core::L10n("settings_backdrop_acrylic") }, L"BackdropMode", [this](int32_t m) { ApplyBackdropToWindow(m); });

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_display_time"));
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_show_menu_bar"), ::MpcWin11::Core::L10n("settings_show_menu_bar_desc"), d.ShowLegacyMenuBar, L"ShowLegacyMenuBar");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_show_seek_preview"), ::MpcWin11::Core::L10n("settings_show_seek_preview_desc"), d.ShowSeekHoverPreview, L"ShowSeekHoverPreview");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_show_remaining"), ::MpcWin11::Core::L10n("settings_show_remaining_desc"), d.TimeShowRemaining, L"TimeShowRemaining");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_always_hours"), ::MpcWin11::Core::L10n("settings_always_hours_desc"), d.TimeAlwaysShowHours, L"TimeAlwaysShowHours");

            auto g3 = AddGroup(::MpcWin11::Core::L10n("settings_grp_windows_integration"));
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_enable_smtc"), ::MpcWin11::Core::L10n("settings_enable_smtc_desc"), d.EnableSmtc, L"EnableSmtc");
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_taskbar_progress"), ::MpcWin11::Core::L10n("settings_taskbar_progress_desc"), d.EnableTaskbarProgress, L"EnableTaskbarProgress");
        }
        else if (tag == L"iface_toolbar")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_transport"));
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_show_controls"), ::MpcWin11::Core::L10n("settings_show_controls_desc"), d.ShowControls, L"ShowControls");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_show_seekbar"), ::MpcWin11::Core::L10n("settings_show_seekbar_desc"), d.ShowSeekBar, L"ShowSeekBar");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_show_tracks_btn"), ::MpcWin11::Core::L10n("settings_show_tracks_btn_desc"), d.ShowTracksButton, L"ShowTracksButton");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_show_speed_btn"), ::MpcWin11::Core::L10n("settings_show_speed_btn_desc"), d.ShowSpeedButton, L"ShowSpeedButton");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_show_volume_slider"), ::MpcWin11::Core::L10n("settings_show_volume_slider_desc"), d.ShowVolumeSlider, L"ShowVolumeSlider");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_show_playlist_btn"), ::MpcWin11::Core::L10n("settings_show_playlist_btn_desc"), d.ShowPlaylistButton, L"ShowPlaylistButton");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_show_fullscreen_btn"), ::MpcWin11::Core::L10n("settings_show_fullscreen_btn_desc"), d.ShowFullscreenButton, L"ShowFullscreenButton");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_layout_autohide"));
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_dock_full_width"), ::MpcWin11::Core::L10n("settings_dock_full_width_desc"), d.DockFullWidth, L"DockFullWidth");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_dock_side_margin"), ::MpcWin11::Core::L10n("settings_dock_side_margin_desc"), d.DockHorizontalMargin, 0, 80, 2, L"DockHorizontalMargin");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_dock_bottom_margin"), ::MpcWin11::Core::L10n("settings_dock_bottom_margin_desc"), d.DockBottomMargin, 0, 48, 2, L"DockBottomMargin");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_autohide_controls"), ::MpcWin11::Core::L10n("settings_autohide_controls_desc"), d.AutoHideControls, L"AutoHideControls");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_autohide_delay"), ::MpcWin11::Core::L10n("settings_autohide_delay_desc"), d.AutoHideDelaySeconds, 1, 30, 1, L"AutoHideDelaySeconds");
        }
        else if (tag == L"iface_input")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_mouse"));
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_single_click"), ::MpcWin11::Core::L10n("settings_single_click_desc"), d.SingleClickPlayPause, L"SingleClickPlayPause");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_double_click_fs"), ::MpcWin11::Core::L10n("settings_double_click_fs_desc"), d.DoubleClickFullscreen, L"DoubleClickFullscreen");
            AddComboIndex(g1, ::MpcWin11::Core::L10n("settings_middle_click"), ::MpcWin11::Core::L10n("settings_middle_click_desc"), d.MiddleClickAction,
                { ::MpcWin11::Core::L10n("settings_opt_none"), ::MpcWin11::Core::L10n("settings_opt_toggle_fs"), ::MpcWin11::Core::L10n("settings_opt_mute_toggle"), ::MpcWin11::Core::L10n("play_pause") }, L"MiddleClickAction");
            AddComboIndex(g1, ::MpcWin11::Core::L10n("settings_wheel_action"), ::MpcWin11::Core::L10n("settings_wheel_action_desc"), d.WheelAction,
                { ::MpcWin11::Core::L10n("volume"), ::MpcWin11::Core::L10n("settings_opt_seek"), ::MpcWin11::Core::L10n("settings_opt_video_zoom") }, L"WheelAction");
            AddComboIndex(g1, ::MpcWin11::Core::L10n("settings_ctrl_wheel"), ::MpcWin11::Core::L10n("settings_ctrl_wheel_desc"), d.CtrlWheelAction,
                { ::MpcWin11::Core::L10n("volume"), ::MpcWin11::Core::L10n("settings_opt_seek"), ::MpcWin11::Core::L10n("settings_opt_playback_speed") }, L"CtrlWheelAction");
            AddIntBox(g1, ::MpcWin11::Core::L10n("settings_volume_step"), ::MpcWin11::Core::L10n("settings_volume_step_desc"), d.VolumeStep, 1, 25, 1, L"VolumeStep");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_keyboard"));
            TextBlock keys;
            keys.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
            keys.FontSize(12);
            keys.IsTextSelectionEnabled(true);
            keys.IsTabStop(true);
            Automation::AutomationProperties::SetAutomationId(keys, L"KeyboardShortcuts");
            keys.TextWrapping(TextWrapping::Wrap);
            keys.Text(hstring{ ::MpcWin11::Core::L10n("settings_keyboard_shortcuts_text") });
            g2.Children().Append(keys);
        }
        else if (tag == L"playback_main")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_basics"));
            AddComboIndex(g1, ::MpcWin11::Core::L10n("settings_repeat_mode"), ::MpcWin11::Core::L10n("settings_repeat_mode_desc"), d.RepeatModeIndex,
                { ::MpcWin11::Core::L10n("stats_off"), ::MpcWin11::Core::L10n("main_repeat_one_item"), ::MpcWin11::Core::L10n("main_repeat_all_item") }, L"RepeatModeIndex");
            AddDoubleBox(g1, ::MpcWin11::Core::L10n("settings_default_speed"), ::MpcWin11::Core::L10n("settings_default_speed_desc"), d.DefaultPlaybackRate, 0.25, 4.0, 0.25, L"DefaultPlaybackRate");
            AddDoubleBox(g1, ::MpcWin11::Core::L10n("settings_speed_step"), ::MpcWin11::Core::L10n("settings_speed_step_desc"), d.SpeedStep, 0.05, 1.0, 0.05, L"SpeedStep");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_keep_open_end"), ::MpcWin11::Core::L10n("settings_keep_open_end_desc"), d.KeepOpenAtEnd, L"KeepOpenAtEnd");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_seeking"));
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_fast_seek"), ::MpcWin11::Core::L10n("settings_fast_seek_desc"), d.FastSeekKeyframes, L"FastSeekKeyframes");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_seek_small"), ::MpcWin11::Core::L10n("settings_seek_small_desc"), d.SeekStepSmallSeconds, 1, 30, 1, L"SeekStepSmallSeconds");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_seek_medium"), ::MpcWin11::Core::L10n("settings_seek_medium_desc"), d.SeekStepSeconds, 1, 120, 1, L"SeekStepSeconds");

            auto g3 = AddGroup(::MpcWin11::Core::L10n("settings_grp_fullscreen"));
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_launch_fs"), ::MpcWin11::Core::L10n("settings_launch_fs_desc"), d.LaunchInFullscreen, L"LaunchInFullscreen");
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_exit_fs_end"), ::MpcWin11::Core::L10n("settings_exit_fs_end_desc"), d.ExitFullscreenAtEnd, L"ExitFullscreenAtEnd");
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_hide_title_fs"), ::MpcWin11::Core::L10n("settings_hide_title_fs_desc"), d.HideTitleBarInFullscreen, L"HideTitleBarInFullscreen");

            auto g4 = AddGroup(::MpcWin11::Core::L10n("settings_grp_preferred_tracks"));
            AddTextBox(g4, ::MpcWin11::Core::L10n("settings_preferred_audio"), ::MpcWin11::Core::L10n("settings_preferred_langs_desc"), d.PreferredAudioLang, L"rus,ru,eng,en", L"PreferredAudioLang");
            AddTextBox(g4, ::MpcWin11::Core::L10n("settings_preferred_subs"), ::MpcWin11::Core::L10n("settings_preferred_langs_desc"), d.PreferredSubLang, L"rus,ru,eng,en", L"PreferredSubLang");
        }
        else if (tag == L"playback_capture")
        {
            auto g = AddGroup(::MpcWin11::Core::L10n("settings_grp_capture"));
            AddComboValue(g, ::MpcWin11::Core::L10n("settings_image_format"), ::MpcWin11::Core::L10n("settings_image_format_desc"), d.ScreenshotFormat,
                { { ::MpcWin11::Core::L10n("settings_opt_png"), L"png" }, { L"JPEG", L"jpg" }, { L"WebP", L"webp" } }, L"ScreenshotFormat");
            AddIntBox(g, ::MpcWin11::Core::L10n("settings_screenshot_quality"), ::MpcWin11::Core::L10n("settings_screenshot_quality_desc"), d.ScreenshotQuality, 1, 100, 5, L"ScreenshotQuality");
            AddToggle(g, ::MpcWin11::Core::L10n("settings_screenshot_subs"), ::MpcWin11::Core::L10n("settings_screenshot_subs_desc"), d.ScreenshotIncludeSubs, L"ScreenshotIncludeSubs");
            AddTextBox(g, ::MpcWin11::Core::L10n("settings_screenshot_dir"), ::MpcWin11::Core::L10n("settings_screenshot_dir_desc"), d.ScreenshotDirectory, ::MpcWin11::Core::L10n("settings_screenshot_dir_ph"), L"ScreenshotDirectory");
        }
        else if (tag == L"video_main")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_output"));
            AddComboValue(g1, ::MpcWin11::Core::L10n("settings_backend"), ::MpcWin11::Core::L10n("settings_backend_desc"), d.PreferredBackend,
                { { L"libmpv + libplacebo (D3D11)", L"mpv" }, { L"Windows Media Foundation", L"mf" } }, L"PreferredBackend");
            AddComboValue(g1, ::MpcWin11::Core::L10n("settings_hw_decoding"), ::MpcWin11::Core::L10n("settings_hw_decoding_desc"), d.HardwareDecoding,
                { { L"D3D11VA (Zero-copy, RTX VSR)", L"d3d11va" }, { ::MpcWin11::Core::L10n("settings_opt_auto_safe"), L"auto-safe" }, { ::MpcWin11::Core::L10n("settings_opt_software"), L"no" } }, L"HardwareDecoding");
            AddComboIndex(g1, ::MpcWin11::Core::L10n("settings_stretch_mode"), ::MpcWin11::Core::L10n("settings_stretch_mode_desc"), d.StretchMode,
                { ::MpcWin11::Core::L10n("settings_opt_fit"), ::MpcWin11::Core::L10n("settings_opt_crop"), ::MpcWin11::Core::L10n("settings_opt_stretch") }, L"StretchMode");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_scaling_quality"));
            AddComboValue(g2, ::MpcWin11::Core::L10n("settings_luma_scaler"), ::MpcWin11::Core::L10n("settings_luma_scaler_desc"), d.VideoScaler,
                { { L"Spline36 (Balanced)", L"spline36" }, { L"Lanczos (Sharp)", L"lanczos" }, { L"EWA Lanczos (High quality)", L"ewa_lanczos" }, { L"Bilinear (Fastest)", L"bilinear" } }, L"VideoScaler");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_enable_deband"), ::MpcWin11::Core::L10n("settings_enable_deband_desc"), d.EnableDeband, L"EnableDeband");
            AddComboValue(g2, ::MpcWin11::Core::L10n("settings_dither_depth"), ::MpcWin11::Core::L10n("settings_dither_depth_desc"), d.DitherDepth,
                { { ::MpcWin11::Core::L10n("settings_opt_auto"), L"auto" }, { ::MpcWin11::Core::L10n("settings_opt_8bit"), L"8" }, { ::MpcWin11::Core::L10n("settings_opt_10bit"), L"10" }, { ::MpcWin11::Core::L10n("settings_opt_disabled"), L"no" } }, L"DitherDepth");
            AddComboValue(g2, ::MpcWin11::Core::L10n("settings_tone_mapping"), ::MpcWin11::Core::L10n("settings_tone_mapping_desc"), d.ToneMapping,
                { { ::MpcWin11::Core::L10n("settings_opt_auto"), L"auto" }, { L"BT.2446a", L"bt.2446a" }, { L"Spline", L"spline" }, { L"Reinhard", L"reinhard" }, { L"Hable", L"hable" } }, L"ToneMapping");
            AddComboValue(g2, ::MpcWin11::Core::L10n("settings_deinterlace"), ::MpcWin11::Core::L10n("settings_deinterlace_desc"), d.DeinterlaceMode,
                { { ::MpcWin11::Core::L10n("settings_opt_auto"), L"auto" }, { ::MpcWin11::Core::L10n("stats_off"), L"no" }, { ::MpcWin11::Core::L10n("settings_opt_force_on"), L"yes" } }, L"DeinterlaceMode");

            auto g3 = AddGroup(L"NVIDIA RTX");
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_nvidia_vsr"), ::MpcWin11::Core::L10n("settings_nvidia_vsr_desc"), d.EnableNvidiaVsr, L"EnableNvidiaVsr");
            AddComboIndex(g3, ::MpcWin11::Core::L10n("settings_vsr_scale"), ::MpcWin11::Core::L10n("settings_vsr_scale_desc"), d.NvidiaVsrScaleMode,
                { ::MpcWin11::Core::L10n("settings_opt_auto_viewport"), L"1.5x", L"2.0x" }, L"NvidiaVsrScaleMode");
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_nvidia_truehdr"), ::MpcWin11::Core::L10n("settings_nvidia_truehdr_desc"), d.EnableNvidiaTrueHdr, L"EnableNvidiaTrueHdr");

            auto g4 = AddGroup(::MpcWin11::Core::L10n("settings_grp_color"));
            AddIntBox(g4, L"Brightness", ::MpcWin11::Core::L10n("settings_color_range_desc"), d.ColorBrightness, -100, 100, 5, L"ColorBrightness");
            AddIntBox(g4, L"Contrast", ::MpcWin11::Core::L10n("settings_color_range_desc"), d.ColorContrast, -100, 100, 5, L"ColorContrast");
            AddIntBox(g4, L"Saturation", ::MpcWin11::Core::L10n("settings_color_range_desc"), d.ColorSaturation, -100, 100, 5, L"ColorSaturation");
            AddIntBox(g4, L"Gamma", ::MpcWin11::Core::L10n("settings_color_range_desc"), d.ColorGamma, -100, 100, 5, L"ColorGamma");

            auto g5 = AddGroup(::MpcWin11::Core::L10n("settings_grp_custom_shaders"));
            AddToggle(g5, ::MpcWin11::Core::L10n("settings_enable_glsl"), ::MpcWin11::Core::L10n("settings_enable_glsl_desc"), d.EnableGlslShaders, L"EnableGlslShaders");
            AddTextBox(g5, ::MpcWin11::Core::L10n("settings_glsl_paths"), ::MpcWin11::Core::L10n("settings_glsl_paths_desc"), d.ActiveShaderPreset, L"C:\\shaders\\FSRCNNX.glsl", L"ActiveShaderPreset");
            AddTextBox(g5, ::MpcWin11::Core::L10n("settings_custom_vf"), ::MpcWin11::Core::L10n("settings_custom_vf_desc"), d.CustomVideoFilter, ::MpcWin11::Core::L10n("settings_custom_vf_ph"), L"CustomVideoFilter");
        }
        else if (tag == L"audio_main")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_output"));
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_wasapi_exclusive"), ::MpcWin11::Core::L10n("settings_wasapi_exclusive_desc"), d.AudioExclusive, L"AudioExclusive");
            AddComboValue(g1, ::MpcWin11::Core::L10n("settings_speaker_layout"), ::MpcWin11::Core::L10n("settings_speaker_layout_desc"), d.AudioChannels,
                { { ::MpcWin11::Core::L10n("settings_opt_auto_safe"), L"auto-safe" }, { ::MpcWin11::Core::L10n("settings_opt_stereo"), L"stereo" }, { ::MpcWin11::Core::L10n("settings_opt_surround51"), L"5.1" }, { ::MpcWin11::Core::L10n("settings_opt_surround71"), L"7.1" } }, L"AudioChannels");
            AddIntBox(g1, ::MpcWin11::Core::L10n("settings_max_volume"), ::MpcWin11::Core::L10n("settings_max_volume_desc"), d.MaxVolumePercent, 100, 200, 10, L"MaxVolumePercent");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_processing"));
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_pitch_correction"), ::MpcWin11::Core::L10n("settings_pitch_correction_desc"), d.AudioPitchCorrection, L"AudioPitchCorrection");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_audio_normalize"), ::MpcWin11::Core::L10n("settings_audio_normalize_desc"), d.AudioNormalize, L"AudioNormalize");
            AddTextBox(g2, ::MpcWin11::Core::L10n("settings_custom_af"), ::MpcWin11::Core::L10n("settings_custom_af_desc"), d.CustomAudioFilter, ::MpcWin11::Core::L10n("settings_custom_af_ph"), L"CustomAudioFilter");

            auto g3 = AddGroup(::MpcWin11::Core::L10n("settings_grp_sync"));
            AddIntBox(g3, ::MpcWin11::Core::L10n("settings_audio_delay_ms"), ::MpcWin11::Core::L10n("settings_audio_delay_ms_desc"), d.AudioDelayMs, -60000, 60000, 50, L"AudioDelayMs");
        }
        else if (tag == L"subs_main")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_loading"));
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_autoload_subs"), ::MpcWin11::Core::L10n("settings_autoload_subs_desc"), d.AutoLoadSubtitles, L"AutoLoadSubtitles");
            AddComboValue(g1, ::MpcWin11::Core::L10n("settings_sub_automode"), ::MpcWin11::Core::L10n("settings_sub_automode_desc"), d.SubAutoMode,
                { { ::MpcWin11::Core::L10n("settings_opt_fuzzy"), L"fuzzy" }, { ::MpcWin11::Core::L10n("settings_opt_exact"), L"exact" }, { ::MpcWin11::Core::L10n("settings_opt_all_in_folder"), L"all" }, { ::MpcWin11::Core::L10n("settings_opt_disabled"), L"no" } }, L"SubAutoMode");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_subs_visible_default"), ::MpcWin11::Core::L10n("settings_subs_visible_default_desc"), d.SubVisibleByDefault, L"SubVisibleByDefault");
            AddIntBox(g1, ::MpcWin11::Core::L10n("settings_sub_delay_ms"), ::MpcWin11::Core::L10n("settings_sub_delay_ms_desc"), d.SubtitleDelayMs, -60000, 60000, 100, L"SubtitleDelayMs");
            AddTextBox(g1, ::MpcWin11::Core::L10n("settings_sub_search_paths"), ::MpcWin11::Core::L10n("settings_sub_search_paths_desc"), d.SubSearchPaths, L".;subtitles;subs", L"SubSearchPaths");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_style"));
            AddTextBox(g2, ::MpcWin11::Core::L10n("settings_sub_font_family"), ::MpcWin11::Core::L10n("settings_sub_font_family_desc"), d.SubFontFamily, L"Segoe UI", L"SubFontFamily");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_sub_font_size"), ::MpcWin11::Core::L10n("settings_sub_font_size_desc"), d.SubFontSize, 16, 120, 2, L"SubFontSize");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_sub_bold"), ::MpcWin11::Core::L10n("settings_sub_bold_desc"), d.SubBold, L"SubBold");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_sub_border"), ::MpcWin11::Core::L10n("settings_sub_border_desc"), d.SubBorderSize, 0, 10, 1, L"SubBorderSize");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_sub_shadow"), ::MpcWin11::Core::L10n("settings_sub_shadow_desc"), d.SubShadowOffset, 0, 10, 1, L"SubShadowOffset");
            AddIntBox(g2, ::MpcWin11::Core::L10n("settings_sub_vpos"), ::MpcWin11::Core::L10n("settings_sub_vpos_desc"), d.SubVerticalPos, 0, 100, 1, L"SubVerticalPos");
            AddComboValue(g2, ::MpcWin11::Core::L10n("settings_sub_ass_override"), ::MpcWin11::Core::L10n("settings_sub_ass_override_desc"), d.SubAssOverride,
                { { ::MpcWin11::Core::L10n("settings_opt_ass_no"), L"no" }, { ::MpcWin11::Core::L10n("settings_opt_ass_yes"), L"yes" }, { ::MpcWin11::Core::L10n("settings_opt_ass_force"), L"force" }, { ::MpcWin11::Core::L10n("settings_opt_ass_strip"), L"strip" } }, L"SubAssOverride");

            auto g3 = AddGroup(::MpcWin11::Core::L10n("settings_grp_scale_timing"));
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_sub_scale_window"), ::MpcWin11::Core::L10n("settings_sub_scale_window_desc"), d.SubScaleByWindow, L"SubScaleByWindow");
            AddDoubleBox(g3, ::MpcWin11::Core::L10n("settings_sub_scale_factor"), ::MpcWin11::Core::L10n("settings_sub_scale_factor_desc"), d.SubScaleFactor, 0.25, 3.0, 0.1, L"SubScaleFactor");
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_sub_fix_timing"), ::MpcWin11::Core::L10n("settings_sub_fix_timing_desc"), d.SubFixTiming, L"SubFixTiming");
        }
        else if (tag == L"subs_ai")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_ai_stack"));
            AddComboValue(g1, ::MpcWin11::Core::L10n("settings_ai_target_lang"), ::MpcWin11::Core::L10n("settings_ai_target_lang_desc"), d.AiTargetLanguage,
                {
                    { ::MpcWin11::Core::L10n("settings_lang_auto_system"), L"auto" },
                    { L"Русский (Russian)", L"ru" },
                    { L"English", L"en" },
                    { L"Українська (Ukrainian)", L"uk" },
                    { L"Deutsch (German)", L"de" },
                    { L"Français (French)", L"fr" },
                    { L"Español (Spanish)", L"es" },
                    { L"中文 (Chinese)", L"zh" },
                    { L"日本語 (Japanese)", L"ja" }
                }, L"AiTargetLanguage");
            AddComboValue(g1, ::MpcWin11::Core::L10n("settings_ai_compute"), ::MpcWin11::Core::L10n("settings_ai_compute_desc"), d.AiComputeDevice,
                { { L"NVIDIA CUDA (RTX GPU)", L"cuda" }, { L"Vulkan GPU", L"vulkan" }, { L"CPU", L"cpu" } }, L"AiComputeDevice");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_ai_translate"), ::MpcWin11::Core::L10n("settings_ai_translate_desc"), d.AiTranslateSubtitles, L"AiTranslateSubtitles");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_ai_chapters"), ::MpcWin11::Core::L10n("settings_ai_chapters_desc"), d.AiGenerateChapters, L"AiGenerateChapters");
            AddToggle(g1, ::MpcWin11::Core::L10n("settings_ai_transcript"), ::MpcWin11::Core::L10n("settings_ai_transcript_desc"), d.AiExportTranscript, L"AiExportTranscript");
            AddTextBox(g1, ::MpcWin11::Core::L10n("settings_ai_transcript_dir"), ::MpcWin11::Core::L10n("settings_ai_transcript_dir_desc"), d.AiTranscriptDirectory, ::MpcWin11::Core::L10n("settings_ai_transcript_dir_ph"), L"AiTranscriptDirectory");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_ai_cache"));
            AddActionRow(g2,
                ::MpcWin11::Core::L10n("settings_ai_setup_title"),
                ::MpcWin11::Core::L10n("settings_ai_setup_desc"),
                ::MpcWin11::Core::L10n("settings_ai_setup_btn"), true, L"SetupAIModels", [this]()
                {
                    std::wstring exeBuf(32768, L'\0');
                    DWORD len = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
                    exeBuf.resize(len);
                    std::filesystem::path scriptPath = std::filesystem::path(exeBuf).parent_path() / L"scripts" / L"ai_pipeline.py";
                    std::wstring dev = m_settingsStore.Data().AiComputeDevice;
                    if (dev != L"cuda" && dev != L"vulkan" && dev != L"cpu") dev = L"cuda";
                    std::wstring cmdArgs = L"/k python \"" + scriptPath.wstring() + L"\" --setup-only --device " + dev;
                    ShellExecuteW(nullptr, L"open", L"cmd.exe", cmdArgs.c_str(), nullptr, SW_SHOWNORMAL);
                    ShowSettingsStatus(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("settings_ai_setup_started") }, hstring{ ::MpcWin11::Core::L10n("settings_ai_setup_started_msg") });
                });
        }
        else if (tag == L"adv_tuning")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_buffering"));
            AddIntBox(g1, ::MpcWin11::Core::L10n("settings_demuxer_cache"), ::MpcWin11::Core::L10n("settings_demuxer_cache_desc"), d.DemuxerCacheMb, 16, 2048, 16, L"DemuxerCacheMb");
            AddIntBox(g1, ::MpcWin11::Core::L10n("settings_readahead"), ::MpcWin11::Core::L10n("settings_readahead_desc"), d.ReadAheadSeconds, 1, 600, 5, L"ReadAheadSeconds");

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_sync_color"));
            AddComboValue(g2, ::MpcWin11::Core::L10n("settings_video_sync"), ::MpcWin11::Core::L10n("settings_video_sync_desc"), d.VideoSyncMode,
                { { ::MpcWin11::Core::L10n("settings_opt_audio_clock"), L"audio" }, { ::MpcWin11::Core::L10n("settings_opt_display_resample"), L"display-resample" }, { ::MpcWin11::Core::L10n("settings_opt_desync"), L"desync" } }, L"VideoSyncMode");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_interpolation"), ::MpcWin11::Core::L10n("settings_interpolation_desc"), d.EnableInterpolation, L"EnableInterpolation");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_icc_auto"), ::MpcWin11::Core::L10n("settings_icc_auto_desc"), d.IccProfileAuto, L"IccProfileAuto");
            AddToggle(g2, ::MpcWin11::Core::L10n("settings_gpu_shader_cache"), ::MpcWin11::Core::L10n("settings_gpu_shader_cache_desc"), d.GpuShaderCache, L"GpuShaderCache");

            auto g3 = AddGroup(::MpcWin11::Core::L10n("settings_grp_remote"));
            AddToggle(g3, ::MpcWin11::Core::L10n("settings_ipc_enable"), ::MpcWin11::Core::L10n("settings_ipc_enable_desc"), d.EnableIpcServer, L"EnableIpcServer");
            AddTextBox(g3, ::MpcWin11::Core::L10n("settings_ipc_pipe_name"), ::MpcWin11::Core::L10n("settings_ipc_pipe_name_desc"), d.IpcPipeName, L"\\\\.\\pipe\\mpc-win11-mpv", L"IpcPipeName");
        }
        else if (tag == L"about")
        {
            auto g1 = AddGroup(::MpcWin11::Core::L10n("settings_grp_storage"));
            TextBlock mode;
            mode.Text(hstring{ m_settingsStore.IsPortable() ? ::MpcWin11::Core::L10n("settings_storage_portable") : ::MpcWin11::Core::L10n("settings_storage_peruser") });
            mode.Style(Application::Current().Resources().Lookup(box_value(L"BodyStrongTextBlockStyle")).try_as<Style>());
            mode.IsTabStop(true);
            Automation::AutomationProperties::SetAutomationId(mode, L"StorageInfo");
            g1.Children().Append(mode);

            TextBlock pathTb;
            {
                std::wstring pathMsg = ::MpcWin11::Core::L10n("settings_json_path");
                if (size_t pos = pathMsg.find(L"{0}"); pos != std::wstring::npos)
                {
                    pathMsg.replace(pos, 3, m_settingsStore.GetSettingsFilePath());
                }
                pathTb.Text(hstring{ pathMsg });
            }
            pathTb.IsTextSelectionEnabled(true);
            pathTb.TextWrapping(TextWrapping::Wrap);
            pathTb.Style(Application::Current().Resources().Lookup(box_value(L"CaptionTextBlockStyle")).try_as<Style>());
            g1.Children().Append(pathTb);

            AddActionRow(g1, ::MpcWin11::Core::L10n("settings_open_config_folder"), ::MpcWin11::Core::L10n("settings_open_config_folder_desc"), ::MpcWin11::Core::L10n("empty_open_folder"), false, L"OpenFolder", [this]()
            {
                ShellExecuteW(nullptr, L"open", m_settingsStore.GetDataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            });

            auto g2 = AddGroup(::MpcWin11::Core::L10n("settings_grp_reset"));
            AddActionRow(g2, ::MpcWin11::Core::L10n("settings_reset_all_title"), ::MpcWin11::Core::L10n("settings_reset_all_desc"), ::MpcWin11::Core::L10n("settings_reset_defaults_btn"), false, L"ResetAll", [this]()
            {
                std::wstring focusId = GetFocusedAutomationId();
                if (focusId.empty()) focusId = L"ResetAll";
                ContentDialog dialog;
                dialog.XamlRoot(SettingsRootGrid().XamlRoot());
                dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("settings_reset_title") }));
                dialog.Content(box_value(hstring{ ::MpcWin11::Core::L10n("settings_reset_message") }));
                dialog.PrimaryButtonText(hstring{ ::MpcWin11::Core::L10n("settings_reset_defaults_btn") });
                dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("cancel") });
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
                        ShowSettingsStatus(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("settings_save_failed") }, hstring{ ::MpcWin11::Core::L10n("settings_save_failed_hint") });
                    }
                    else
                    {
                        ShowSettingsStatus(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("settings_defaults_restored") }, hstring{ ::MpcWin11::Core::L10n("settings_defaults_restored_msg") });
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
            ShowSettingsStatus(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("settings_register_failed") }, hstring{ ::MpcWin11::Core::L10n("settings_register_failed_msg") });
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
        std::wstring registeredMsg = ::MpcWin11::Core::L10n("settings_registered_for");
        if (size_t pos = registeredMsg.find(L"{0}"); pos != std::wstring::npos)
        {
            registeredMsg.replace(pos, 3, exe);
        }
        ShowSettingsStatus(
            ok ? InfoBarSeverity::Success : InfoBarSeverity::Error,
            hstring{ ok ? ::MpcWin11::Core::L10n("settings_registered_ok") : ::MpcWin11::Core::L10n("settings_register_incomplete") },
            hstring{ ok ? registeredMsg : ::MpcWin11::Core::L10n("settings_register_failed_msg2") });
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
