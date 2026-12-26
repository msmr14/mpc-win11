#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif

#include "../../resource.h"
#include "../core/Localization.h"
#include "../core/Logger.h"
#include "../core/AppVersion.h"
#include "../core/Updater.h"
#include "../core/CommandDispatcher.h"
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Windows.Storage.Pickers.h>
#include <winrt/Windows.Storage.h>
#include <ShObjIdl.h>
#include <ShlObj.h>
#include <appmodel.h>
#include <shellapi.h>
#include <cmath>
#include <thread>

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
        ApplyThemeToWindow(m_working.ThemeMode);
        ApplyLocalizationToChrome();
        SectionTitleText().Text(hstring{ ::MpcWin11::Core::L10n("nav_general") });
        RenderPage(L"general");
        PrepareWindowEntrance();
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
                m_hwnd = hwnd;
                WindowId windowId = GetWindowIdFromWindow(hwnd);
                if (auto appWindow = AppWindow::GetFromWindowId(windowId))
                {
                    m_appWindow = appWindow;
                    auto titleBar = appWindow.TitleBar();
                    titleBar.ExtendsContentIntoTitleBar(true);
                    titleBar.ButtonBackgroundColor(Colors::Transparent());
                    titleBar.ButtonInactiveBackgroundColor(Colors::Transparent());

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
                    WindowId targetId = m_ownerHwnd ? GetWindowIdFromWindow(m_ownerHwnd) : windowId;
                    if (auto displayArea = DisplayArea::GetFromWindowId(targetId, DisplayAreaFallback::Nearest))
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

    void SettingsWindow::SetAudioDevices(std::vector<::MpcWin11::Playback::AudioDeviceInfo> const& devices)
    {
        m_audioDevices = devices;
        if (m_activeTag == L"audio")
        {
            RenderPage(m_activeTag);
        }
    }

    void SettingsWindow::SetOwnerWindow(HWND ownerHwnd)
    {
        m_ownerHwnd = ownerHwnd;
        if (!ownerHwnd) return;
        auto windowNative{ try_as<::IWindowNative>() };
        if (!windowNative) return;
        HWND hwnd{ nullptr };
        if (FAILED(windowNative->get_WindowHandle(&hwnd)) || !hwnd) return;
        WindowId windowId = GetWindowIdFromWindow(hwnd);
        WindowId ownerId = GetWindowIdFromWindow(ownerHwnd);
        if (auto appWindow = AppWindow::GetFromWindowId(windowId))
        {
            if (auto displayArea = DisplayArea::GetFromWindowId(ownerId, DisplayAreaFallback::Nearest))
            {
                auto work = displayArea.WorkArea();
                auto curSize = appWindow.Size();
                int32_t physW = curSize.Width;
                int32_t physH = curSize.Height;
                if (physW > work.Width - 40) physW = work.Width - 40;
                if (physH > work.Height - 40) physH = work.Height - 40;
                appWindow.MoveAndResize({
                    work.X + (work.Width - physW) / 2,
                    work.Y + (work.Height - physH) / 2,
                    physW,
                    physH
                });
            }
        }
    }

    void SettingsWindow::ApplyLocalizationToChrome()
    {
        using ::MpcWin11::Core::L10n;
        SettingsTitleBar().Title(hstring{ L10n("options") });
        SettingsSearchBox().PlaceholderText(hstring{ L10n("set_search_placeholder") });
        OkButton().Content(box_value(hstring{ L10n("ok") }));
        CancelButton().Content(box_value(hstring{ L10n("cancel") }));
        ApplyButton().Content(box_value(hstring{ L10n("apply") }));

        auto topItems = SettingsNavView().MenuItems();
        for (uint32_t i = 0; i < topItems.Size(); ++i)
        {
            if (auto item = topItems.GetAt(i).try_as<NavigationViewItem>())
            {
                auto tag = item.Tag().try_as<hstring>();
                if (!tag) continue;
                std::wstring t{ tag->c_str() };
                const char* key = "nav_general";
                if (t == L"appearance") key = "nav_appearance";
                else if (t == L"playback") key = "nav_playback";
                else if (t == L"video") key = "nav_video";
                else if (t == L"audio") key = "nav_audio";
                else if (t == L"subtitles") key = "nav_subtitles";
                else if (t == L"ai") key = "nav_ai";
                else if (t == L"input") key = "nav_input";
                else if (t == L"advanced") key = "nav_advanced";
                item.Content(box_value(hstring{ L10n(key) }));
                if (t == m_activeTag)
                {
                    SectionTitleText().Text(hstring{ L10n(key) });
                }
            }
        }
    }

    void SettingsWindow::NavigateToPage(std::wstring const& tag)
    {
        auto topItems = SettingsNavView().MenuItems();
        for (uint32_t i = 0; i < topItems.Size(); ++i)
        {
            if (auto item = topItems.GetAt(i).try_as<NavigationViewItem>())
            {
                if (auto t = item.Tag().try_as<hstring>(); t && std::wstring{ t->c_str() } == tag)
                {
                    SettingsNavView().SelectedItem(item);
                    if (auto label = item.Content().try_as<hstring>())
                    {
                        SectionTitleText().Text(*label);
                    }
                    RenderPage(tag);
                    return;
                }
            }
        }
    }

    namespace
    {
        struct SearchEntry
        {
            const wchar_t* Tag;
            const wchar_t* Keywords;
            const char* LabelKey;
        };

        static const SearchEntry kSearchEntries[] = {
            { L"general",    L"single instance sleep priority minimized always on top history resume window size auto fit panscan open with format association video audio playlist subtitle default apps smtc taskbar update libmpv одиночный сон приоритет поверх история размер окна автоподгонка форматы ассоциации обновления", "nav_general" },
            { L"appearance", L"language theme dark light mica acrylic backdrop seekbar preview remaining hours autohide delay menu bar playlist title bar controls buttons toolbar dock margin язык тема темная светлая акрил мика автоскрытие меню панель заголовок кнопки", "nav_appearance" },
            { L"playback",   L"autoplay keep open after playback next folder close exit sleep shutdown repeat speed step rate fullscreen monitor refresh rate hz exit title bar fast seek keyframe screenshot png jpg webp template capture автозапуск повтор скорость полный экран монитор герцовка перемотка скриншот шаблон", "nav_playback" },
            { L"video",      L"backend mpv renderer gpu-next hardware decode d3d11va deinterlace stretch crop vsr nvidia rtx hdr passthrough target peak nits scaler lanczos spline deband dither tone mapping glsl shader brightness contrast saturation gamma color декодер вср шейдер яркость контраст гамма хдр нит", "nav_video" },
            { L"audio",      L"audio device output wasapi language speaker stereo 5.1 7.1 exclusive passthrough bitstream spdif hdmi ac3 eac3 dts truehd volume step max boost delay pitch normalize звук устройство выход каналы проброс громкость задержка нормализация", "nav_audio" },
            { L"subtitles",  L"subtitle autoload fuzzy exact visible delay search path font size bold border shadow position scale ass override timing color opaque box codepage cp1251 windows-1251 encoding dual secondary субтитры шрифт размер тень обводка задержка позиция цвет подложка кодировка двойные", "nav_subtitles" },
            { L"ai",         L"ai parakeet whisper translate chapters transcript cuda vulkan cpu auto skip intro sponsor outro recap cache folder setup models ии субтитры перевод главы автопропуск заставка реклама концовка повтор", "nav_ai" },
            { L"input",      L"mouse click double middle x1 x2 back forward wheel ctrl shift shortcut key keyboard remap record горячие клавиши мышь колесико клик переназначение управление", "nav_input" },
            { L"advanced",   L"sync interpolation icc shader cache demuxer buffer readahead custom filter vf af ipc pipe yt-dlp youtube cookies proxy network storage portable logs export import reset defaults синхронизация интерполяция кеш буфер фильтр прокси логи экспорт импорт сброс", "nav_advanced" },
        };

        static std::wstring ToLowerCopy(std::wstring s)
        {
            for (auto& ch : s) ch = static_cast<wchar_t>(towlower(ch));
            return s;
        }

        static std::wstring ResolveTagFromQuery(std::wstring const& rawQuery)
        {
            std::wstring q = ToLowerCopy(rawQuery);
            if (q.empty()) return {};
            for (auto const& e : kSearchEntries)
            {
                std::wstring title = ToLowerCopy(::MpcWin11::Core::L10n(e.LabelKey));
                if (title == q || title.find(q) != std::wstring::npos) return e.Tag;
            }
            for (auto const& e : kSearchEntries)
            {
                std::wstring kw = ToLowerCopy(e.Keywords);
                if (kw.find(q) != std::wstring::npos) return e.Tag;
            }
            return {};
        }
    }

    void SettingsWindow::SettingsSearchBox_TextChanged(AutoSuggestBox const& sender, AutoSuggestBoxTextChangedEventArgs const& args)
    {
        if (args.Reason() != AutoSuggestionBoxTextChangeReason::UserInput) return;
        std::wstring q = ToLowerCopy(sender.Text().c_str());
        std::vector<IInspectable> hits;
        for (auto const& e : kSearchEntries)
        {
            std::wstring label = ::MpcWin11::Core::L10n(e.LabelKey);
            if (q.empty() || ToLowerCopy(label).find(q) != std::wstring::npos || ToLowerCopy(e.Keywords).find(q) != std::wstring::npos)
            {
                hits.push_back(box_value(hstring{ label }));
            }
        }
        sender.ItemsSource(single_threaded_vector<IInspectable>(std::move(hits)));
    }

    void SettingsWindow::SettingsSearchBox_SuggestionChosen(AutoSuggestBox const&, AutoSuggestBoxSuggestionChosenEventArgs const& args)
    {
        if (auto label = args.SelectedItem().try_as<hstring>())
        {
            std::wstring tag = ResolveTagFromQuery(std::wstring{ label->c_str() });
            if (!tag.empty()) NavigateToPage(tag);
        }
    }

    void SettingsWindow::SettingsSearchBox_QuerySubmitted(AutoSuggestBox const&, AutoSuggestBoxQuerySubmittedEventArgs const& args)
    {
        std::wstring q{ args.QueryText().c_str() };
        std::wstring tag = ResolveTagFromQuery(q);
        if (!tag.empty()) NavigateToPage(tag);
    }

    void SettingsWindow::ApplyThemeToWindow(int32_t themeMode)
    {
        if (themeMode == 1) SettingsRootGrid().RequestedTheme(ElementTheme::Dark);
        else if (themeMode == 2) SettingsRootGrid().RequestedTheme(ElementTheme::Light);
        else SettingsRootGrid().RequestedTheme(ElementTheme::Default);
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

    static Style TryGetStyle(wchar_t const* key)
    {
        if (auto obj = Application::Current().Resources().TryLookup(box_value(key)))
        {
            return obj.try_as<Style>();
        }
        return nullptr;
    }

    static Media::Brush TryGetBrush(wchar_t const* key)
    {
        if (auto obj = Application::Current().Resources().TryLookup(box_value(key)))
        {
            return obj.try_as<Media::Brush>();
        }
        return nullptr;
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
        if (auto st = TryGetStyle(L"BodyTextBlockStyle")) tbTitle.Style(st);
        tbTitle.TextWrapping(TextWrapping::Wrap);
        labels.Children().Append(tbTitle);

        if (!subtitle.empty())
        {
            TextBlock tbSub;
            tbSub.Text(hstring{ subtitle });
            if (auto st = TryGetStyle(L"CaptionTextBlockStyle")) tbSub.Style(st);
            if (auto br = TryGetBrush(L"TextFillColorSecondaryBrush")) tbSub.Foreground(br);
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
            if (auto st = TryGetStyle(L"AccentButtonStyle")) btn.Style(st);
        }
        btn.Click([onClick](IInspectable const&, RoutedEventArgs const&)
        {
            if (onClick) onClick();
        });
        parent.Children().Append(MakeSettingRow(title, subtitle, btn));
    }

    // ---- 9 Clean Flat Top-Level Options Pages (Zero Duplication, Zero DirectShow Legacy Clutter) ----

    void SettingsWindow::RenderPage(std::wstring const& tag)
    {
        m_activeTag = tag;
        using ::MpcWin11::Core::L10n;
        PageContentHost().Children().Clear();

        if (tag == L"general")
        {
            auto g1 = AddGroup(L10n("grp_open_process"));
            AddToggle(g1, L10n("set_single_instance"), L10n("set_single_instance_desc"), m_working.SingleInstance);
            AddToggle(g1, L10n("set_prevent_sleep"), L10n("set_prevent_sleep_desc"), m_working.PreventDisplaySleep);
            AddToggle(g1, L10n("set_high_priority"), L10n("set_high_priority_desc"), m_working.HighProcessPriority);
            AddToggle(g1, L10n("set_pause_minimized"), L10n("set_pause_minimized_desc"), m_working.PauseWhenMinimized);
            AddToggle(g1, L10n("set_always_on_top"), L10n("set_always_on_top_desc"), m_working.AlwaysOnTop);

            auto g2 = AddGroup(L10n("grp_history"));
            AddToggle(g2, L10n("set_remember_position"), L10n("set_remember_position_desc"), m_working.RememberPosition);
            AddToggle(g2, L10n("set_remember_window_size"), L10n("set_remember_window_size_desc"), m_working.RememberWindowSize);
            AddToggle(g2, L10n("set_auto_fit_window"), L10n("set_auto_fit_window_desc"), m_working.AutoFitWindowToVideo);
            AddToggle(g2, L10n("set_remember_panscan"), L10n("set_remember_panscan_desc"), m_working.RememberPanScanZoom);
            AddActionRow(g2, L10n("set_clear_history_title"), L10n("set_clear_history_desc"), L10n("set_clear_history_btn"), false, [this]()
            {
                m_pendingClearPositions = true;
                ShowSettingsStatus(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("set_status_clear_pending_title") }, hstring{ ::MpcWin11::Core::L10n("set_status_clear_pending_msg") });
            });

            auto gWin = AddGroup(L10n("grp_win_integration"));
            AddToggle(gWin, L10n("set_enable_smtc"), L10n("set_enable_smtc_desc"), m_working.EnableSmtc);
            AddToggle(gWin, L10n("set_taskbar_progress"), L10n("set_taskbar_progress_desc"), m_working.EnableTaskbarProgress);

            auto gAssoc = AddGroup(L10n("grp_file_assoc"));
            AddToggle(gAssoc, L10n("set_assoc_video"), L10n("set_assoc_video_desc"), m_working.AssocVideo);
            AddToggle(gAssoc, L10n("set_assoc_audio"), L10n("set_assoc_audio_desc"), m_working.AssocAudio);
            AddToggle(gAssoc, L10n("set_assoc_playlists"), L10n("set_assoc_playlists_desc"), m_working.AssocPlaylists);
            AddToggle(gAssoc, L10n("set_assoc_subtitles"), L10n("set_assoc_subtitles_desc"), m_working.AssocSubtitles);
            AddActionRow(gAssoc,
                L10n("set_register_openwith_title"),
                L10n("set_register_openwith_desc"),
                L10n("set_register_openwith_btn"), true, [this]() { RegisterOpenWithAction(); });
            AddActionRow(gAssoc,
                L10n("set_default_apps_title"),
                L10n("set_default_apps_desc"),
                L10n("set_default_apps_btn"), false, []()
                {
                    ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
                });

            auto gUpd = AddGroup(L10n("grp_updates"));
            AddToggle(gUpd, L10n("set_upd_auto_check"), L10n("set_upd_auto_check_desc"), m_working.AutoCheckUpdates);
            AddToggle(gUpd, L10n("set_upd_auto_libmpv"), L10n("set_upd_auto_libmpv_desc"), m_working.AutoUpdateLibMpv);
            AddActionRow(gUpd, L10n("set_upd_check_title"), L10n("set_upd_check_desc"), L10n("set_upd_check_btn"), false, [this]()
            {
                ShowSettingsStatus(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("set_upd_check_title") }, hstring{ ::MpcWin11::Core::L10n("set_upd_checking") });
                auto dispatcher = DispatcherQueue();
                auto weak = get_weak();
                std::wstring mpvTag = m_working.InstalledLibMpvTag;
                std::wstring hcTag = m_working.TrackedMpcHcTag;
                std::thread([weak, dispatcher, mpvTag, hcTag]()
                {
                    auto res = ::MpcWin11::Core::Updater::CheckAllUpdates(mpvTag, hcTag);
                    if (!dispatcher) return;
                    dispatcher.TryEnqueue([weak, res = std::move(res)]()
                    {
                        auto strong = weak.get();
                        if (!strong) return;
                        std::wstring msg =
                            L"mpc-win11: " + std::wstring(::MpcWin11::Core::kAppVersion) +
                            (res.App.Valid ? (L" -> " + res.App.Tag + (res.App.UpdateAvailable ? L" (NEW)" : L"")) : L" (?)") +
                            L" | libmpv: " + (res.LibMpv.Valid ? (res.LibMpv.Tag + (res.LibMpv.UpdateAvailable ? L" (NEW)" : L"")) : L"?") +
                            L" | clsid2/mpc-hc: " + (res.MpcHc.Valid ? (res.MpcHc.Tag + (res.MpcHc.UpdateAvailable ? L" (NEW)" : L"")) : L"?");
                        bool anyNew = res.App.UpdateAvailable || res.LibMpv.UpdateAvailable || res.MpcHc.UpdateAvailable;
                        if (res.MpcHc.Valid) strong->m_working.TrackedMpcHcTag = res.MpcHc.Tag;
                        strong->ShowSettingsStatus(anyNew ? InfoBarSeverity::Informational : InfoBarSeverity::Success,
                            hstring{ ::MpcWin11::Core::L10n(anyNew ? "set_upd_available_title" : "set_upd_up_to_date") },
                            hstring{ msg });
                    });
                }).detach();
            });
        }
        else if (tag == L"appearance")
        {
            auto g1 = AddGroup(L10n("grp_lang_theme"));
            AddComboValue(g1, ::MpcWin11::Core::L10n("language"), ::MpcWin11::Core::L10n("language_desc"), m_working.UiLanguage,
                {
                    { L10n("set_ui_lang_auto"), L"auto" },
                    { L"Русский (Russian)", L"ru" },
                    { L"English", L"en" },
                    { L"Українська (Ukrainian)", L"uk" },
                    { L"Deutsch (German)", L"de" },
                    { L"Français (French)", L"fr" },
                    { L"Español (Spanish)", L"es" },
                    { L"中文 (Chinese)", L"zh" },
                    { L"日本語 (Japanese)", L"ja" }
                });
            AddComboIndex(g1, L10n("set_theme"), L10n("set_theme_desc"), m_working.ThemeMode,
                { L10n("set_opt_theme_system"), L10n("set_opt_theme_dark"), L10n("set_opt_theme_light") }, [this](int32_t m) { ApplyThemeToWindow(m); });
            AddComboIndex(g1, L10n("set_backdrop"), L10n("set_backdrop_desc"), m_working.BackdropMode,
                { L10n("set_opt_mica_alt"), L10n("set_opt_mica_base"), L10n("set_opt_acrylic") });
            AddComboIndex(g1, L10n("set_title_bar_display"), L10n("set_title_bar_display_desc"), m_working.TitleBarDisplayMode,
                { L10n("set_opt_title_filename"), L10n("set_opt_title_fullpath"), L10n("set_opt_title_appname") });
            AddToggle(g1, L10n("set_show_menu_bar"), L10n("set_show_menu_bar_desc"), m_working.ShowLegacyMenuBar);
            AddToggle(g1, L10n("set_show_playlist_panel"), L10n("set_show_playlist_panel_desc"), m_working.ShowPlaylistPanel);

            auto g2 = AddGroup(L10n("grp_seekbar_time"));
            AddToggle(g2, L10n("set_seek_hover"), L10n("set_seek_hover_desc"), m_working.ShowSeekHoverPreview);
            AddToggle(g2, L10n("set_time_remaining"), L10n("set_time_remaining_desc"), m_working.TimeShowRemaining);
            AddToggle(g2, L10n("set_time_always_hours"), L10n("set_time_always_hours_desc"), m_working.TimeAlwaysShowHours);

            auto gHide = AddGroup(L10n("grp_autohide"));
            AddToggle(gHide, L10n("set_autohide"), L10n("set_autohide_desc"), m_working.AutoHideControls);
            AddIntBox(gHide, L10n("set_autohide_delay"), L10n("set_autohide_delay_desc"), m_working.AutoHideDelaySeconds, 1, 30, 1);

            auto gBar = AddGroup(L10n("grp_transport_buttons"));
            AddToggle(gBar, L10n("set_show_controls"), L10n("set_show_controls_desc"), m_working.ShowControls);
            AddToggle(gBar, L10n("set_show_seekbar"), L10n("set_show_seekbar_desc"), m_working.ShowSeekBar);
            AddToggle(gBar, L10n("set_show_tracks_btn"), L10n("set_show_tracks_btn_desc"), m_working.ShowTracksButton);
            AddToggle(gBar, L10n("set_show_speed_btn"), L10n("set_show_speed_btn_desc"), m_working.ShowSpeedButton);
            AddToggle(gBar, L10n("set_show_volume"), L10n("set_show_volume_desc"), m_working.ShowVolumeSlider);
            AddToggle(gBar, L10n("set_show_playlist_btn"), L10n("set_show_playlist_btn_desc"), m_working.ShowPlaylistButton);
            AddToggle(gBar, L10n("set_show_fullscreen_btn"), L10n("set_show_fullscreen_btn_desc"), m_working.ShowFullscreenButton);

            auto gLayout = AddGroup(L10n("grp_dock_layout_adv"), false);
            AddToggle(gLayout, L10n("set_dock_fullwidth"), L10n("set_dock_fullwidth_desc"), m_working.DockFullWidth);
            AddIntBox(gLayout, L10n("set_dock_side_margins"), L10n("set_dock_side_margins_desc"), m_working.DockHorizontalMargin, 0, 80, 2);
            AddIntBox(gLayout, L10n("set_dock_bottom_margin"), L10n("set_dock_bottom_margin_desc"), m_working.DockBottomMargin, 0, 48, 2);
        }
        else if (tag == L"playback")
        {
            auto g1 = AddGroup(L10n("grp_playback_repeat"));
            AddToggle(g1, L10n("set_autoplay"), L10n("set_autoplay_desc"), m_working.AutoPlayOnOpen);
            AddToggle(g1, L10n("set_keep_open_end"), L10n("set_keep_open_end_desc"), m_working.KeepOpenAtEnd);
            AddComboIndex(g1, L10n("set_after_playback"), L10n("set_after_playback_desc"), m_working.AfterPlaybackAction,
                { L10n("set_opt_after_none"), L10n("set_opt_after_next_folder"), L10n("set_opt_after_close"), L10n("set_opt_after_exit"), L10n("set_opt_after_sleep"), L10n("set_opt_after_shutdown") });
            AddComboIndex(g1, L10n("set_repeat_mode"), L10n("set_repeat_mode_desc"), m_working.RepeatModeIndex,
                { L10n("set_opt_off"), L10n("set_opt_repeat_one"), L10n("set_opt_repeat_all") });
            AddDoubleBox(g1, L10n("set_default_speed"), L10n("set_default_speed_desc"), m_working.DefaultPlaybackRate, 0.25, 4.0, 0.25);
            AddDoubleBox(g1, L10n("set_speed_step"), L10n("set_speed_step_desc"), m_working.SpeedStep, 0.05, 1.0, 0.05);

            auto gFs = AddGroup(L10n("grp_fullscreen"));
            AddToggle(gFs, L10n("set_launch_fullscreen"), L10n("set_launch_fullscreen_desc"), m_working.LaunchInFullscreen);
            AddToggle(gFs, L10n("set_exit_fs_end"), L10n("set_exit_fs_end_desc"), m_working.ExitFullscreenAtEnd);
            AddToggle(gFs, L10n("set_hide_title_fullscreen"), L10n("set_hide_title_fullscreen_desc"), m_working.HideTitleBarInFullscreen);
            AddToggle(gFs, L10n("set_fs_match_hz"), L10n("set_fs_match_hz_desc"), m_working.MatchRefreshRateInFullscreen);
            {
                struct MonCtx { std::vector<std::wstring> Labels; };
                MonCtx monCtx;
                EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hMon, HDC, LPRECT, LPARAM lp) -> BOOL {
                    auto* c = reinterpret_cast<MonCtx*>(lp);
                    MONITORINFOEXW mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(hMon, &mi))
                    {
                        DEVMODEW dm{};
                        dm.dmSize = sizeof(dm);
                        std::wstring label = L"#" + std::to_wstring(c->Labels.size() + 1);
                        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm))
                        {
                            label += L" (" + std::to_wstring(dm.dmPelsWidth) + L"x" + std::to_wstring(dm.dmPelsHeight) + L" @ " + std::to_wstring(dm.dmDisplayFrequency) + L"Hz)";
                        }
                        if (mi.dwFlags & MONITORINFOF_PRIMARY) label += L" *";
                        c->Labels.push_back(std::move(label));
                    }
                    return TRUE;
                }, reinterpret_cast<LPARAM>(&monCtx));
                ComboBox cbMon;
                cbMon.Width(220);
                cbMon.VerticalAlignment(VerticalAlignment::Center);
                auto addMonItem = [&](std::wstring const& text, int32_t idx) {
                    ComboBoxItem it;
                    it.Content(box_value(hstring{ text }));
                    it.Tag(box_value(idx));
                    cbMon.Items().Append(it);
                };
                addMonItem(L10n("set_opt_monitor_current"), -1);
                for (size_t i = 0; i < monCtx.Labels.size(); ++i) addMonItem(monCtx.Labels[i], static_cast<int32_t>(i));
                int32_t selIdx = (m_working.FullscreenMonitorIndex >= 0 && m_working.FullscreenMonitorIndex < static_cast<int32_t>(monCtx.Labels.size()))
                    ? m_working.FullscreenMonitorIndex + 1 : 0;
                cbMon.SelectedIndex(selIdx);
                int32_t* ptrMon = &m_working.FullscreenMonitorIndex;
                cbMon.SelectionChanged([ptrMon](IInspectable const& s, SelectionChangedEventArgs const&) {
                    if (auto it = s.as<ComboBox>().SelectedItem().try_as<ComboBoxItem>()) {
                        if (auto v = it.Tag().try_as<int32_t>()) *ptrMon = *v;
                    }
                });
                gFs.Children().Append(MakeSettingRow(L10n("set_fs_monitor"), L10n("set_fs_monitor_desc"), cbMon));
            }

            auto gSeek = AddGroup(L10n("grp_seek"));
            AddToggle(gSeek, L10n("set_fast_seek"), L10n("set_fast_seek_desc"), m_working.FastSeekKeyframes);
            AddIntBox(gSeek, L10n("set_seek_small"), L10n("set_seek_small_desc"), m_working.SeekStepSmallSeconds, 1, 30, 1);
            AddIntBox(gSeek, L10n("set_seek_medium"), L10n("set_seek_medium_desc"), m_working.SeekStepSeconds, 1, 120, 1);
            AddIntBox(gSeek, L10n("set_seek_large"), L10n("set_seek_large_desc"), m_working.SeekStepLargeSeconds, 5, 300, 5);

            auto gCap = AddGroup(L10n("grp_capture"));
            AddComboValue(gCap, L10n("set_screenshot_format"), L10n("set_screenshot_format_desc"), m_working.ScreenshotFormat,
                { { L10n("set_opt_png"), L"png" }, { L"JPEG", L"jpg" }, { L"WebP", L"webp" } });
            AddIntBox(gCap, L10n("set_screenshot_quality"), L10n("set_screenshot_quality_desc"), m_working.ScreenshotQuality, 1, 100, 5);
            AddToggle(gCap, L10n("set_screenshot_subs"), L10n("set_screenshot_subs_desc"), m_working.ScreenshotIncludeSubs);
            AddTextBox(gCap, L10n("set_screenshot_template"), L10n("set_screenshot_template_desc"), m_working.ScreenshotTemplate, L"MPC-HC_%Y%m%d_%H%M%S");
            AddTextBox(gCap, L10n("set_screenshot_dir"), L10n("set_screenshot_dir_desc"), m_working.ScreenshotDirectory, L10n("set_placeholder_pictures"));
        }
        else if (tag == L"video")
        {
            auto g1 = AddGroup(L10n("grp_renderer"));
            AddComboValue(g1, L10n("set_backend"), L10n("set_backend_desc"), m_working.PreferredBackend,
                { { L10n("set_opt_backend_mpv"), L"mpv" }, { L10n("set_opt_backend_mf"), L"mf" } });
            AddComboValue(g1, L10n("set_video_renderer"), L10n("set_video_renderer_desc"), m_working.VideoRenderer,
                { { L"gpu-next (libplacebo)", L"gpu-next" }, { L"gpu (legacy)", L"gpu" } });
            AddComboValue(g1, L10n("set_hw_decoding"), L10n("set_hw_decoding_desc"), m_working.HardwareDecoding,
                { { L10n("set_opt_d3d11va"), L"d3d11va" }, { L10n("set_opt_auto_safe"), L"auto-safe" }, { L10n("set_opt_software_disabled"), L"no" } });
            AddComboValue(g1, L10n("set_deinterlace"), L10n("set_deinterlace_desc"), m_working.DeinterlaceMode,
                { { L10n("set_opt_auto"), L"auto" }, { L10n("set_opt_off"), L"no" }, { L10n("set_opt_force_on"), L"yes" } });
            AddComboIndex(g1, L10n("set_stretch_mode"), L10n("set_stretch_mode_desc"), m_working.StretchMode,
                { L10n("set_opt_fit"), L10n("set_opt_crop"), L10n("set_opt_stretch") });

            auto g2 = AddGroup(L10n("grp_rtx"));
            AddToggle(g2, L10n("set_enable_vsr"), L10n("set_enable_vsr_desc"), m_working.EnableNvidiaVsr);
            AddComboIndex(g2, L10n("set_vsr_scale"), L10n("set_vsr_scale_desc"), m_working.NvidiaVsrScaleMode,
                { L10n("set_opt_vsr_auto"), L"1.5x", L"2.0x" });
            AddToggle(g2, L10n("set_enable_hdr"), L10n("set_enable_hdr_desc"), m_working.EnableNvidiaTrueHdr);

            auto g3 = AddGroup(L10n("grp_scaling_deband"));
            AddComboValue(g3, L10n("set_luma_scaler"), L10n("set_luma_scaler_desc"), m_working.VideoScaler,
                { { L10n("set_opt_spline36"), L"spline36" }, { L10n("set_opt_lanczos"), L"lanczos" }, { L10n("set_opt_ewa"), L"ewa_lanczos" }, { L10n("set_opt_bilinear"), L"bilinear" } });
            AddToggle(g3, L10n("set_deband"), L10n("set_deband_desc"), m_working.EnableDeband);
            AddComboValue(g3, L10n("set_dither_depth"), L10n("set_dither_depth_desc"), m_working.DitherDepth,
                { { L10n("set_opt_auto"), L"auto" }, { L10n("set_opt_8bit"), L"8" }, { L10n("set_opt_10bit"), L"10" }, { L10n("set_opt_disabled"), L"no" } });
            AddComboValue(g3, L10n("set_tone_mapping"), L10n("set_tone_mapping_desc"), m_working.ToneMapping,
                { { L10n("set_opt_auto"), L"auto" }, { L"BT.2446a", L"bt.2446a" }, { L"Spline", L"spline" }, { L"Reinhard", L"reinhard" }, { L"Hable", L"hable" } });
            AddToggle(g3, L10n("set_hdr_passthrough"), L10n("set_hdr_passthrough_desc"), m_working.HdrPassthrough);
            AddIntBox(g3, L10n("set_target_peak"), L10n("set_target_peak_desc"), m_working.TargetPeakNits, 0, 2000, 50);

            auto gSh = AddGroup(L10n("grp_shaders"));
            AddToggle(gSh, L10n("set_enable_glsl"), L10n("set_enable_glsl_desc"), m_working.EnableGlslShaders);
            AddTextBox(gSh, L10n("set_glsl_paths"), L10n("set_glsl_paths_desc"), m_working.ActiveShaderPreset, L"C:\\shaders\\FSRCNNX.glsl");

            auto gColor = AddGroup(L10n("grp_color_defaults"), false);
            AddIntBox(gColor, L10n("set_brightness"), L10n("set_color_range_desc"), m_working.ColorBrightness, -100, 100, 5);
            AddIntBox(gColor, L10n("set_contrast"), L10n("set_color_range_desc"), m_working.ColorContrast, -100, 100, 5);
            AddIntBox(gColor, L10n("set_saturation"), L10n("set_color_range_desc"), m_working.ColorSaturation, -100, 100, 5);
            AddIntBox(gColor, L10n("set_gamma"), L10n("set_color_range_desc"), m_working.ColorGamma, -100, 100, 5);
            AddActionRow(gColor, L10n("set_reset_color_title"), L10n("set_reset_color_desc"), L10n("set_reset_color_btn"), false, [this]()
            {
                m_working.ColorBrightness = 0;
                m_working.ColorContrast = 0;
                m_working.ColorSaturation = 0;
                m_working.ColorGamma = 0;
                RenderPage(m_activeTag);
            });
        }
        else if (tag == L"audio")
        {
            auto g = AddGroup(L10n("grp_audio_switcher"));
            {
                std::vector<std::pair<std::wstring, std::wstring>> devOpts;
                devOpts.emplace_back(L10n("set_opt_audio_default"), L"");
                bool foundCur = m_working.AudioOutputDevice.empty();
                for (auto const& d : m_audioDevices)
                {
                    if (d.Name == L"auto") continue;
                    devOpts.emplace_back(d.Description.empty() ? d.Name : d.Description, d.Name);
                    if (d.Name == m_working.AudioOutputDevice) foundCur = true;
                }
                if (!foundCur) devOpts.emplace_back(m_working.AudioOutputDevice, m_working.AudioOutputDevice);
                AddComboValue(g, L10n("set_audio_device"), L10n("set_audio_device_desc"), m_working.AudioOutputDevice, devOpts);
            }
            AddTextBox(g, L10n("set_pref_audio_lang"), L10n("set_pref_lang_desc"), m_working.PreferredAudioLang, L"rus,ru,eng,en");
            AddComboValue(g, L10n("set_speaker_layout"), L10n("set_speaker_layout_desc"), m_working.AudioChannels,
                { { L10n("set_opt_auto_safe"), L"auto-safe" }, { L10n("set_opt_stereo"), L"stereo" }, { L10n("set_opt_surround51"), L"5.1" }, { L10n("set_opt_surround71"), L"7.1" } });
            AddToggle(g, L10n("set_wasapi_exclusive"), L10n("set_wasapi_exclusive_desc"), m_working.AudioExclusive);
            AddToggle(g, L10n("set_pitch_correction"), L10n("set_pitch_correction_desc"), m_working.AudioPitchCorrection);
            AddToggle(g, L10n("set_audio_normalize"), L10n("set_audio_normalize_desc"), m_working.AudioNormalize);
            AddIntBox(g, L10n("set_volume_step"), L10n("set_volume_step_desc"), m_working.VolumeStep, 1, 25, 1);
            AddIntBox(g, L10n("set_max_volume"), L10n("set_max_volume_desc"), m_working.MaxVolumePercent, 100, 200, 10);
            AddIntBox(g, L10n("set_audio_delay"), L10n("set_audio_delay_desc"), m_working.AudioDelayMs, -60000, 60000, 50);

            auto gPt = AddGroup(L10n("grp_audio_passthrough"), false);
            AddToggle(gPt, L10n("set_pt_ac3"), L10n("set_pt_desc"), m_working.AudioPassthroughAc3);
            AddToggle(gPt, L10n("set_pt_eac3"), L10n("set_pt_desc"), m_working.AudioPassthroughEac3);
            AddToggle(gPt, L10n("set_pt_dts"), L10n("set_pt_desc"), m_working.AudioPassthroughDts);
            AddToggle(gPt, L10n("set_pt_dtshd"), L10n("set_pt_desc"), m_working.AudioPassthroughDtsHd);
            AddToggle(gPt, L10n("set_pt_truehd"), L10n("set_pt_desc"), m_working.AudioPassthroughTrueHd);
        }
        else if (tag == L"subtitles")
        {
            auto g = AddGroup(L10n("grp_sub_loading"));
            AddToggle(g, L10n("set_sub_autoload"), L10n("set_sub_autoload_desc"), m_working.AutoLoadSubtitles);
            AddComboValue(g, L10n("set_sub_autoload_mode"), L10n("set_sub_autoload_mode_desc"), m_working.SubAutoMode,
                { { L10n("set_opt_fuzzy"), L"fuzzy" }, { L10n("set_opt_exact"), L"exact" }, { L10n("set_opt_all_folder"), L"all" }, { L10n("set_opt_disabled"), L"no" } });
            AddToggle(g, L10n("set_sub_visible_default"), L10n("set_sub_visible_default_desc"), m_working.SubVisibleByDefault);
            AddTextBox(g, L10n("set_pref_sub_lang"), L10n("set_pref_lang_desc"), m_working.PreferredSubLang, L"rus,ru,eng,en");
            AddIntBox(g, L10n("set_subtitle_delay"), L10n("set_subtitle_delay_desc"), m_working.SubtitleDelayMs, -60000, 60000, 100);
            AddTextBox(g, L10n("set_sub_search_paths"), L10n("set_sub_search_paths_desc"), m_working.SubSearchPaths, L".;subtitles;subs");
            AddComboValue(g, L10n("set_sub_codepage"), L10n("set_sub_codepage_desc"), m_working.SubCodepage,
                {
                    { L10n("set_opt_auto"), L"auto" },
                    { L"UTF-8", L"utf-8" },
                    { L"Windows-1251 (Cyrillic)", L"cp1251" },
                    { L"Windows-1252 (Western)", L"cp1252" },
                    { L"Windows-1250 (Central EU)", L"cp1250" },
                    { L"Windows-1254 (Turkish)", L"cp1254" },
                    { L"Shift-JIS (Japanese)", L"shift_jis" },
                    { L"GBK (Chinese)", L"gbk" },
                    { L"EUC-KR (Korean)", L"euc-kr" }
                });
            AddToggle(g, L10n("set_dual_subs"), L10n("set_dual_subs_desc"), m_working.DualSubtitlesEnabled);
            AddTextBox(g, L10n("set_secondary_sub_lang"), L10n("set_secondary_sub_lang_desc"), m_working.SecondarySubLang, L"eng,en");
            AddToggle(g, L10n("set_sub_fix_timing"), L10n("set_sub_fix_timing_desc"), m_working.SubFixTiming);

            auto gStyle = AddGroup(L10n("grp_sub_typography"));
            AddTextBox(gStyle, L10n("set_sub_font_family"), L10n("set_sub_font_family_desc"), m_working.SubFontFamily, L"Segoe UI");
            AddIntBox(gStyle, L10n("set_sub_font_size"), L10n("set_sub_font_size_desc"), m_working.SubFontSize, 16, 120, 2);
            AddComboValue(gStyle, L10n("set_sub_color"), L10n("set_sub_color_desc"), m_working.SubColor,
                {
                    { L10n("set_opt_color_white"), L"#FFFFFFFF" },
                    { L10n("set_opt_color_yellow"), L"#FFFFE066" },
                    { L10n("set_opt_color_amber"), L"#FFFFB347" },
                    { L10n("set_opt_color_cyan"), L"#FF80E5FF" },
                    { L10n("set_opt_color_green"), L"#FF90EE90" }
                });
            AddToggle(gStyle, L10n("set_sub_opaque_box"), L10n("set_sub_opaque_box_desc"), m_working.SubOpaqueBox);
            AddComboValue(gStyle, L10n("set_sub_back_color"), L10n("set_sub_back_color_desc"), m_working.SubBackColor,
                {
                    { L10n("set_opt_bg_semi_black"), L"#80000000" },
                    { L10n("set_opt_bg_solid_black"), L"#FF000000" },
                    { L10n("set_opt_bg_dark_gray"), L"#BF202020" },
                    { L10n("set_opt_bg_light_veil"), L"#40000000" }
                });
            AddToggle(gStyle, L10n("set_sub_bold"), L10n("set_sub_bold_desc"), m_working.SubBold);
            AddIntBox(gStyle, L10n("set_sub_border"), L10n("set_sub_border_desc"), m_working.SubBorderSize, 0, 10, 1);
            AddIntBox(gStyle, L10n("set_sub_shadow"), L10n("set_sub_shadow_desc"), m_working.SubShadowOffset, 0, 10, 1);
            AddIntBox(gStyle, L10n("set_sub_vertical_pos"), L10n("set_sub_vertical_pos_desc"), m_working.SubVerticalPos, 0, 100, 1);
            AddToggle(gStyle, L10n("set_sub_scale_window"), L10n("set_sub_scale_window_desc"), m_working.SubScaleByWindow);
            AddDoubleBox(gStyle, L10n("set_sub_scale_factor"), L10n("set_sub_scale_factor_desc"), m_working.SubScaleFactor, 0.25, 3.0, 0.1);
            AddComboValue(gStyle, L10n("set_sub_ass_override"), L10n("set_sub_ass_override_desc"), m_working.SubAssOverride,
                { { L10n("set_opt_ass_no"), L"no" }, { L10n("set_opt_ass_yes"), L"yes" }, { L10n("set_opt_ass_force"), L"force" }, { L10n("set_opt_ass_strip"), L"strip" } });
        }
        else if (tag == L"ai")
        {
            auto g1 = AddGroup(L10n("grp_ai_stack"));
            AddComboValue(g1, L10n("set_ai_target_lang"), L10n("set_ai_target_lang_desc"), m_working.AiTargetLanguage,
                {
                    { L10n("set_ai_lang_auto"), L"auto" },
                    { L"Русский (Russian)", L"ru" },
                    { L"English", L"en" },
                    { L"Українська (Ukrainian)", L"uk" },
                    { L"Deutsch (German)", L"de" },
                    { L"Français (French)", L"fr" },
                    { L"Español (Spanish)", L"es" },
                    { L"中文 (Chinese)", L"zh" },
                    { L"日本語 (Japanese)", L"ja" }
                });
            AddComboValue(g1, L10n("set_ai_compute"), L10n("set_ai_compute_desc"), m_working.AiComputeDevice,
                { { L"Vulkan (NVIDIA / AMD / Intel)", L"vulkan" }, { L10n("set_opt_cuda"), L"cuda" }, { L"CPU", L"cpu" } });
            AddToggle(g1, L10n("set_ai_auto_open"), L10n("set_ai_auto_open_desc"), m_working.AiAutoGenerateOnOpen);
            AddToggle(g1, L10n("set_ai_translate"), L10n("set_ai_translate_desc"), m_working.AiTranslateSubtitles);
            AddToggle(g1, L10n("set_ai_chapters"), L10n("set_ai_chapters_desc"), m_working.AiGenerateChapters);
            AddToggle(g1, L10n("set_ai_transcript"), L10n("set_ai_transcript_desc"), m_working.AiExportTranscript);
            AddToggle(g1, L10n("set_ai_save_beside"), L10n("set_ai_save_beside_desc"), m_working.AiSaveFilesBesideMedia);
            AddTextBox(g1, L10n("set_ai_transcript_dir"), L10n("set_ai_transcript_dir_desc"), m_working.AiTranscriptDirectory, L10n("set_placeholder_beside"));

            auto gSkip = AddGroup(L10n("grp_ai_autoskip"));
            AddToggle(gSkip, L10n("set_ai_autoskip_intro"), L10n("set_ai_autoskip_intro_desc"), m_working.AiAutoSkipIntro);
            AddToggle(gSkip, L10n("set_ai_autoskip_sponsor"), L10n("set_ai_autoskip_sponsor_desc"), m_working.AiAutoSkipSponsor);
            AddToggle(gSkip, L10n("set_ai_autoskip_outro"), L10n("set_ai_autoskip_outro_desc"), m_working.AiAutoSkipOutro);
            AddToggle(gSkip, L10n("set_ai_autoskip_recap"), L10n("set_ai_autoskip_recap_desc"), m_working.AiAutoSkipRecap);

            auto g2 = AddGroup(L10n("grp_ai_cache"));
            AddActionRow(g2,
                L10n("set_ai_download_title"),
                L10n("set_ai_download_desc"),
                L10n("set_ai_setup_btn"), true, [this]()
                {
                    std::wstring exeBuf(32768, L'\0');
                    DWORD len = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
                    exeBuf.resize(len);
                    std::filesystem::path scriptPath = std::filesystem::path(exeBuf).parent_path() / L"scripts" / L"ai_pipeline.py";
                    std::wstring dev = m_working.AiComputeDevice;
                    if (dev != L"cuda" && dev != L"vulkan" && dev != L"cpu") dev = L"vulkan";
                    std::wstring cmdArgs = L"/k chcp 65001 >nul & set PYTHONUTF8=1 & python -X utf8 \"" + scriptPath.wstring() + L"\" --setup-only --device " + dev;
                    auto rc = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"cmd.exe", cmdArgs.c_str(), nullptr, SW_SHOWNORMAL));
                    if (rc <= 32)
                    {
                        ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "Settings", L"Failed to launch AI setup terminal, ShellExecuteW=" + std::to_wstring(rc));
                        ShowSettingsStatus(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("set_status_ai_fail_title") }, hstring{ ::MpcWin11::Core::L10n("set_status_ai_fail_msg") });
                    }
                    else
                    {
                        ShowSettingsStatus(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("set_status_ai_started_title") }, hstring{ ::MpcWin11::Core::L10n("set_status_ai_started_msg") });
                    }
                });
        }
        else if (tag == L"input")
        {
            auto gMouse = AddGroup(L10n("grp_mouse"));
            AddToggle(gMouse, L10n("set_click_playpause"), L10n("set_click_playpause_desc"), m_working.SingleClickPlayPause);
            AddToggle(gMouse, L10n("set_dblclick_fullscreen"), L10n("set_dblclick_fullscreen_desc"), m_working.DoubleClickFullscreen);
            AddComboIndex(gMouse, L10n("set_middle_click"), L10n("set_middle_click_desc"), m_working.MiddleClickAction,
                { L10n("set_opt_none"), L10n("fullscreen"), L10n("mute"), L10n("set_opt_playpause") });
            AddComboIndex(gMouse, L10n("set_wheel_action"), L10n("set_wheel_action_desc"), m_working.WheelAction,
                { L10n("set_opt_volume"), L10n("set_opt_seek"), L10n("set_opt_video_zoom") });
            AddComboIndex(gMouse, L10n("set_ctrl_wheel"), L10n("set_ctrl_wheel_desc"), m_working.CtrlWheelAction,
                { L10n("set_opt_volume"), L10n("set_opt_seek"), L10n("set_opt_playback_speed") });
            AddComboIndex(gMouse, L10n("set_shift_wheel"), L10n("set_shift_wheel_desc"), m_working.ShiftWheelAction,
                { L10n("set_opt_volume"), L10n("set_opt_seek"), L10n("set_opt_playback_speed"), L10n("set_opt_video_zoom") });
            AddComboIndex(gMouse, L10n("set_mouse_x1"), L10n("set_mouse_x1_desc"), m_working.MouseX1Action,
                { L10n("set_opt_none"), L10n("set_opt_seek_back"), L10n("set_opt_prev_file"), L10n("set_opt_speed_down"), L10n("mute"), L10n("set_opt_playpause") });
            AddComboIndex(gMouse, L10n("set_mouse_x2"), L10n("set_mouse_x2_desc"), m_working.MouseX2Action,
                { L10n("set_opt_none"), L10n("set_opt_seek_fwd"), L10n("set_opt_next_file"), L10n("set_opt_speed_up"), L10n("fullscreen"), L10n("set_opt_playpause") });

            auto gKeys = AddGroup(L10n("grp_keys"));
            AddActionRow(gKeys, L10n("set_hk_reset_title"), L10n("set_hk_reset_desc"), L10n("set_hk_reset_btn"), false, [this]()
            {
                m_working.HotkeyOverrides.clear();
                RenderPage(m_activeTag);
            });
            ::MpcWin11::Core::CommandDispatcher disp;
            disp.ApplyOverrides(m_working.HotkeyOverrides);
            for (auto const& b : disp.GetBindings())
            {
                uint32_t cid = static_cast<uint32_t>(b.Id);
                std::wstring title = b.Description;
                std::wstring curKey = b.Hotkey.empty() ? L10n("set_hk_none") : b.Hotkey;
                std::wstring rawKey = b.Hotkey;
                AddActionRow(gKeys, title, curKey, L10n("set_hk_record_btn"), false, [this, cid, title, rawKey]()
                {
                    OpenHotkeyRecordDialog(cid, title, rawKey);
                });
            }
        }
        else if (tag == L"advanced")
        {
            auto gSync = AddGroup(L10n("grp_sync_color"));
            AddComboValue(gSync, L10n("set_video_sync"), L10n("set_video_sync_desc"), m_working.VideoSyncMode,
                { { L10n("set_opt_sync_audio"), L"audio" }, { L10n("set_opt_sync_display"), L"display-resample" }, { L10n("set_opt_desync"), L"desync" } });
            AddToggle(gSync, L10n("set_interpolation"), L10n("set_interpolation_desc"), m_working.EnableInterpolation);
            AddToggle(gSync, L10n("set_icc_auto"), L10n("set_icc_auto_desc"), m_working.IccProfileAuto);
            AddToggle(gSync, L10n("set_gpu_shader_cache"), L10n("set_gpu_shader_cache_desc"), m_working.GpuShaderCache);

            auto gBuf = AddGroup(L10n("grp_demuxer"));
            AddIntBox(gBuf, L10n("set_demuxer_cache"), L10n("set_demuxer_cache_desc"), m_working.DemuxerCacheMb, 16, 2048, 16);
            AddIntBox(gBuf, L10n("set_readahead"), L10n("set_readahead_desc"), m_working.ReadAheadSeconds, 1, 600, 5);

            auto gExt = AddGroup(L10n("grp_external_filters"));
            AddTextBox(gExt, L10n("set_custom_vf"), L10n("set_custom_vf_desc"), m_working.CustomVideoFilter, L10n("set_placeholder_vf"));
            AddTextBox(gExt, L10n("set_custom_af"), L10n("set_custom_af_desc"), m_working.CustomAudioFilter, L10n("set_placeholder_af"));

            auto gIpc = AddGroup(L10n("grp_ipc"), false);
            AddToggle(gIpc, L10n("set_enable_ipc"), L10n("set_enable_ipc_desc"), m_working.EnableIpcServer);
            AddTextBox(gIpc, L10n("set_ipc_pipe_path"), L10n("set_ipc_pipe_path_desc"), m_working.IpcPipeName, L"\\\\.\\pipe\\mpc-win11-mpv");

            auto gNet = AddGroup(L10n("grp_network_ytdlp"));
            AddToggle(gNet, L10n("set_ytdlp_enable"), L10n("set_ytdlp_enable_desc"), m_working.EnableYtDlp);
            {
                std::wstring curH = std::to_wstring(m_working.YtDlpMaxHeight);
                ComboBox cbH;
                cbH.Width(210);
                cbH.VerticalAlignment(VerticalAlignment::Center);
                static const std::pair<const wchar_t*, int32_t> kHeights[] = {
                    { L"", 0 }, { L"2160p (4K)", 2160 }, { L"1440p", 1440 }, { L"1080p", 1080 }, { L"720p", 720 }, { L"480p", 480 }
                };
                int32_t sel = 3;
                for (size_t i = 0; i < std::size(kHeights); ++i)
                {
                    ComboBoxItem it;
                    it.Content(box_value(hstring{ kHeights[i].second == 0 ? L10n("set_opt_best_quality") : std::wstring(kHeights[i].first) }));
                    it.Tag(box_value(kHeights[i].second));
                    cbH.Items().Append(it);
                    if (kHeights[i].second == m_working.YtDlpMaxHeight) sel = static_cast<int32_t>(i);
                }
                cbH.SelectedIndex(sel);
                int32_t* pH = &m_working.YtDlpMaxHeight;
                cbH.SelectionChanged([pH](IInspectable const& s, SelectionChangedEventArgs const&) {
                    if (auto it = s.as<ComboBox>().SelectedItem().try_as<ComboBoxItem>()) {
                        if (auto v = it.Tag().try_as<int32_t>()) *pH = *v;
                    }
                });
                gNet.Children().Append(MakeSettingRow(L10n("set_ytdlp_max_height"), L10n("set_ytdlp_max_height_desc"), cbH));
            }
            AddComboValue(gNet, L10n("set_ytdlp_cookies"), L10n("set_ytdlp_cookies_desc"), m_working.YtDlpCookiesBrowser,
                { { L10n("set_opt_none"), L"" }, { L"Chrome", L"chrome" }, { L"Edge", L"edge" }, { L"Firefox", L"firefox" }, { L"Brave", L"brave" } });
            AddTextBox(gNet, L10n("set_ytdlp_proxy"), L10n("set_ytdlp_proxy_desc"), m_working.YtDlpProxy, L"http://127.0.0.1:7890");

            auto gStore = AddGroup(L10n("grp_storage"));
            TextBlock mode;
            mode.Text(hstring{ m_settingsStore.IsPortable() ? L10n("set_storage_portable") : L10n("set_storage_peruser") });
            if (auto st = TryGetStyle(L"BodyStrongTextBlockStyle")) mode.Style(st);
            gStore.Children().Append(mode);

            TextBlock pathTb;
            pathTb.Text(hstring{ L10n("set_storage_path_prefix") + m_settingsStore.GetSettingsFilePath() });
            pathTb.IsTextSelectionEnabled(true);
            pathTb.TextWrapping(TextWrapping::Wrap);
            if (auto st = TryGetStyle(L"CaptionTextBlockStyle")) pathTb.Style(st);
            gStore.Children().Append(pathTb);

            AddActionRow(gStore, L10n("set_open_folder_title"), L10n("set_open_folder_desc"), L10n("set_open_folder_btn"), false, [this]()
            {
                auto rc = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", m_settingsStore.GetDataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL));
                if (rc <= 32)
                {
                    ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "Settings", L"Failed to open data directory, ShellExecuteW=" + std::to_wstring(rc));
                }
            });
            AddActionRow(gStore, L10n("set_open_logs_title"), L10n("set_open_logs_desc"), L10n("set_open_logs_btn"), false, [this]()
            {
                std::wstring logsDir = ::MpcWin11::Core::Logger::GetLogDirectory();
                if (logsDir.empty()) logsDir = m_settingsStore.GetDataDirectory() + L"\\logs";
                CreateDirectoryW(logsDir.c_str(), nullptr);
                auto rc = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", logsDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
                if (rc <= 32)
                {
                    ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "Settings", L"Failed to open logs directory, ShellExecuteW=" + std::to_wstring(rc));
                }
            });
            AddActionRow(gStore, L10n("set_diag_title"), L10n("set_diag_desc"), L10n("set_diag_btn"), false, [this]()
            {
                ExportDiagnosticsAction();
            });

            auto gReset = AddGroup(L10n("grp_settings_mgmt"));
            AddActionRow(gReset, L10n("set_export_title"), L10n("set_export_desc"), L10n("set_export_btn"), false, [this]()
            {
                ExportSettingsAction();
            });
            AddActionRow(gReset, L10n("set_import_title"), L10n("set_import_desc"), L10n("set_import_btn"), false, [this]()
            {
                ImportSettingsAction();
            });
            AddActionRow(gReset, L10n("set_reset_title"), L10n("set_reset_desc"), L10n("set_reset_btn"), false, [this]()
            {
                m_working = ::MpcWin11::Config::AppSettings{};
                ApplyThemeToWindow(m_working.ThemeMode);
                RenderPage(m_activeTag);
                ShowSettingsStatus(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("set_status_defaults_title") }, hstring{ ::MpcWin11::Core::L10n("set_status_defaults_msg") });
            });
        }
    }

    void SettingsWindow::RegisterOpenWithAction()
    {
        UINT32 pkgLen = 0;
        if (GetCurrentPackageFullName(&pkgLen, nullptr) == ERROR_INSUFFICIENT_BUFFER)
        {
            ShowSettingsStatus(InfoBarSeverity::Informational,
                L"Microsoft Store package",
                L"File type associations are managed automatically by Windows Settings -> Default apps.");
            return;
        }
        std::wstring exe(32768, L'\0');
        DWORD len = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        if (len == 0)
        {
            ShowSettingsStatus(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("set_status_reg_failed_title") }, hstring{ ::MpcWin11::Core::L10n("set_status_reg_failed_msg") });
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

        bool ok = writeStr(L"Software\\Classes\\MpcWin11.Media", nullptr, L"Lightgate Player Media File");
        ok = ok && writeStr(L"Software\\Classes\\MpcWin11.Media\\DefaultIcon", nullptr, icon);
        ok = ok && writeStr(L"Software\\Classes\\MpcWin11.Media\\shell\\open\\command", nullptr, cmd);
        ok = ok && writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe", L"FriendlyAppName", L"Lightgate Player");
        ok = ok && writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe\\DefaultIcon", nullptr, icon);
        ok = ok && writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe\\shell\\open\\command", nullptr, cmd);

        static constexpr const wchar_t* kVideoExts[] = {
            L".mp4", L".m4v", L".mov", L".mkv", L".avi", L".wmv", L".webm", L".flv", L".ts", L".m2ts"
        };
        static constexpr const wchar_t* kAudioExts[] = {
            L".mp3", L".flac", L".wav", L".aac", L".m4a", L".ogg", L".opus", L".wma"
        };
        static constexpr const wchar_t* kPlaylistExts[] = {
            L".m3u", L".m3u8", L".pls", L".mpcpl"
        };
        static constexpr const wchar_t* kSubExts[] = {
            L".srt", L".ass", L".ssa", L".vtt", L".sub"
        };
        auto applyGroup = [&](const wchar_t* const* exts, size_t count, bool enable) {
            for (size_t i = 0; i < count; ++i)
            {
                std::wstring openWithKey = std::wstring(L"Software\\Classes\\") + exts[i] + L"\\OpenWithProgids";
                if (enable)
                {
                    ok = writeStr(openWithKey, L"MpcWin11.Media", L"") && ok;
                    ok = writeStr(L"Software\\Classes\\Applications\\MpcWin11.exe\\SupportedTypes", exts[i], L"") && ok;
                }
                else
                {
                    HKEY hk = nullptr;
                    if (RegOpenKeyExW(HKEY_CURRENT_USER, openWithKey.c_str(), 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS)
                    {
                        RegDeleteValueW(hk, L"MpcWin11.Media");
                        RegCloseKey(hk);
                    }
                    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\Applications\\MpcWin11.exe\\SupportedTypes", 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS)
                    {
                        RegDeleteValueW(hk, exts[i]);
                        RegCloseKey(hk);
                    }
                }
            }
        };
        applyGroup(kVideoExts, std::size(kVideoExts), m_working.AssocVideo);
        applyGroup(kAudioExts, std::size(kAudioExts), m_working.AssocAudio);
        applyGroup(kPlaylistExts, std::size(kPlaylistExts), m_working.AssocPlaylists);
        applyGroup(kSubExts, std::size(kSubExts), m_working.AssocSubtitles);

        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        ShowSettingsStatus(
            ok ? InfoBarSeverity::Success : InfoBarSeverity::Error,
            hstring{ ::MpcWin11::Core::L10n(ok ? "set_status_reg_ok_title" : "set_status_reg_incomplete_title") },
            ok ? hstring{ ::MpcWin11::Core::L10n("set_status_reg_ok_msg_prefix") + exe } : hstring{ ::MpcWin11::Core::L10n("set_status_reg_fail_msg") });
    }

    static std::wstring FormatCapturedKeyCombo(winrt::Windows::System::VirtualKey key, bool ctrl, bool shift, bool alt)
    {
        using winrt::Windows::System::VirtualKey;
        if (key == VirtualKey::Control || key == VirtualKey::Shift || key == VirtualKey::Menu ||
            key == VirtualKey::LeftControl || key == VirtualKey::RightControl ||
            key == VirtualKey::LeftShift || key == VirtualKey::RightShift ||
            key == VirtualKey::LeftMenu || key == VirtualKey::RightMenu ||
            key == VirtualKey::Escape)
        {
            return {};
        }
        std::wstring name;
        int vk = static_cast<int>(key);
        if (vk >= 'A' && vk <= 'Z') name.push_back(static_cast<wchar_t>(vk));
        else if (vk >= '0' && vk <= '9') name.push_back(static_cast<wchar_t>(vk));
        else if (vk >= VK_F1 && vk <= VK_F12) name = L"F" + std::to_wstring(vk - VK_F1 + 1);
        else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) name = L"NumPad" + std::to_wstring(vk - VK_NUMPAD0);
        else
        {
            switch (key)
            {
            case VirtualKey::Space: name = L"Space"; break;
            case VirtualKey::Enter: name = L"Enter"; break;
            case VirtualKey::Back: name = L"Back"; break;
            case VirtualKey::Left: name = L"Left"; break;
            case VirtualKey::Right: name = L"Right"; break;
            case VirtualKey::Up: name = L"Up"; break;
            case VirtualKey::Down: name = L"Down"; break;
            case VirtualKey::PageUp: name = L"PageUp"; break;
            case VirtualKey::PageDown: name = L"PageDown"; break;
            case VirtualKey::Home: name = L"Home"; break;
            case VirtualKey::End: name = L"End"; break;
            case VirtualKey::Add: name = L"Num+"; break;
            case VirtualKey::Subtract: name = L"Num-"; break;
            default:
                if (vk == VK_OEM_4) name = L"[";
                else if (vk == VK_OEM_6) name = L"]";
                else if (vk == VK_OEM_5) name = L"\\";
                else if (vk == VK_OEM_PLUS) name = L"=";
                else if (vk == VK_OEM_MINUS) name = L"-";
                break;
            }
        }
        if (name.empty()) return {};
        std::wstring out;
        if (ctrl) out += L"Ctrl+";
        if (shift) out += L"Shift+";
        if (alt) out += L"Alt+";
        out += name;
        return out;
    }

    static std::wstring UpsertHotkeyOverride(std::wstring const& serialized, uint32_t commandId, std::wstring const& newKey)
    {
        std::vector<std::pair<uint32_t, std::wstring>> items;
        size_t pos = 0;
        while (pos < serialized.size())
        {
            size_t semi = serialized.find(L';', pos);
            std::wstring part = (semi == std::wstring::npos) ? serialized.substr(pos) : serialized.substr(pos, semi - pos);
            size_t eq = part.find(L'=');
            if (eq != std::wstring::npos && eq > 0)
            {
                try
                {
                    uint32_t id = static_cast<uint32_t>(std::stoul(part.substr(0, eq)));
                    if (id != commandId) items.emplace_back(id, part.substr(eq + 1));
                }
                catch (...) {}
            }
            if (semi == std::wstring::npos) break;
            pos = semi + 1;
        }
        items.emplace_back(commandId, newKey);
        std::wstring out;
        for (size_t i = 0; i < items.size(); ++i)
        {
            if (i > 0) out.push_back(L';');
            out += std::to_wstring(items[i].first) + L"=" + items[i].second;
        }
        return out;
    }

    void SettingsWindow::OpenHotkeyRecordDialog(uint32_t commandId, std::wstring const& title, std::wstring const& currentKey)
    {
        using ::MpcWin11::Core::L10n;
        auto captured = std::make_shared<std::wstring>(currentKey);

        StackPanel panel;
        panel.Spacing(10);
        TextBlock hint;
        hint.Text(hstring{ L10n("set_hk_dialog_hint") });
        hint.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(hint);

        TextBox preview;
        preview.IsReadOnly(true);
        preview.Text(hstring{ currentKey.empty() ? L10n("set_hk_none") : currentKey });
        preview.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
        preview.FontSize(16);
        preview.HorizontalContentAlignment(HorizontalAlignment::Center);
        panel.Children().Append(preview);

        ContentDialog dlg;
        dlg.XamlRoot(SettingsRootGrid().XamlRoot());
        dlg.Title(box_value(hstring{ title + L" - " + L10n("set_hk_dialog_title") }));
        dlg.Content(panel);
        dlg.PrimaryButtonText(hstring{ L10n("set_hk_dialog_save") });
        dlg.SecondaryButtonText(hstring{ L10n("set_hk_dialog_clear") });
        dlg.CloseButtonText(hstring{ L10n("cancel") });
        dlg.DefaultButton(ContentDialogButton::Primary);

        preview.PreviewKeyDown([captured, preview](IInspectable const&, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e)
        {
            using winrt::Windows::System::VirtualKey;
            const bool ctrl = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Control) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
            const bool shift = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Shift) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
            const bool alt = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Menu) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
            std::wstring combo = FormatCapturedKeyCombo(e.Key(), ctrl, shift, alt);
            if (!combo.empty())
            {
                *captured = combo;
                preview.Text(hstring{ combo });
                e.Handled(true);
            }
        });

        auto weak = get_weak();
        auto dispatcher = DispatcherQueue();
        auto op = dlg.ShowAsync();
        op.Completed([weak, dispatcher, commandId, captured](auto const& asyncOp, auto const&)
        {
            auto res = asyncOp.GetResults();
            if (!dispatcher) return;
            dispatcher.TryEnqueue([weak, commandId, captured, res]()
            {
                auto strong = weak.get();
                if (!strong) return;
                if (res == ContentDialogResult::Primary)
                {
                    strong->m_working.HotkeyOverrides = UpsertHotkeyOverride(strong->m_working.HotkeyOverrides, commandId, *captured);
                    strong->RenderPage(strong->m_activeTag);
                }
                else if (res == ContentDialogResult::Secondary)
                {
                    strong->m_working.HotkeyOverrides = UpsertHotkeyOverride(strong->m_working.HotkeyOverrides, commandId, L"");
                    strong->RenderPage(strong->m_activeTag);
                }
            });
        });
    }

    void SettingsWindow::ExportSettingsAction()
    {
        if (!m_hwnd) return;
        Windows::Storage::Pickers::FileSavePicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(m_hwnd);
        }
        picker.SuggestedStartLocation(Windows::Storage::Pickers::PickerLocationId::DocumentsLibrary);
        picker.SuggestedFileName(L"mpc-win11-settings");
        picker.FileTypeChoices().Insert(L"JSON", single_threaded_vector<hstring>({ L".json" }));

        auto weak = get_weak();
        auto dispatcher = DispatcherQueue();
        auto op = picker.PickSaveFileAsync();
        op.Completed([weak, dispatcher](auto const& asyncOp, auto const&)
        {
            auto file = asyncOp.GetResults();
            if (!file || !dispatcher) return;
            std::wstring path{ file.Path().c_str() };
            dispatcher.TryEnqueue([weak, path]()
            {
                auto strong = weak.get();
                if (!strong) return;
                bool ok = ::MpcWin11::Config::SettingsStore::SaveToFile(path, strong->m_working);
                strong->ShowSettingsStatus(
                    ok ? InfoBarSeverity::Success : InfoBarSeverity::Error,
                    hstring{ ::MpcWin11::Core::L10n(ok ? "set_status_exported_title" : "set_status_io_fail_title") },
                    hstring{ ok ? path : ::MpcWin11::Core::L10n("set_status_io_fail_msg") });
            });
        });
    }

    void SettingsWindow::ImportSettingsAction()
    {
        if (!m_hwnd) return;
        Windows::Storage::Pickers::FileOpenPicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(m_hwnd);
        }
        picker.SuggestedStartLocation(Windows::Storage::Pickers::PickerLocationId::DocumentsLibrary);
        picker.FileTypeFilter().Append(L".json");

        auto weak = get_weak();
        auto dispatcher = DispatcherQueue();
        auto op = picker.PickSingleFileAsync();
        op.Completed([weak, dispatcher](auto const& asyncOp, auto const&)
        {
            auto file = asyncOp.GetResults();
            if (!file || !dispatcher) return;
            std::wstring path{ file.Path().c_str() };
            dispatcher.TryEnqueue([weak, path]()
            {
                auto strong = weak.get();
                if (!strong) return;
                ::MpcWin11::Config::AppSettings imported = strong->m_working;
                bool ok = ::MpcWin11::Config::SettingsStore::LoadFromFile(path, imported);
                if (ok)
                {
                    strong->m_working = imported;
                    strong->ApplyThemeToWindow(strong->m_working.ThemeMode);
                    ::MpcWin11::Core::Localization::SetLanguage(strong->m_working.UiLanguage);
                    strong->ApplyLocalizationToChrome();
                    strong->RenderPage(strong->m_activeTag);
                    strong->ShowSettingsStatus(InfoBarSeverity::Success,
                        hstring{ ::MpcWin11::Core::L10n("set_status_imported_title") },
                        hstring{ ::MpcWin11::Core::L10n("set_status_imported_msg") });
                }
                else
                {
                    strong->ShowSettingsStatus(InfoBarSeverity::Error,
                        hstring{ ::MpcWin11::Core::L10n("set_status_io_fail_title") },
                        hstring{ ::MpcWin11::Core::L10n("set_status_io_fail_msg") });
                }
            });
        });
    }

    void SettingsWindow::ExportDiagnosticsAction()
    {
        if (!m_hwnd) return;
        Windows::Storage::Pickers::FileSavePicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(m_hwnd);
        }
        picker.SuggestedStartLocation(Windows::Storage::Pickers::PickerLocationId::Desktop);
        picker.SuggestedFileName(L"mpc-win11-diagnostics");
        picker.FileTypeChoices().Insert(L"ZIP", single_threaded_vector<hstring>({ L".zip" }));

        auto weak = get_weak();
        auto dispatcher = DispatcherQueue();
        auto settingsPath = m_settingsStore.GetSettingsFilePath();
        auto op = picker.PickSaveFileAsync();
        op.Completed([weak, dispatcher, settingsPath](auto const& asyncOp, auto const&)
        {
            auto file = asyncOp.GetResults();
            if (!file || !dispatcher) return;
            std::wstring path{ file.Path().c_str() };
            std::thread([weak, dispatcher, settingsPath, path]()
            {
                bool ok = ::MpcWin11::Core::Logger::ExportDiagnosticsBundle(settingsPath, path);
                dispatcher.TryEnqueue([weak, ok, path]()
                {
                    auto strong = weak.get();
                    if (!strong) return;
                    strong->ShowSettingsStatus(
                        ok ? InfoBarSeverity::Success : InfoBarSeverity::Error,
                        hstring{ ::MpcWin11::Core::L10n(ok ? "set_status_diag_ok" : "set_status_diag_fail") },
                        hstring{ ok ? path : ::MpcWin11::Core::L10n("set_status_io_fail_msg") });
                });
            }).detach();
        });
    }

    bool SettingsWindow::CommitWorkingCopy(bool rerenderPage)
    {
        m_settingsStore.Data() = m_working;
        bool saved = m_settingsStore.Save();
        if (m_pendingClearPositions)
        {
            m_pendingClearPositions = false;
            m_settingsStore.ClearSavedPositions();
        }
        ::MpcWin11::Core::Localization::SetLanguage(m_working.UiLanguage);
        if (rerenderPage)
        {
            ApplyLocalizationToChrome();
            RenderPage(m_activeTag);
        }
        if (m_onApplied)
        {
            m_onApplied();
        }
        if (!saved)
        {
            ShowSettingsStatus(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("set_status_save_failed_title") }, hstring{ ::MpcWin11::Core::L10n("set_status_save_failed_msg") });
        }
        return saved;
    }

    void SettingsWindow::PrepareWindowEntrance()
    {
        if (!m_appWindow) return;
        bool animEnabled = true;
        try { animEnabled = winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled(); } catch (...) {}
        if (!animEnabled) return;

        if (m_hwnd)
        {
            BOOL cloak = TRUE;
            DwmSetWindowAttribute(m_hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
        }

        auto visual = winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(SettingsRootGrid());
        visual.Opacity(0.0f);
        visual.Scale(winrt::Windows::Foundation::Numerics::float3{ 0.98f, 0.98f, 1.0f });

        m_appWindow.Closing({ this, &SettingsWindow::OnAppWindowClosing });

        auto weak = get_weak();
        SettingsRootGrid().Loaded([weak](IInspectable const&, RoutedEventArgs const&)
        {
            if (auto strong = weak.get())
            {
                strong->PlayWindowEntranceAnimation();
            }
        });
    }

    void SettingsWindow::PlayWindowEntranceAnimation()
    {
        if (m_entrancePlayed) return;
        m_entrancePlayed = true;

        if (m_hwnd)
        {
            BOOL cloak = FALSE;
            DwmSetWindowAttribute(m_hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
        }

        auto visual = winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(SettingsRootGrid());
        auto compositor = visual.Compositor();
        const float w = static_cast<float>(SettingsRootGrid().ActualWidth());
        const float h = static_cast<float>(SettingsRootGrid().ActualHeight());
        if (w > 0.0f && h > 0.0f)
        {
            visual.CenterPoint({ w * 0.5f, h * 0.5f, 0.0f });
        }

        auto easeOut = compositor.CreateCubicBezierEasingFunction({ 0.1f, 0.9f }, { 0.2f, 1.0f });

        auto fade = compositor.CreateScalarKeyFrameAnimation();
        fade.InsertKeyFrame(0.0f, 0.0f);
        fade.InsertKeyFrame(1.0f, 1.0f, easeOut);
        fade.Duration(std::chrono::milliseconds(190));

        auto scale = compositor.CreateVector3KeyFrameAnimation();
        scale.InsertKeyFrame(0.0f, { 0.98f, 0.98f, 1.0f });
        scale.InsertKeyFrame(1.0f, { 1.0f, 1.0f, 1.0f }, easeOut);
        scale.Duration(std::chrono::milliseconds(210));

        visual.StartAnimation(L"Opacity", fade);
        visual.StartAnimation(L"Scale", scale);
    }

    void SettingsWindow::PlayWindowExitAnimation(std::function<void()> onDone)
    {
        if (m_closeAnimationStarted) return;
        m_closeAnimationStarted = true;

        bool animEnabled = true;
        try { animEnabled = winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled(); } catch (...) {}
        if (!animEnabled)
        {
            m_closeAnimationDone = true;
            if (onDone) onDone();
            return;
        }

        auto visual = winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(SettingsRootGrid());
        auto compositor = visual.Compositor();
        const float w = static_cast<float>(SettingsRootGrid().ActualWidth());
        const float h = static_cast<float>(SettingsRootGrid().ActualHeight());
        if (w > 0.0f && h > 0.0f)
        {
            visual.CenterPoint({ w * 0.5f, h * 0.5f, 0.0f });
        }

        auto easeIn = compositor.CreateCubicBezierEasingFunction({ 0.7f, 0.0f }, { 1.0f, 1.0f });

        auto fade = compositor.CreateScalarKeyFrameAnimation();
        fade.InsertKeyFrame(0.0f, visual.Opacity());
        fade.InsertKeyFrame(1.0f, 0.0f, easeIn);
        fade.Duration(std::chrono::milliseconds(140));

        auto scale = compositor.CreateVector3KeyFrameAnimation();
        scale.InsertKeyFrame(0.0f, visual.Scale());
        scale.InsertKeyFrame(1.0f, { 0.98f, 0.98f, 1.0f }, easeIn);
        scale.Duration(std::chrono::milliseconds(140));

        auto batch = compositor.CreateScopedBatch(winrt::Microsoft::UI::Composition::CompositionBatchTypes::Animation);
        visual.StartAnimation(L"Opacity", fade);
        visual.StartAnimation(L"Scale", scale);

        auto weak = get_weak();
        auto dispatcher = DispatcherQueue();
        batch.Completed([weak, dispatcher, onDone = std::move(onDone)](auto const&, auto const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, onDone]()
                {
                    if (auto strong = weak.get())
                    {
                        strong->m_closeAnimationDone = true;
                        if (onDone) onDone();
                    }
                });
            }
        });
        batch.End();
    }

    void SettingsWindow::OnAppWindowClosing(winrt::Microsoft::UI::Windowing::AppWindow const&, AppWindowClosingEventArgs const& args)
    {
        if (m_closeAnimationDone)
        {
            return;
        }
        args.Cancel(true);
        auto weak = get_weak();
        PlayWindowExitAnimation([weak]()
        {
            if (auto strong = weak.get())
            {
                strong->Close();
            }
        });
    }

    void SettingsWindow::CloseWithoutAnimation()
    {
        m_closeAnimationDone = true;
        Close();
    }

    void SettingsWindow::Ok_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (CommitWorkingCopy(false))
        {
            m_savedExplicitly = true;
            auto weak = get_weak();
            PlayWindowExitAnimation([weak]()
            {
                if (auto strong = weak.get()) strong->Close();
            });
        }
    }

    void SettingsWindow::Cancel_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_cancelled = true;
        auto weak = get_weak();
        PlayWindowExitAnimation([weak]()
        {
            if (auto strong = weak.get()) strong->Close();
        });
    }

    void SettingsWindow::Apply_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (CommitWorkingCopy(true))
        {
            m_savedExplicitly = true;
            ShowSettingsStatus(InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("set_status_applied_title") }, hstring{ ::MpcWin11::Core::L10n("set_status_applied_msg") });
        }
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
            SectionTitleText().Text(*label);
        }
        RenderPage(std::wstring{ tag->c_str() });
    }
}
