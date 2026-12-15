#pragma once

#include "MainWindow.g.h"
#include "../playback/IPlaybackBackend.h"
#include "../core/CommandDispatcher.h"
#include "../core/PlaylistManager.h"
#include "../config/SettingsStore.h"

namespace winrt::MpcWin11::implementation
{
    // Reliably bring an existing main window forward (restore + foreground,
    // FlashWindowEx fallback when the foreground lock refuses).
    void ActivateExistingWindow(HWND hwnd);

    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();
        ~MainWindow();

        // Layout & window events
        void RootGrid_SizeChanged(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::SizeChangedEventArgs const& e);
        void RootGrid_DragOver(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void RootGrid_Drop(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::DragEventArgs const& e);
        void RootGrid_PointerMoved(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void RootGrid_KeyDown(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e);
        void RootGridAccelerator_Invoked(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const& args);
        void VideoViewportGrid_SizeChanged(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::SizeChangedEventArgs const& e);
        void VideoViewportGrid_Tapped(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::TappedRoutedEventArgs const& e);
        void VideoViewportGrid_DoubleTapped(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const& e);
        void VideoViewportGrid_PointerWheelChanged(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void VideoViewportGrid_PointerPressed(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void TransportDock_PointerEntered(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void TransportDock_PointerExited(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void SeekBarContainer_PointerMoved(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void SeekBarContainer_PointerExited(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& e);
        void OpenMediaUri(std::wstring const& uriOrPath, bool addToPlaylist);
        void AddToPlaylist(std::wstring const& uriOrPath);
        void SetupTaskbarThumbButtons(HWND hwnd);

        // File menu
        void OpenFile_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OpenUrl_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OpenFolder_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void CloseMedia_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void SaveImage_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void MediaInfo_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Exit_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);

        // View menu
        void ToggleMenuBar_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ToggleSeekBar_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ToggleControls_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void TogglePlaylist_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ToggleFullscreen_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ToggleOnTop_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void OpenSettings_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);

        // Play / Navigate menu & transport
        void PlayPause_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Stop_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Previous_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Next_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void StepBackward_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void StepForward_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void PlaybackRate_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void RepeatMode_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void RepeatToggle_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void Mute_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void LoadSubtitle_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void GoToTime_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void AspectRatio_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void RotateVideo_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ZoomIn_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ZoomOut_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ZoomReset_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ColorEq_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void AbLoopSetA_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void AbLoopSetB_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void AbLoopClear_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ToggleDisplayStats_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void ToggleVsr_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void DisplayStatsMode_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void AiPipeline_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void About_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);

        // Sliders
        void SeekSlider_ValueChanged(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Controls::Primitives::RangeBaseValueChangedEventArgs const& e);
        void VolumeSlider_ValueChanged(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Controls::Primitives::RangeBaseValueChangedEventArgs const& e);

        // Playlist
        void PlaylistShuffle_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void PlaylistRemove_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void PlaylistClear_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void PlaylistPlaySelected_Click(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::RoutedEventArgs const& e);
        void PlaylistListView_DoubleTapped(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const& e);

    private:
        void ConfigureWindowChrome();
        void InitializeBackend();
        void RegisterCommandHandlers();
        void ApplyLocalization();
        void ApplySettings(bool applyWindowGeometry = false);
        void RunAiPipelineAsync(bool doAsr, bool doTranslate, bool doChapters, bool doTranscript, std::wstring targetLang);
        void SaveCurrentSettings();
        void CheckPauseWhenMinimized();
        void RefreshPlaylistView();
        void PlayPlaylistItem(::MpcWin11::Core::PlaylistItem const* item);
        void InitializeNativeMediaPlayer();
        void InitializeWindowSmtc(HWND hwnd);
        void StartPositionTimer();
        void StartAutoHideTimer();
        void ResetAutoHideTimer();
        void UpdateSmtcMetadata(std::wstring const& title);
        void UpdateTaskbarProgress(double seconds, double duration);
        void UpdateTaskbarState(::MpcWin11::Playback::PlaybackState state);
        void UpdateTaskbarThumbPlayPause(bool isPlaying);
        void SetPlaybackRate(double rate);
        void SyncPlaybackRateUi();
        void SyncRepeatUi();
        void SyncAspectRotateUi();
        void SyncDisplayStatsUi();
        void SetDisplayStatsMode(int32_t mode);
        void UpdateDockForWidth(double width);
        bool SourceChainContainsTextBox(winrt::Windows::Foundation::IInspectable const& source);
        bool SourceChainIsInteractive(winrt::Windows::Foundation::IInspectable const& source);
        void SeekByDelta(double deltaSeconds);
        void AdjustVolume(double delta);
        void OnWindowClosed(winrt::Windows::Foundation::IInspectable const& sender, winrt::Microsoft::UI::Xaml::WindowEventArgs const& args);

        void ShowInfoBar(winrt::Microsoft::UI::Xaml::Controls::InfoBarSeverity severity, winrt::hstring const& title, winrt::hstring const& message);
        void ShowEphemeralInfoBar(winrt::Microsoft::UI::Xaml::Controls::InfoBarSeverity severity, winrt::hstring const& title, winrt::hstring const& message);
        void UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState state);
        void UpdatePositionUi(double seconds, double duration);
        void UpdateTracksUi(std::vector<::MpcWin11::Playback::TrackInfo> const& tracks);
        void UpdateChaptersUi(std::vector<::MpcWin11::Playback::ChapterInfo> const& chapters);
        void UpdateAudioDevicesUi(std::vector<::MpcWin11::Playback::AudioDeviceInfo> const& devices);
        static std::wstring FormatTime(double seconds, bool forceHours = false);
        void AttachExternalSubtitleToNativePlayer(std::wstring const& subPath);

        winrt::Microsoft::UI::Windowing::AppWindow m_appWindow{ nullptr };
        winrt::Microsoft::UI::Xaml::Window m_settingsWindow{ nullptr };
        winrt::com_ptr<ITaskbarList3> m_taskbarList;
        winrt::Windows::Media::Playback::MediaPlayer m_mediaPlayer{ nullptr };
        winrt::Windows::Media::SystemMediaTransportControls m_windowSmtc{ nullptr };
        winrt::Windows::Media::Core::MediaSource m_currentMediaSource{ nullptr };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_positionTimer{ nullptr };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_autoHideTimer{ nullptr };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_singleTapTimer{ nullptr };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_statsTimer{ nullptr };
        winrt::Microsoft::UI::Xaml::DispatcherTimer m_infoBarTimer{ nullptr };
        HIMAGELIST m_thumbImageList{ nullptr };
        HWND m_subclassedHwnd{ nullptr };
        double m_playbackRate{ 1.0 };
        double m_videoZoom{ 0.0 };
        int32_t m_videoRotate{ 0 };
        std::wstring m_aspectRatio;
        int32_t m_colorBrightness{ 0 };
        int32_t m_colorContrast{ 0 };
        int32_t m_colorSaturation{ 0 };
        int32_t m_colorGamma{ 0 };
        int32_t m_statsMode{ 0 }; // 0=Off, 1=Full, 2=Compact
        std::vector<::MpcWin11::Playback::ChapterInfo> m_chapters;
        double m_abLoopA{ -1.0 };
        double m_abLoopB{ -1.0 };
        bool m_pendingMpvResume{ false };
        int32_t m_autoSaveTick{ 0 };
        bool m_cursorHidden{ false };
        bool m_isPointerOverDock{ false };
        bool m_useNativeMediaPlayer{ true };

        ::MpcWin11::Config::SettingsStore m_settingsStore;
        ::MpcWin11::Core::PlaylistManager m_playlistManager;
        ::MpcWin11::Core::CommandDispatcher m_commandDispatcher;
        std::unique_ptr<::MpcWin11::Playback::IPlaybackBackend> m_backend;

        ::MpcWin11::Playback::PlaybackState m_playbackState{ ::MpcWin11::Playback::PlaybackState::Idle };
        bool m_isUpdatingSeekSlider{ false };
        bool m_isUpdatingVolumeSlider{ false };
        bool m_isFullscreen{ false };
        bool m_isMuted{ false };
        bool m_pausedWhenMinimized{ false };
        std::wstring m_currentMediaPath;
        double m_lastPositionSeconds{ 0.0 };
        double m_durationSeconds{ 0.0 };
        std::atomic<uint32_t> m_aiChildPid{ 0 };
        std::atomic<bool> m_aiRunning{ false };
    };
}

namespace winrt::MpcWin11::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
