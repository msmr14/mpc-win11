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
        BackendComboBox().SelectedIndex(s.PreferredBackend == L"mf" ? 1 : 0);
        HwDecToggle().IsOn(s.HardwareDecoding != L"no");
        NvidiaVsrToggle().IsOn(s.EnableNvidiaVsr);
    }

    void SettingsWindow::SaveSettingsFromUi()
    {
        auto& s = m_settingsStore.Data();

        s.RememberPosition = RememberPositionToggle().IsOn();
        s.ShowLegacyMenuBar = LegacyMenuBarToggle().IsOn();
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
