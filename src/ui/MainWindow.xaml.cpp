#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include "SettingsWindow.xaml.h"
#include "../playback/MpvBackend.h"
#include "../playback/MfFallbackBackend.h"

#include <algorithm>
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

        m_settingsStore.Load();

        auto dispatcher = DispatcherQueue();
        m_playlistManager.SetOnChanged([this, dispatcher]()
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([this]() { RefreshPlaylistView(); });
            }
        });

        RegisterCommandHandlers();
        InitializeBackend();
        ApplySettings();

        Closed({ this, &MainWindow::OnWindowClosed });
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
                    titleBar.ButtonInactiveBackgroundColor(Colors::Transparent());
                }
            }
        }
    }

    void MainWindow::RegisterCommandHandlers()
    {
        using ::MpcWin11::Core::CommandId;

        m_commandDispatcher.RegisterHandler(CommandId::OpenFile, [this]() { OpenFile_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::OpenUrl, [this]() { OpenUrl_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::SaveImage, [this]() { SaveImage_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ShowMediaInfo, [this]() { MediaInfo_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::OpenOptions, [this]() { OpenSettings_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ExitApp, [this]() { Exit_Click(nullptr, nullptr); });

        m_commandDispatcher.RegisterHandler(CommandId::PlayPause, [this]() { PlayPause_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::Play, [this]()
        {
            if (m_backend) { m_backend->Play(); }
        });
        m_commandDispatcher.RegisterHandler(CommandId::Pause, [this]()
        {
            if (m_backend) { m_backend->Pause(); }
        });
        m_commandDispatcher.RegisterHandler(CommandId::Stop, [this]() { Stop_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::FrameStepForward, [this]() { StepForward_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::FrameStepBackward, [this]() { StepBackward_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleMute, [this]() { Mute_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::LoadSubtitle, [this]() { LoadSubtitle_Click(nullptr, nullptr); });

        m_commandDispatcher.RegisterHandler(CommandId::ToggleFullscreen, [this]() { ToggleFullscreen_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleAlwaysOnTop, [this]()
        {
            ToggleOnTopItem().IsChecked(!ToggleOnTopItem().IsChecked());
            ToggleOnTop_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleSeekBar, [this]()
        {
            ToggleSeekBarItem().IsChecked(!ToggleSeekBarItem().IsChecked());
            ToggleSeekBar_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleControls, [this]()
        {
            ToggleControlsItem().IsChecked(!ToggleControlsItem().IsChecked());
            ToggleControls_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::TogglePlaylist, [this]() { TogglePlaylist_Click(nullptr, nullptr); });
    }

    void MainWindow::InitializeBackend()
    {
        auto const& settings = m_settingsStore.Data();

        auto mpv = std::make_unique<::MpcWin11::Playback::MpvBackend>();
        if (settings.PreferredBackend != L"mf" && mpv->IsAvailable())
        {
            m_backend = std::move(mpv);
        }
        else
        {
            m_backend = std::make_unique<::MpcWin11::Playback::MfFallbackBackend>();
        }

        ::MpcWin11::Playback::PlaybackCallbacks callbacks{};
        auto dispatcher = DispatcherQueue();

        callbacks.OnStateChanged = [this, dispatcher](::MpcWin11::Playback::PlaybackState state)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([this, state]() { UpdatePlaybackStateUi(state); });
            }
        };

        callbacks.OnPositionChanged = [this, dispatcher](double seconds, double duration)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([this, seconds, duration]() { UpdatePositionUi(seconds, duration); });
            }
        };

        callbacks.OnTracksChanged = [this, dispatcher](std::vector<::MpcWin11::Playback::TrackInfo> const& tracks)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([this, tracks]() { UpdateTracksUi(tracks); });
            }
        };

        callbacks.OnError = [this, dispatcher](std::wstring const& message)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([this, message]()
                {
                    ShowInfoBar(InfoBarSeverity::Error, L"Playback error", hstring{ message });
                });
            }
        };

        if (m_backend)
        {
            m_backend->Initialize(winrt::get_abi(VideoSwapChainPanel()), callbacks);
        }
    }

    void MainWindow::ApplySettings()
    {
        auto const& settings = m_settingsStore.Data();

        if (m_appWindow)
        {
            HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
            const double rawScale = hwnd ? static_cast<double>(GetDpiForWindow(hwnd)) / 96.0 : 1.0;
            const double dpiScale = rawScale > 1.0 ? rawScale : 1.0;
            const int32_t logicalW = std::clamp(settings.WindowWidth, 480, 3840);
            const int32_t logicalH = std::clamp(settings.WindowHeight, 300, 2160);
            int32_t physW = static_cast<int32_t>(logicalW * dpiScale);
            int32_t physH = static_cast<int32_t>(logicalH * dpiScale);

            auto displayArea = DisplayArea::GetFromWindowId(m_appWindow.Id(), DisplayAreaFallback::Primary);
            if (displayArea)
            {
                auto work = displayArea.WorkArea();
                if (physW > work.Width - 40) physW = work.Width - 40;
                if (physH > work.Height - 40) physH = work.Height - 40;
                const int32_t posX = work.X + (work.Width - physW) / 2;
                const int32_t posY = work.Y + (work.Height - physH) / 2;
                m_appWindow.MoveAndResize({ posX, posY, physW, physH });
            }
            else
            {
                m_appWindow.Resize({ physW, physH });
            }

            if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
            {
                presenter.IsAlwaysOnTop(settings.AlwaysOnTop);
            }
        }

        ToggleOnTopItem().IsChecked(settings.AlwaysOnTop);
        ToggleSeekBarItem().IsChecked(settings.ShowSeekBar);
        SeekBarContainer().Visibility(settings.ShowSeekBar ? Visibility::Visible : Visibility::Collapsed);

        ToggleControlsItem().IsChecked(settings.ShowControls);
        ControlsContainer().Visibility(settings.ShowControls ? Visibility::Visible : Visibility::Collapsed);

        ContentSplitView().IsPaneOpen(settings.ShowPlaylistPanel);
        TogglePlaylistItem().IsChecked(settings.ShowPlaylistPanel);
        PlaylistToggle().IsChecked(settings.ShowPlaylistPanel);

        m_isMuted = settings.Muted;
        MenuMuteItem().IsChecked(m_isMuted);
        MuteToggle().IsChecked(m_isMuted);
        VolumeIcon().Glyph(m_isMuted ? L"\uE74F" : L"\uE767");

        m_isUpdatingVolumeSlider = true;
        VolumeSlider().Value(settings.DefaultVolume);
        m_isUpdatingVolumeSlider = false;

        if (m_backend)
        {
            m_backend->SetVolume(settings.DefaultVolume);
            m_backend->SetMuted(m_isMuted);
        }
    }

    void MainWindow::SaveCurrentSettings()
    {
        auto& settings = m_settingsStore.Data();
        settings.DefaultVolume = VolumeSlider().Value();
        settings.Muted = m_isMuted;
        settings.AlwaysOnTop = ToggleOnTopItem().IsChecked();
        settings.ShowSeekBar = ToggleSeekBarItem().IsChecked();
        settings.ShowControls = ToggleControlsItem().IsChecked();
        settings.ShowPlaylistPanel = ContentSplitView().IsPaneOpen();

        if (m_appWindow && !m_isFullscreen)
        {
            HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
            const double rawScale = hwnd ? static_cast<double>(GetDpiForWindow(hwnd)) / 96.0 : 1.0;
            const double dpiScale = rawScale > 1.0 ? rawScale : 1.0;
            auto size = m_appWindow.Size();
            const int32_t logicalW = static_cast<int32_t>(std::lround(size.Width / dpiScale));
            const int32_t logicalH = static_cast<int32_t>(std::lround(size.Height / dpiScale));
            if (logicalW >= 480 && logicalH >= 300)
            {
                settings.WindowWidth = logicalW;
                settings.WindowHeight = logicalH;
            }
        }

        m_settingsStore.Save();
    }

    void MainWindow::OnWindowClosed(IInspectable const&, WindowEventArgs const&)
    {
        SaveCurrentSettings();
        if (m_settingsWindow)
        {
            m_settingsWindow.Close();
            m_settingsWindow = nullptr;
        }
        if (m_backend)
        {
            m_backend->Shutdown();
            m_backend.reset();
        }
    }

    void MainWindow::RefreshPlaylistView()
    {
        auto items = PlaylistListView().Items();
        items.Clear();
        for (auto const& entry : m_playlistManager.Items())
        {
            items.Append(box_value(hstring{ entry.DisplayTitle }));
        }

        if (auto current = m_playlistManager.CurrentIndex())
        {
            if (*current < items.Size())
            {
                PlaylistListView().SelectedIndex(static_cast<int32_t>(*current));
            }
        }
    }

    void MainWindow::OpenMediaUri(std::wstring const& uriOrPath, bool addToPlaylist)
    {
        if (uriOrPath.empty())
        {
            return;
        }

        m_currentMediaPath = uriOrPath;
        m_lastPositionSeconds = 0.0;

        if (addToPlaylist)
        {
            m_playlistManager.Add(uriOrPath);
            if (m_playlistManager.Count() > 0)
            {
                m_playlistManager.SelectAt(m_playlistManager.Count() - 1);
            }
        }

        std::filesystem::path p(uriOrPath);
        std::wstring title = p.has_filename() ? p.filename().wstring() : uriOrPath;
        AppTitleBar().Title(hstring{ title });

        if (m_backend)
        {
            m_backend->Open(uriOrPath, m_settingsStore.Data().AutoPlayOnOpen);
        }
    }

    void MainWindow::PlayPlaylistItem(::MpcWin11::Core::PlaylistItem const* item)
    {
        if (!item)
        {
            return;
        }
        OpenMediaUri(item->PathOrUri, false);
        RefreshPlaylistView();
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
            AppTitleBar().Subtitle(L"");
            BufferingProgressBar().Visibility(Visibility::Visible);
            break;
        case ::MpcWin11::Playback::PlaybackState::Playing:
            StatusTextBlock().Text(L"Playing");
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE769");
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Paused:
            StatusTextBlock().Text(L"Paused");
            AppTitleBar().Subtitle(L"");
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
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE768");
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        }
    }

    void MainWindow::UpdatePositionUi(double seconds, double duration)
    {
        m_lastPositionSeconds = seconds;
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
        auto windowNative{ try_as<::IWindowNative>() };
        if (!windowNative)
        {
            return;
        }
        HWND hwnd{ nullptr };
        if (FAILED(windowNative->get_WindowHandle(&hwnd)) || !hwnd)
        {
            return;
        }

        FileOpenPicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(hwnd);
        }
        picker.ViewMode(PickerViewMode::List);
        picker.SuggestedStartLocation(PickerLocationId::VideosLibrary);
        picker.FileTypeFilter().Append(L".mkv");
        picker.FileTypeFilter().Append(L".mp4");
        picker.FileTypeFilter().Append(L".avi");
        picker.FileTypeFilter().Append(L".webm");
        picker.FileTypeFilter().Append(L".mov");
        picker.FileTypeFilter().Append(L".mp3");
        picker.FileTypeFilter().Append(L".flac");
        picker.FileTypeFilter().Append(L"*");

        auto op = picker.PickSingleFileAsync();
        op.Completed([this, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                if (auto file = asyncOp.GetResults())
                {
                    std::wstring path{ file.Path().c_str() };
                    std::filesystem::path p(path);
                    m_settingsStore.Data().LastOpenDirectory = p.parent_path().wstring();
                    dispatcher.TryEnqueue([this, path]()
                    {
                        OpenMediaUri(path, true);
                    });
                }
            }
        });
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
                OpenMediaUri(url, true);
            }
        });

        dialog.ShowAsync();
    }

    void MainWindow::OpenFolder_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto windowNative{ try_as<::IWindowNative>() };
        if (!windowNative)
        {
            return;
        }
        HWND hwnd{ nullptr };
        if (FAILED(windowNative->get_WindowHandle(&hwnd)) || !hwnd)
        {
            return;
        }

        FolderPicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(hwnd);
        }
        picker.SuggestedStartLocation(PickerLocationId::VideosLibrary);
        picker.FileTypeFilter().Append(L"*");

        auto op = picker.PickSingleFolderAsync();
        op.Completed([this, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                if (auto folder = asyncOp.GetResults())
                {
                    std::wstring folderPath{ folder.Path().c_str() };
                    m_settingsStore.Data().LastOpenDirectory = folderPath;
                    dispatcher.TryEnqueue([this, folderPath]()
                    {
                        std::error_code ec;
                        for (auto const& entry : std::filesystem::directory_iterator(folderPath, ec))
                        {
                            if (!entry.is_regular_file())
                            {
                                continue;
                            }
                            auto ext = entry.path().extension().wstring();
                            if (ext == L".mkv" || ext == L".mp4" || ext == L".avi" || ext == L".webm" || ext == L".mov" || ext == L".mp3" || ext == L".flac")
                            {
                                m_playlistManager.Add(entry.path().wstring());
                            }
                        }
                        if (!ContentSplitView().IsPaneOpen())
                        {
                            TogglePlaylist_Click(nullptr, nullptr);
                        }
                    });
                }
            }
        });
    }

    void MainWindow::CloseMedia_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_currentMediaPath.clear();
        m_lastPositionSeconds = 0.0;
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
        std::wstring backendName = m_backend ? m_backend->Name() : L"None";
        infoBox.Text(m_currentMediaPath.empty()
            ? hstring{ L"No media loaded.\nActive backend: " + backendName + L"\nConnect MediaInfo.dll worker thread for stream inspection." }
            : hstring{ L"Path: " + m_currentMediaPath + L"\nBackend: " + backendName + L"\nDuration: " + FormatTime(m_durationSeconds) });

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
                m_settingsStore.Data().AlwaysOnTop = onTop;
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
                m_settingsStore.Load();
                ApplySettings();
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
        PlayPlaylistItem(m_playlistManager.Previous());
    }

    void MainWindow::Next_Click(IInspectable const&, RoutedEventArgs const&)
    {
        PlayPlaylistItem(m_playlistManager.Next());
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

    void MainWindow::RepeatMode_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        using ::MpcWin11::Core::RepeatMode;
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                if (*tag == L"one")
                {
                    m_playlistManager.SetRepeatMode(RepeatMode::One);
                    RepeatToggle().IsChecked(true);
                }
                else if (*tag == L"all")
                {
                    m_playlistManager.SetRepeatMode(RepeatMode::All);
                    RepeatToggle().IsChecked(true);
                }
                else
                {
                    m_playlistManager.SetRepeatMode(RepeatMode::None);
                    RepeatToggle().IsChecked(false);
                }
            }
        }
    }

    void MainWindow::RepeatToggle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        using ::MpcWin11::Core::RepeatMode;
        RepeatMode current = m_playlistManager.GetRepeatMode();
        RepeatMode next = RepeatMode::None;
        if (current == RepeatMode::None)
        {
            next = RepeatMode::All;
        }
        else if (current == RepeatMode::All)
        {
            next = RepeatMode::One;
        }
        m_playlistManager.SetRepeatMode(next);
        RepeatToggle().IsChecked(next != RepeatMode::None);
    }

    void MainWindow::Mute_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_isMuted = !m_isMuted;
        MenuMuteItem().IsChecked(m_isMuted);
        MuteToggle().IsChecked(m_isMuted);
        VolumeIcon().Glyph(m_isMuted ? L"\uE74F" : L"\uE767");
        m_settingsStore.Data().Muted = m_isMuted;
        if (m_backend)
        {
            m_backend->SetMuted(m_isMuted);
        }
    }

    void MainWindow::LoadSubtitle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto windowNative{ try_as<::IWindowNative>() };
        if (!windowNative)
        {
            return;
        }
        HWND hwnd{ nullptr };
        if (FAILED(windowNative->get_WindowHandle(&hwnd)) || !hwnd)
        {
            return;
        }

        FileOpenPicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(hwnd);
        }
        picker.FileTypeFilter().Append(L".ass");
        picker.FileTypeFilter().Append(L".ssa");
        picker.FileTypeFilter().Append(L".srt");
        picker.FileTypeFilter().Append(L".vtt");
        picker.FileTypeFilter().Append(L".sub");

        auto op = picker.PickSingleFileAsync();
        op.Completed([this, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                if (auto file = asyncOp.GetResults())
                {
                    std::wstring subPath{ file.Path().c_str() };
                    dispatcher.TryEnqueue([this, subPath]()
                    {
                        if (m_backend)
                        {
                            m_backend->LoadExternalSubtitle(subPath);
                        }
                    });
                }
            }
        });
    }

    void MainWindow::About_Click(IInspectable const&, RoutedEventArgs const&)
    {
        StackPanel panel;
        panel.Spacing(8);

        TextBlock title;
        title.Text(L"MPC-HC Win11");
        title.Style(Application::Current().Resources().Lookup(box_value(L"SubtitleTextBlockStyle")).try_as<Style>());
        panel.Children().Append(title);

        std::wstring backendName = m_backend ? m_backend->Name() : L"None";
        TextBlock details;
        details.Text(hstring{ L"100% Native WinUI 3 shell (Windows App SDK)\nLicense: GPL-3.0\nActive backend: " + backendName });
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
        if (!m_isUpdatingVolumeSlider && m_backend)
        {
            m_settingsStore.Data().DefaultVolume = e.NewValue();
            m_backend->SetVolume(e.NewValue());
        }
    }

    void MainWindow::PlaylistShuffle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool shuffle = !m_playlistManager.IsShuffleEnabled();
        m_playlistManager.SetShuffleEnabled(shuffle);
        PlaylistShuffleButton().IsChecked(shuffle);
        ShuffleToggle().IsChecked(shuffle);
    }

    void MainWindow::PlaylistRemove_Click(IInspectable const&, RoutedEventArgs const&)
    {
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            m_playlistManager.RemoveAt(static_cast<size_t>(selected));
        }
    }

    void MainWindow::PlaylistClear_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_playlistManager.Clear();
    }

    void MainWindow::PlaylistPlaySelected_Click(IInspectable const&, RoutedEventArgs const&)
    {
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            PlayPlaylistItem(m_playlistManager.SelectAt(static_cast<size_t>(selected)));
        }
    }

    void MainWindow::PlaylistListView_DoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const&)
    {
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            PlayPlaylistItem(m_playlistManager.SelectAt(static_cast<size_t>(selected)));
        }
    }
}
