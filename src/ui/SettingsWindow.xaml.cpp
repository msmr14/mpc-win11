#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif

#include "../../resource.h"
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
        LoadSettingsIntoUi();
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
                    int32_t physW = static_cast<int32_t>(880 * dpiScale);
                    int32_t physH = static_cast<int32_t>(620 * dpiScale);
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

    void SettingsWindow::LoadSettingsIntoUi()
    {
        m_settingsStore.Load();
        auto const& s = m_settingsStore.Data();

        RememberPositionToggle().IsOn(s.RememberPosition);
        AutoPlayToggle().IsOn(s.AutoPlayOnOpen);
        RememberWindowSizeToggle().IsOn(s.RememberWindowSize);
        SingleInstanceToggle().IsOn(s.SingleInstance);
        AlwaysOnTopToggle().IsOn(s.AlwaysOnTop);

        ThemeComboBox().SelectedIndex(s.ThemeMode >= 0 && s.ThemeMode <= 2 ? s.ThemeMode : 0);
        ApplyThemeToWindow(s.ThemeMode);
        LegacyMenuBarToggle().IsOn(s.ShowLegacyMenuBar);
        AutoHideToggle().IsOn(s.AutoHideControls);
        AutoHideDelayNumberBox().Value(static_cast<double>(s.AutoHideDelaySeconds >= 1 && s.AutoHideDelaySeconds <= 30 ? s.AutoHideDelaySeconds : 3));
        HideTitleBarFsToggle().IsOn(s.HideTitleBarInFullscreen);
        SmtcToggle().IsOn(s.EnableSmtc);
        TaskbarProgressToggle().IsOn(s.EnableTaskbarProgress);

        SingleClickPlayToggle().IsOn(s.SingleClickPlayPause);
        DoubleClickFsToggle().IsOn(s.DoubleClickFullscreen);
        VolumeStepNumberBox().Value(static_cast<double>(s.VolumeStep >= 1 && s.VolumeStep <= 25 ? s.VolumeStep : 5));

        SeekStepNumberBox().Value(static_cast<double>(s.SeekStepSeconds >= 1 && s.SeekStepSeconds <= 120 ? s.SeekStepSeconds : 5));
        RepeatModeComboBox().SelectedIndex(s.RepeatModeIndex >= 0 && s.RepeatModeIndex <= 2 ? s.RepeatModeIndex : 0);

        BackendComboBox().SelectedIndex(s.PreferredBackend == L"mf" ? 1 : 0);
        HwDecToggle().IsOn(s.HardwareDecoding != L"no");
        NvidiaVsrToggle().IsOn(s.EnableNvidiaVsr);
        NvidiaTrueHdrToggle().IsOn(s.EnableNvidiaTrueHdr);
        StretchComboBox().SelectedIndex(s.StretchMode >= 0 && s.StretchMode <= 2 ? s.StretchMode : 0);

        SubtitleDelayNumberBox().Value(static_cast<double>(s.SubtitleDelayMs));
        AutoLoadSubsToggle().IsOn(s.AutoLoadSubtitles);
        AudioDelayNumberBox().Value(static_cast<double>(s.AudioDelayMs));
        CacheMbNumberBox().Value(static_cast<double>(s.DemuxerCacheMb >= 16 && s.DemuxerCacheMb <= 2048 ? s.DemuxerCacheMb : 150));

        StorageModeText().Text(m_settingsStore.IsPortable() ? L"Mode: Portable (portable.flag detected)" : L"Mode: Per-user (%LOCALAPPDATA%)");
        ConfigPathText().Text(hstring{ L"Settings file: " + m_settingsStore.GetSettingsFilePath() });
    }

    void SettingsWindow::SaveSettingsFromUi()
    {
        auto& s = m_settingsStore.Data();

        s.RememberPosition = RememberPositionToggle().IsOn();
        s.AutoPlayOnOpen = AutoPlayToggle().IsOn();
        s.RememberWindowSize = RememberWindowSizeToggle().IsOn();
        s.SingleInstance = SingleInstanceToggle().IsOn();
        s.AlwaysOnTop = AlwaysOnTopToggle().IsOn();

        s.ThemeMode = ThemeComboBox().SelectedIndex() >= 0 ? ThemeComboBox().SelectedIndex() : 0;
        ApplyThemeToWindow(s.ThemeMode);
        s.ShowLegacyMenuBar = LegacyMenuBarToggle().IsOn();
        s.AutoHideControls = AutoHideToggle().IsOn();
        double hideDelay = AutoHideDelayNumberBox().Value();
        s.AutoHideDelaySeconds = (std::isfinite(hideDelay) && hideDelay >= 1.0 && hideDelay <= 30.0) ? static_cast<int32_t>(hideDelay) : 3;
        s.HideTitleBarInFullscreen = HideTitleBarFsToggle().IsOn();
        s.EnableSmtc = SmtcToggle().IsOn();
        s.EnableTaskbarProgress = TaskbarProgressToggle().IsOn();

        s.SingleClickPlayPause = SingleClickPlayToggle().IsOn();
        s.DoubleClickFullscreen = DoubleClickFsToggle().IsOn();
        double volStep = VolumeStepNumberBox().Value();
        s.VolumeStep = (std::isfinite(volStep) && volStep >= 1.0 && volStep <= 25.0) ? static_cast<int32_t>(volStep) : 5;

        double step = SeekStepNumberBox().Value();
        s.SeekStepSeconds = (std::isfinite(step) && step >= 1.0 && step <= 120.0) ? static_cast<int32_t>(step) : 5;
        s.RepeatModeIndex = RepeatModeComboBox().SelectedIndex() >= 0 ? RepeatModeComboBox().SelectedIndex() : 0;

        s.PreferredBackend = (BackendComboBox().SelectedIndex() == 1) ? L"mf" : L"mpv";
        s.HardwareDecoding = HwDecToggle().IsOn() ? L"auto-safe" : L"no";
        s.EnableNvidiaVsr = NvidiaVsrToggle().IsOn();
        s.EnableNvidiaTrueHdr = NvidiaTrueHdrToggle().IsOn();
        s.StretchMode = StretchComboBox().SelectedIndex() >= 0 ? StretchComboBox().SelectedIndex() : 0;

        double subDelay = SubtitleDelayNumberBox().Value();
        s.SubtitleDelayMs = std::isfinite(subDelay) ? static_cast<int32_t>(subDelay) : 0;
        s.AutoLoadSubtitles = AutoLoadSubsToggle().IsOn();

        double audDelay = AudioDelayNumberBox().Value();
        s.AudioDelayMs = std::isfinite(audDelay) ? static_cast<int32_t>(audDelay) : 0;

        double cacheMb = CacheMbNumberBox().Value();
        s.DemuxerCacheMb = (std::isfinite(cacheMb) && cacheMb >= 16.0 && cacheMb <= 2048.0) ? static_cast<int32_t>(cacheMb) : 150;

        m_settingsStore.Save();
        if (m_onApplied)
        {
            m_onApplied();
        }
    }

    void SettingsWindow::RegisterOpenWith_Click(IInspectable const&, RoutedEventArgs const&)
    {
        wchar_t exePath[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0)
        {
            ShowSettingsStatus(InfoBarSeverity::Error, L"Registration failed", L"Could not resolve executable path.");
            return;
        }

        const std::wstring exe{ exePath };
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

    void SettingsWindow::ClearHistory_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_settingsStore.ClearSavedPositions();
        ShowSettingsStatus(InfoBarSeverity::Success, L"History cleared", L"All saved resume timestamps were removed from positions.json.");
    }

    void SettingsWindow::OpenConfigFolder_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ShellExecuteW(nullptr, L"open", m_settingsStore.GetDataDirectory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    void SettingsWindow::ResetDefaults_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_settingsStore.Data() = ::MpcWin11::Config::AppSettings{};
        m_settingsStore.Save();
        LoadSettingsIntoUi();
        if (m_onApplied)
        {
            m_onApplied();
        }
        ShowSettingsStatus(InfoBarSeverity::Informational, L"Defaults restored", L"All settings were reset to factory defaults.");
    }

    void SettingsWindow::Ok_Click(IInspectable const&, RoutedEventArgs const&)
    {
        SaveSettingsFromUi();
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
        SaveSettingsFromUi();
        m_savedExplicitly = true;
        ShowSettingsStatus(InfoBarSeverity::Success, L"Settings applied", L"Saved to settings.json.");
    }

    void SettingsWindow::OnWindowClosed(IInspectable const&, WindowEventArgs const&)
    {
        if (!m_cancelled && !m_savedExplicitly)
        {
            SaveSettingsFromUi();
        }
    }

    void SettingsWindow::SettingsNavView_SelectionChanged(NavigationView const&, NavigationViewSelectionChangedEventArgs const& args)
    {
        PlayerGeneralSection().Visibility(Visibility::Collapsed);
        PlayerUiSection().Visibility(Visibility::Collapsed);
        PlayerFormatsSection().Visibility(Visibility::Collapsed);
        PlayerKeysSection().Visibility(Visibility::Collapsed);
        PlayerMouseSection().Visibility(Visibility::Collapsed);
        PlayerLogoSection().Visibility(Visibility::Collapsed);
        PlaybackSection().Visibility(Visibility::Collapsed);
        OutputSection().Visibility(Visibility::Collapsed);
        SubtitlesSection().Visibility(Visibility::Collapsed);
        AudioSection().Visibility(Visibility::Collapsed);
        AdvancedSection().Visibility(Visibility::Collapsed);

        auto item = args.SelectedItemContainer();
        if (!item) return;

        auto tag = item.Tag().try_as<hstring>();
        if (!tag) return;

        if (auto label = item.Content().try_as<hstring>())
        {
            SectionTitleText().Text(*label);
        }

        if (*tag == L"player_general")      PlayerGeneralSection().Visibility(Visibility::Visible);
        else if (*tag == L"player_ui")      PlayerUiSection().Visibility(Visibility::Visible);
        else if (*tag == L"player_formats") PlayerFormatsSection().Visibility(Visibility::Visible);
        else if (*tag == L"player_keys")    PlayerKeysSection().Visibility(Visibility::Visible);
        else if (*tag == L"player_mouse")   PlayerMouseSection().Visibility(Visibility::Visible);
        else if (*tag == L"player_logo")    PlayerLogoSection().Visibility(Visibility::Visible);
        else if (*tag == L"playback")       PlaybackSection().Visibility(Visibility::Visible);
        else if (*tag == L"output")         OutputSection().Visibility(Visibility::Visible);
        else if (*tag == L"subtitles")      SubtitlesSection().Visibility(Visibility::Visible);
        else if (*tag == L"audio")          AudioSection().Visibility(Visibility::Visible);
        else if (*tag == L"advanced")       AdvancedSection().Visibility(Visibility::Visible);
    }
}
