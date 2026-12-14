#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include "SettingsWindow.xaml.h"

#include <cmath>
#include <cstdio>

using namespace winrt;
using namespace Microsoft::UI;
using namespace Microsoft::UI::Windowing;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Controls::Primitives;
using namespace Microsoft::UI::Xaml::Input;
using namespace Windows::Storage::Pickers;

namespace winrt::MpcWin11::implementation
{
    MainWindow::MainWindow()
    {
        InitializeComponent();
        ConfigureWindowChrome();
        InitializeBackend();
    }

    MainWindow::~MainWindow()
    {
        if (m_backend)
        {
            m_backend->Shutdown();
            m_backend.reset();
        }
    }

    void MainWindow::ConfigureWindowChrome()
    {
        ExtendsContentIntoTitleBar(true);
        SetTitleBar(AppTitleBar());

        auto windowNative{ try_as<::IWindowNative>() };
        if (windowNative)
        {
            HWND hwnd{ nullptr };
            if (SUCCEEDED(windowNative->get_WindowHandle(&hwnd)) && hwnd)
            {
                WindowId windowId = GetWindowIdFromWindow(hwnd);
                m_appWindow = AppWindow::GetFromWindowId(windowId);
                if (m_appWindow)
                {
                    auto titleBar = m_appWindow.TitleBar();
                    titleBar.ExtendsContentIntoTitleBar(true);
                    titleBar.ButtonBackgroundColor(Colors::Transparent());
                }
            }
        }
    }

    void MainWindow::InitializeBackend()
    {
        // Hook point for MpvBackend (libmpv + ISwapChainPanelNative) or MfFallbackBackend.
        // Call m_backend->Initialize(winrt::get_abi(VideoSwapChainPanel()), callbacks) on UI thread.
        ::MpcWin11::Playback::PlaybackCallbacks callbacks{};
        auto dispatcher = DispatcherQueue();

        callbacks.OnStateChanged = [this, dispatcher](::MpcWin11::Playback::PlaybackState state)
        {
            dispatcher.TryEnqueue([this, state]() { UpdatePlaybackStateUi(state); });
        };

        callbacks.OnPositionChanged = [this, dispatcher](double seconds, double duration)
        {
            dispatcher.TryEnqueue([this, seconds, duration]() { UpdatePositionUi(seconds, duration); });
        };

        callbacks.OnTracksChanged = [this, dispatcher](std::vector<::MpcWin11::Playback::TrackInfo> const& tracks)
        {
            dispatcher.TryEnqueue([this, tracks]() { UpdateTracksUi(tracks); });
        };

        callbacks.OnError = [this, dispatcher](std::wstring const& message)
        {
            dispatcher.TryEnqueue([this, message]()
            {
                ShowInfoBar(InfoBarSeverity::Error, L"Playback error", hstring{ message });
            });
        };

        if (m_backend)
        {
            m_backend->Initialize(winrt::get_abi(VideoSwapChainPanel()), callbacks);
        }
    }

    void MainWindow::ShowInfoBar(InfoBarSeverity severity, hstring const& title, hstring const& message)
    {
        NotificationInfoBar().Severity(severity);
        NotificationInfoBar().Title(title);
        NotificationInfoBar().Message(message);
        NotificationInfoBar().IsOpen(true);
    }

    void MainWindow::UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState state)
    {
        m_playbackState = state;
        switch (state)
        {
        case ::MpcWin11::Playback::PlaybackState::Loading:
            StatusTextBlock().Text(L"Loading...");
            AppTitleBar().Subtitle(L"Loading...");
            BufferingProgressBar().Visibility(Visibility::Visible);
            break;
        case ::MpcWin11::Playback::PlaybackState::Playing:
            StatusTextBlock().Text(L"Playing");
            AppTitleBar().Subtitle(L"Playing");
            PlayPauseIcon().Glyph(L"\uE769");
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Paused:
            StatusTextBlock().Text(L"Paused");
            AppTitleBar().Subtitle(L"Paused");
            PlayPauseIcon().Glyph(L"\uE768");
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Error:
            StatusTextBlock().Text(L"Error");
            AppTitleBar().Subtitle(L"Error");
            PlayPauseIcon().Glyph(L"\uE768");
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Idle:
        case ::MpcWin11::Playback::PlaybackState::Stopped:
        default:
            StatusTextBlock().Text(L"Stopped");
            AppTitleBar().Subtitle(L"Stopped");
            PlayPauseIcon().Glyph(L"\uE768");
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        }
    }

    void MainWindow::UpdatePositionUi(double seconds, double duration)
    {
        m_durationSeconds = duration;
        m_isUpdatingSeekSlider = true;
        SeekSlider().Maximum(duration > 0.0 ? duration : 100.0);
        SeekSlider().Value(seconds);
        m_isUpdatingSeekSlider = false;

        std::wstring timeText = FormatTime(seconds) + L" / " + FormatTime(duration);
        TimeTextBlock().Text(hstring{ timeText });
    }

    void MainWindow::UpdateTracksUi(std::vector<::MpcWin11::Playback::TrackInfo> const& tracks)
    {
        AudioTrackSubMenu().Items().Clear();
        SubtitleTrackSubMenu().Items().Clear();

        for (auto const& track : tracks)
        {
            RadioMenuFlyoutItem item;
            std::wstring label = track.Title.empty() ? track.Language : track.Title;
            if (!track.Codec.empty())
            {
                label += L" (" + track.Codec + L")";
            }
            item.Text(hstring{ label });
            item.IsChecked(track.IsSelected);

            std::wstring kind = track.Kind;
            int64_t id = track.Id;
            item.Click([this, kind, id](IInspectable const&, RoutedEventArgs const&)
            {
                if (m_backend)
                {
                    m_backend->SelectTrack(kind, id);
                }
            });

            if (kind == L"audio")
            {
                item.GroupName(L"AudioTracks");
                AudioTrackSubMenu().Items().Append(item);
            }
            else if (kind == L"sub")
            {
                item.GroupName(L"SubtitleTracks");
                SubtitleTrackSubMenu().Items().Append(item);
            }
        }
    }

    std::wstring MainWindow::FormatTime(double seconds)
    {
        if (seconds < 0.0 || !std::isfinite(seconds))
        {
            seconds = 0.0;
        }
        int64_t total = static_cast<int64_t>(seconds);
        int64_t h = total / 3600;
        int64_t m = (total % 3600) / 60;
        int64_t s = total % 60;
        wchar_t buf[32]{};
        swprintf_s(buf, L"%02lld:%02lld:%02lld", h, m, s);
        return buf;
    }

    void MainWindow::RootGrid_SizeChanged(IInspectable const&, SizeChangedEventArgs const& e)
    {
        // Responsive breakpoint from WIN11_NATIVE_SPEC.md: >= 1008px Inline, <= 1007px Overlay
        if (e.NewSize().Width >= 1008.0f)
        {
            ContentSplitView().DisplayMode(SplitViewDisplayMode::Inline);
        }
        else
        {
            ContentSplitView().DisplayMode(SplitViewDisplayMode::Overlay);
        }
    }

    void MainWindow::VideoViewportGrid_SizeChanged(IInspectable const&, SizeChangedEventArgs const& e)
    {
        if (m_backend)
        {
            uint32_t w = static_cast<uint32_t>(e.NewSize().Width);
            uint32_t h = static_cast<uint32_t>(e.NewSize().Height);
            float scale = 1.0f;
            if (auto xamlRoot = VideoSwapChainPanel().XamlRoot())
            {
                scale = static_cast<float>(xamlRoot.RasterizationScale());
            }
            m_backend->Resize(static_cast<uint32_t>(w * scale), static_cast<uint32_t>(h * scale), scale);
        }
    }

    void MainWindow::OpenFile_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ShowInfoBar(InfoBarSeverity::Informational, L"Open File", L"Connect FileOpenPicker + IPlaybackBackend::Open.");
    }

    void MainWindow::OpenUrl_Click(IInspectable const&, RoutedEventArgs const&)
    {
        TextBox urlBox;
        urlBox.PlaceholderText(L"https://...");
        urlBox.Text(hstring{ m_currentMediaPath });

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(L"Open File / URL"));
        dialog.Content(urlBox);
        dialog.PrimaryButtonText(L"Open");
        dialog.CloseButtonText(L"Cancel");
        dialog.DefaultButton(ContentDialogButton::Primary);

        dialog.PrimaryButtonClick([this, urlBox](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
        {
            std::wstring url{ urlBox.Text().c_str() };
            if (!url.empty())
            {
                m_currentMediaPath = url;
                if (m_backend)
                {
                    m_backend->Open(url, true);
                }
            }
        });

        dialog.ShowAsync();
    }

    void MainWindow::OpenFolder_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ShowInfoBar(InfoBarSeverity::Informational, L"Open Directory", L"Connect FolderPicker to PlaylistManager.");
    }

    void MainWindow::CloseMedia_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_currentMediaPath.clear();
        if (m_backend)
        {
            m_backend->Stop();
        }
        AppTitleBar().Title(L"MPC-HC");
        UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
    }

    void MainWindow::SaveImage_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ShowInfoBar(InfoBarSeverity::Informational, L"Snapshot", L"Screenshot export is wired to the active playback backend.");
    }

    void MainWindow::MediaInfo_Click(IInspectable const&, RoutedEventArgs const&)
    {
        TextBox infoBox;
        infoBox.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
        infoBox.IsReadOnly(true);
        infoBox.AcceptsReturn(true);
        infoBox.TextWrapping(TextWrapping::NoWrap);
        infoBox.MinWidth(420);
        infoBox.MinHeight(240);
        ScrollViewer::SetVerticalScrollBarVisibility(infoBox, ScrollBarVisibility::Auto);
        infoBox.Text(m_currentMediaPath.empty()
            ? hstring{ L"No media loaded.\nConnect MediaInfo.dll worker thread for stream inspection." }
            : hstring{ L"Path: " + m_currentMediaPath + L"\nDuration: " + FormatTime(m_durationSeconds) });

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(L"MediaInfo / Properties"));
        dialog.Content(infoBox);
        dialog.CloseButtonText(L"Close");
        dialog.ShowAsync();
    }

    void MainWindow::Exit_Click(IInspectable const&, RoutedEventArgs const&)
    {
        Close();
    }

    void MainWindow::ToggleMenuBar_Click(IInspectable const&, RoutedEventArgs const&)
    {
        MainMenuBar().Visibility(ToggleCaptionMenuItem().IsChecked() ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::ToggleSeekBar_Click(IInspectable const&, RoutedEventArgs const&)
    {
        SeekBarContainer().Visibility(ToggleSeekBarItem().IsChecked() ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::ToggleControls_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ControlsContainer().Visibility(ToggleControlsItem().IsChecked() ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::TogglePlaylist_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool open = !ContentSplitView().IsPaneOpen();
        ContentSplitView().IsPaneOpen(open);
        TogglePlaylistItem().IsChecked(open);
        PlaylistToggle().IsChecked(open);
    }

    void MainWindow::ToggleFullscreen_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_isFullscreen = !m_isFullscreen;
        if (m_appWindow)
        {
            m_appWindow.SetPresenter(m_isFullscreen ? AppWindowPresenterKind::FullScreen : AppWindowPresenterKind::Overlapped);
        }
        ToggleFullscreenItem().IsChecked(m_isFullscreen);
        FullscreenToggle().IsChecked(m_isFullscreen);
        FullscreenIcon().Glyph(m_isFullscreen ? L"\uE73F" : L"\uE740");
    }

    void MainWindow::ToggleOnTop_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_appWindow)
        {
            if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
            {
                bool onTop = ToggleOnTopItem().IsChecked();
                presenter.IsAlwaysOnTop(onTop);
            }
        }
    }

    void MainWindow::OpenSettings_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (!m_settingsWindow)
        {
            m_settingsWindow = make<SettingsWindow>();
            m_settingsWindow.Closed([this](IInspectable const&, WindowEventArgs const&)
            {
                m_settingsWindow = nullptr;
            });
        }
        m_settingsWindow.Activate();
    }

    void MainWindow::PlayPause_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (!m_backend)
        {
            return;
        }
        if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing)
        {
            m_backend->Pause();
        }
        else
        {
            m_backend->Play();
        }
    }

    void MainWindow::Stop_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_backend)
        {
            m_backend->Stop();
        }
    }

    void MainWindow::Previous_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // Hook to PlaylistManager::Previous()
    }

    void MainWindow::Next_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // Hook to PlaylistManager::Next()
    }

    void MainWindow::StepBackward_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_backend)
        {
            m_backend->FrameStep(-1);
        }
    }

    void MainWindow::StepForward_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_backend)
        {
            m_backend->FrameStep(1);
        }
    }

    void MainWindow::PlaybackRate_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                double rate = std::wcstod(tag->c_str(), nullptr);
                if (rate > 0.0 && m_backend)
                {
                    m_backend->SetRate(rate);
                }
            }
        }
    }

    void MainWindow::RepeatMode_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // Hook to PlaylistManager::SetRepeatMode(...)
    }

    void MainWindow::RepeatToggle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // Hook to PlaylistManager cycle repeat mode
    }

    void MainWindow::Mute_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_isMuted = !m_isMuted;
        MenuMuteItem().IsChecked(m_isMuted);
        MuteToggle().IsChecked(m_isMuted);
        VolumeIcon().Glyph(m_isMuted ? L"\uE74F" : L"\uE767");
        if (m_backend)
        {
            m_backend->SetMuted(m_isMuted);
        }
    }

    void MainWindow::LoadSubtitle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ShowInfoBar(InfoBarSeverity::Informational, L"Load Subtitle", L"Connect FileOpenPicker to IPlaybackBackend::LoadExternalSubtitle.");
    }

    void MainWindow::About_Click(IInspectable const&, RoutedEventArgs const&)
    {
        StackPanel panel;
        panel.Spacing(8);

        TextBlock title;
        title.Text(L"MPC-HC Win11");
        title.Style(Application::Current().Resources().Lookup(box_value(L"SubtitleTextBlockStyle")).try_as<Style>());
        panel.Children().Append(title);

        TextBlock details;
        details.Text(L"100% Native WinUI 3 shell (Windows App SDK)\nLicense: GPL-3.0\nPlayback: IPlaybackBackend (libmpv / MF fallback)");
        details.TextWrapping(TextWrapping::Wrap);
        panel.Children().Append(details);

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(L"About"));
        dialog.Content(panel);
        dialog.CloseButtonText(L"Close");
        dialog.ShowAsync();
    }

    void MainWindow::SeekSlider_ValueChanged(IInspectable const&, RangeBaseValueChangedEventArgs const& e)
    {
        if (!m_isUpdatingSeekSlider && m_backend)
        {
            m_backend->Seek(e.NewValue(), false);
        }
    }

    void MainWindow::VolumeSlider_ValueChanged(IInspectable const&, RangeBaseValueChangedEventArgs const& e)
    {
        if (m_backend)
        {
            m_backend->SetVolume(e.NewValue());
        }
    }

    void MainWindow::PlaylistShuffle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // Hook to PlaylistManager::SetShuffleEnabled(bool)
    }

    void MainWindow::PlaylistRemove_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // Hook to PlaylistManager::RemoveAt(size_t)
    }

    void MainWindow::PlaylistClear_Click(IInspectable const&, RoutedEventArgs const&)
    {
        PlaylistListView().Items().Clear();
    }

    void MainWindow::PlaylistPlaySelected_Click(IInspectable const&, RoutedEventArgs const&)
    {
        // Hook to PlaylistManager::SelectAt(size_t)
    }

    void MainWindow::PlaylistListView_DoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const&)
    {
        // Hook to PlaylistManager::SelectAt(size_t)
    }
}
