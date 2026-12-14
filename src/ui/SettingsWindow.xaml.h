#pragma once

#include "SettingsWindow.g.h"
#include "../config/SettingsStore.h"

namespace winrt::MpcWin11::implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow>
    {
        SettingsWindow();

        void SettingsNavView_SelectionChanged(
            winrt::Microsoft::UI::Xaml::Controls::NavigationView const& sender,
            winrt::Microsoft::UI::Xaml::Controls::NavigationViewSelectionChangedEventArgs const& args);

    private:
        void ConfigureWindowChrome();
        void LoadSettingsIntoUi();
        void SaveSettingsFromUi();
        void OnWindowClosed(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::WindowEventArgs const& args);

        ::MpcWin11::Config::SettingsStore m_settingsStore;
    };
}

namespace winrt::MpcWin11::factory_implementation
{
    struct SettingsWindow : SettingsWindowT<SettingsWindow, implementation::SettingsWindow>
    {
    };
}
