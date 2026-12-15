#pragma once

#include "SettingsWindow.g.h"
#include "../config/SettingsStore.h"
#include <functional>
#include <string>
#include <vector>

namespace winrt::MpcWin11::implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow>
    {
        SettingsWindow();
        void SetOnSettingsApplied(std::function<void()> callback) { m_onApplied = std::move(callback); }
        void NavigateTo(std::wstring const& tag, std::wstring const& focusAutomationId = L"");

        void SettingsNavView_SelectionChanged(
            winrt::Microsoft::UI::Xaml::Controls::NavigationView const& sender,
            winrt::Microsoft::UI::Xaml::Controls::NavigationViewSelectionChangedEventArgs const& args);

        void SettingsRootGrid_KeyDown(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);

        void SettingsSearchBox_TextChanged(
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const& sender,
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxTextChangedEventArgs const& args);
        void SettingsSearchBox_SuggestionChosen(
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const& sender,
            winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxSuggestionChosenEventArgs const& args);

    private:
        void ConfigureWindowChrome();
        void ApplyLocalizationToChrome();
        void RenderPage(std::wstring const& tag);
        void ApplyThemeToWindow(int32_t themeMode);
        void ApplyBackdropToWindow(int32_t backdropMode);
        void ScheduleInstantApply();
        std::wstring GetFocusedAutomationId();
        void FocusByAutomationId(std::wstring const& automationId);
        void ShowSettingsStatus(winrt::Microsoft::UI::Xaml::Controls::InfoBarSeverity severity, winrt::hstring const& title, winrt::hstring const& message);
        void RegisterOpenWithAction();
        void OnWindowClosed(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::WindowEventArgs const& args);

        // Native WinUI 3 row builders (100% first-party controls).
        // Builders bind directly to m_settingsStore.Data() fields; every change
        // schedules a debounced Save + onApplied notification (instant apply).
        winrt::Microsoft::UI::Xaml::Controls::StackPanel AddGroup(std::wstring const& header, bool expanded = true);
        void AddToggle(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, bool& field, std::wstring const& automationId, std::function<void(bool)> extra = nullptr);
        void AddIntBox(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, double minVal, double maxVal, double step, std::wstring const& automationId);
        void AddDoubleBox(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, double& field, double minVal, double maxVal, double step, std::wstring const& automationId);
        void AddComboIndex(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, int32_t& field, std::vector<std::wstring> const& options, std::wstring const& automationId, std::function<void(int32_t)> extra = nullptr);
        void AddComboValue(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::vector<std::pair<std::wstring, std::wstring>> const& options, std::wstring const& automationId, std::function<void(std::wstring const&)> extra = nullptr);
        void AddTextBox(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring& field, std::wstring const& placeholder, std::wstring const& automationId);
        void AddActionRow(winrt::Microsoft::UI::Xaml::Controls::StackPanel const& parent, std::wstring const& title, std::wstring const& subtitle, std::wstring const& buttonLabel, bool accent, std::wstring const& automationId, std::function<void()> onClick);

        ::MpcWin11::Config::SettingsStore m_settingsStore;
        std::wstring m_activeTag{ L"general" };
        std::function<void()> m_onApplied;
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_instantTimer{ nullptr };
    };
}

namespace winrt::MpcWin11::factory_implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow, implementation::SettingsWindow>
    {
    };
}
