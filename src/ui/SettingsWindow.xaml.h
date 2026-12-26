#pragma once

#include "SettingsWindow.g.h"
#include "../config/SettingsStore.h"
#include "../playback/IPlaybackBackend.h"
#include <functional>
#include <string>
#include <vector>

namespace winrt::MpcWin11::implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow>
    {
        SettingsWindow();
        void SetOnSettingsApplied(std::function<void()> callback) { m_onApplied = std::move(callback); }
        void SetOwnerWindow(HWND ownerHwnd);
        void SetAudioDevices(std::vector<::MpcWin11::Playback::AudioDeviceInfo> const& devices);
        void CloseWithoutAnimation();

        void SettingsNavView_SelectionChanged(
            winrt::Microsoft::UI::Xaml::Controls::NavigationView const& sender,
            winrt::Microsoft::UI::Xaml::Controls::NavigationViewSelectionChangedEventArgs const& args);
        void SettingsSearchBox_TextChanged(
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const& sender,
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxTextChangedEventArgs const& args);
        void SettingsSearchBox_QuerySubmitted(
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const& sender,
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxQuerySubmittedEventArgs const& args);
        void SettingsSearchBox_SuggestionChosen(
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const& sender,
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxSuggestionChosenEventArgs const& args);

        void Ok_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Cancel_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Apply_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);

    private:
        void ConfigureWindowChrome();
        void ApplyLocalizationToChrome();
        void NavigateToPage(std::wstring const& tag);
        void RenderPage(std::wstring const& tag);
        bool CommitWorkingCopy(bool rerenderPage = true);
        void ApplyThemeToWindow(int32_t themeMode);
        void ShowSettingsStatus(winrt::Microsoft::UI::Xaml::Controls::InfoBarSeverity severity, winrt::hstring const& title, winrt::hstring const& message);
        void RegisterOpenWithAction();
        void ExportSettingsAction();
        void ImportSettingsAction();
        void ExportDiagnosticsAction();
        void OpenHotkeyRecordDialog(uint32_t commandId, std::wstring const& title, std::wstring const& currentKey);
        void PrepareWindowEntrance();
        void PlayWindowEntranceAnimation();
        void PlayWindowExitAnimation(std::function<void()> onDone);
        void OnAppWindowClosing(winrt::Microsoft::UI::Windowing::AppWindow const& sender, winrt::Microsoft::UI::Windowing::AppWindowClosingEventArgs const& args);
        void OnWindowClosed(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::WindowEventArgs const& args);

        // Native WinUI 3 row builders (100% first-party controls)
        winrt::Microsoft::UI::Xaml::Controls::StackPanel AddGroup(std::wstring const& header, bool expanded = true);
        void AddToggle(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, bool& field, std::function<void(bool)> extra = nullptr);
        void AddIntBox(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, double minVal, double maxVal, double step = 1.0);
        void AddDoubleBox(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, double& field, double minVal, double maxVal, double step = 0.25);
        void AddComboIndex(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, std::vector<std::wstring> const& options, std::function<void(int32_t)> extra = nullptr);
        void AddComboValue(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::vector<std::pair<std::wstring, std::wstring>> const& options);
        void AddTextBox(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::wstring const& placeholder = L"");
        void AddActionRow(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring const& buttonLabel, bool accent, std::function<void()> onClick);

        ::MpcWin11::Config::SettingsStore m_settingsStore;
        ::MpcWin11::Config::AppSettings m_working{};
        std::vector<::MpcWin11::Playback::AudioDeviceInfo> m_audioDevices;
        std::wstring m_activeTag{ L"general" };
        std::function<void()> m_onApplied;
        bool m_cancelled{ false };
        bool m_savedExplicitly{ false };
        bool m_pendingClearPositions{ false };
        bool m_entrancePlayed{ false };
        bool m_closeAnimationStarted{ false };
        bool m_closeAnimationDone{ false };
        winrt::Microsoft::UI::Windowing::AppWindow m_appWindow{ nullptr };
        HWND m_hwnd{ nullptr };
        HWND m_ownerHwnd{ nullptr };
    };
}

namespace winrt::MpcWin11::factory_implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow, implementation::SettingsWindow>
    {
    };
}
