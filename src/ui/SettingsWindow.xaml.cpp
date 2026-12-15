#include "pch.h"
#include "SettingsWindow.xaml.h"
#if __has_include("SettingsWindow.g.cpp")
#include "SettingsWindow.g.cpp"
#endif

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
                }
            }
        }
    }

    void SettingsWindow::LoadSettingsIntoUi()
    {
        m_settingsStore.Load();
        auto const& s = m_settingsStore.Data();

        RememberPositionToggle().IsOn(s.RememberPosition);
        LegacyMenuBarToggle().IsOn(s.ShowLegacyMenuBar);
        AutoHideToggle().IsOn(s.AutoHideControls);
        SingleClickPlayToggle().IsOn(s.SingleClickPlayPause);
        AlwaysOnTopToggle().IsOn(s.AlwaysOnTop);
        SmtcToggle().IsOn(s.EnableSmtc);
        TaskbarProgressToggle().IsOn(s.EnableTaskbarProgress);
        ThemeComboBox().SelectedIndex(s.ThemeMode >= 0 && s.ThemeMode <= 2 ? s.ThemeMode : 0);
        SeekStepNumberBox().Value(static_cast<double>(s.SeekStepSeconds > 0 ? s.SeekStepSeconds : 5));
        RepeatModeComboBox().SelectedIndex(s.RepeatModeIndex >= 0 && s.RepeatModeIndex <= 2 ? s.RepeatModeIndex : 0);
        StretchComboBox().SelectedIndex(s.StretchMode >= 0 && s.StretchMode <= 2 ? s.StretchMode : 0);
        BackendComboBox().SelectedIndex(s.PreferredBackend == L"mf" ? 1 : 0);
        HwDecToggle().IsOn(s.HardwareDecoding != L"no");
        NvidiaVsrToggle().IsOn(s.EnableNvidiaVsr);
    }

    void SettingsWindow::SaveSettingsFromUi()
    {
        auto& s = m_settingsStore.Data();

        s.RememberPosition = RememberPositionToggle().IsOn();
        s.ShowLegacyMenuBar = LegacyMenuBarToggle().IsOn();
        s.AutoHideControls = AutoHideToggle().IsOn();
        s.SingleClickPlayPause = SingleClickPlayToggle().IsOn();
        s.AlwaysOnTop = AlwaysOnTopToggle().IsOn();
        s.EnableSmtc = SmtcToggle().IsOn();
        s.EnableTaskbarProgress = TaskbarProgressToggle().IsOn();
        s.ThemeMode = ThemeComboBox().SelectedIndex() >= 0 ? ThemeComboBox().SelectedIndex() : 0;
        double step = SeekStepNumberBox().Value();
        s.SeekStepSeconds = (step >= 1.0 && step <= 120.0) ? static_cast<int32_t>(step) : 5;
        s.RepeatModeIndex = RepeatModeComboBox().SelectedIndex() >= 0 ? RepeatModeComboBox().SelectedIndex() : 0;
        s.StretchMode = StretchComboBox().SelectedIndex() >= 0 ? StretchComboBox().SelectedIndex() : 0;
        s.PreferredBackend = (BackendComboBox().SelectedIndex() == 1) ? L"mf" : L"mpv";
        s.HardwareDecoding = HwDecToggle().IsOn() ? L"auto-safe" : L"no";
        s.EnableNvidiaVsr = NvidiaVsrToggle().IsOn();

        m_settingsStore.Save();
    }

    void SettingsWindow::OnWindowClosed(IInspectable const&, WindowEventArgs const&)
    {
        SaveSettingsFromUi();
    }

    void SettingsWindow::SettingsNavView_SelectionChanged(NavigationView const&, NavigationViewSelectionChangedEventArgs const& args)
    {
        PlayerSection().Visibility(Visibility::Collapsed);
        PlaybackSection().Visibility(Visibility::Collapsed);
        OutputSection().Visibility(Visibility::Collapsed);
        SubtitlesSection().Visibility(Visibility::Collapsed);
        AudioSection().Visibility(Visibility::Collapsed);
        AdvancedSection().Visibility(Visibility::Collapsed);

        auto item = args.SelectedItemContainer();
        if (!item)
        {
            return;
        }

        auto tag = item.Tag().try_as<hstring>();
        if (!tag)
        {
            return;
        }

        if (*tag == L"player")
        {
            SectionTitleText().Text(L"Player");
            PlayerSection().Visibility(Visibility::Visible);
        }
        else if (*tag == L"playback")
        {
            SectionTitleText().Text(L"Playback");
            PlaybackSection().Visibility(Visibility::Visible);
        }
        else if (*tag == L"output")
        {
            SectionTitleText().Text(L"Output");
            OutputSection().Visibility(Visibility::Visible);
        }
        else if (*tag == L"subtitles")
        {
            SectionTitleText().Text(L"Subtitles");
            SubtitlesSection().Visibility(Visibility::Visible);
        }
        else if (*tag == L"audio")
        {
            SectionTitleText().Text(L"Audio");
            AudioSection().Visibility(Visibility::Visible);
        }
        else if (*tag == L"advanced")
        {
            SectionTitleText().Text(L"Advanced");
            AdvancedSection().Visibility(Visibility::Visible);
        }
    }
}
