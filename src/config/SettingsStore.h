#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

namespace MpcWin11::Config
{
    struct AppSettings
    {
        int SchemaVersion = 2;

        // 1. Player -> General
        bool SingleInstance = true;
        bool RememberPosition = true;
        bool RememberWindowSize = true;
        bool AutoFitWindowToVideo = true;
        bool RememberPanScanZoom = false;
        bool PreventDisplaySleep = true;
        bool HighProcessPriority = false;
        bool PauseWhenMinimized = false;
        bool AlwaysOnTop = false;
        int32_t TitleBarDisplayMode = 0; // 0=Filename, 1=Full path, 2=App title only
        bool KeepOpenAtEnd = true;
        bool AssocVideo = true;
        bool AssocAudio = true;
        bool AssocPlaylists = true;
        bool AssocSubtitles = false;

        // 2. Player -> Toolbar & Toolbar Layout
        bool ShowControls = true;
        bool ShowSeekBar = true;
        bool ShowTracksButton = true;
        bool ShowSpeedButton = true;
        bool ShowVolumeSlider = true;
        bool ShowPlaylistButton = true;
        bool ShowFullscreenButton = true;
        bool DockFullWidth = false;
        int32_t DockHorizontalMargin = 28;
        int32_t DockBottomMargin = 16;

        // 3. Player -> User Interface
        std::wstring UiLanguage = L"auto"; // auto / en / ru / uk / de / fr / es / zh / ja
        int32_t ThemeMode = 0;           // 0=System, 1=Dark, 2=Light
        int32_t BackdropMode = 0;        // 0=MicaAlt, 1=Mica, 2=Acrylic
        bool ShowLegacyMenuBar = false;
        bool ShowPlaylistPanel = false;
        bool AutoHideControls = true;
        int32_t AutoHideDelaySeconds = 3;
        bool ShowSeekHoverPreview = true;
        bool TimeShowRemaining = false;
        bool TimeAlwaysShowHours = false;
        bool EnableSmtc = true;
        bool EnableTaskbarProgress = true;
        int32_t WindowWidth = 960;
        int32_t WindowHeight = 540;

        // 4. Player -> Mouse & Hotkeys
        bool SingleClickPlayPause = true;
        bool DoubleClickFullscreen = true;
        int32_t MiddleClickAction = 1;   // 0=None, 1=Fullscreen, 2=Mute, 3=PlayPause
        int32_t MouseX1Action = 1;       // 0=None, 1=SeekBack, 2=PrevFile, 3=SpeedDown, 4=Mute, 5=PlayPause
        int32_t MouseX2Action = 1;       // 0=None, 1=SeekFwd, 2=NextFile, 3=SpeedUp, 4=Fullscreen, 5=PlayPause
        int32_t WheelAction = 0;         // 0=Volume, 1=Seek, 2=Zoom
        int32_t CtrlWheelAction = 1;     // 0=Volume, 1=Seek, 2=Speed
        int32_t ShiftWheelAction = 2;    // 0=Volume, 1=Seek, 2=Speed, 3=Zoom
        int32_t VolumeStep = 5;
        std::wstring HotkeyOverrides;    // "cmdId=Hotkey;..."

        // 5. Player -> Web Interface / IPC
        bool EnableIpcServer = false;
        std::wstring IpcPipeName = L"\\\\.\\pipe\\mpc-win11-mpv";

        // 6. Playback -> General
        bool AutoPlayOnOpen = true;
        int32_t AfterPlaybackAction = 0; // 0=None, 1=NextInFolder, 2=CloseFile, 3=Exit, 4=Sleep, 5=Shutdown
        double DefaultVolume = 100.0;
        bool Muted = false;
        int32_t RepeatModeIndex = 0;     // 0=Off, 1=One, 2=All
        bool FastSeekKeyframes = true;
        int32_t SeekStepSmallSeconds = 1;
        int32_t SeekStepSeconds = 5;
        int32_t SeekStepLargeSeconds = 30;
        double DefaultPlaybackRate = 1.0;
        double SpeedStep = 0.25;
        std::wstring PreferredAudioLang = L"rus,ru,eng,en";
        std::wstring PreferredSubLang = L"rus,ru,eng,en";

        // 7. Playback -> Output & Shaders
        std::wstring PreferredBackend = L"mpv"; // L"mpv" or L"mf"
        std::wstring VideoRenderer = L"gpu-next"; // gpu-next / gpu
        std::wstring HardwareDecoding = L"d3d11va"; // d3d11va / auto-safe / no
        bool EnableNvidiaVsr = true;
        int32_t NvidiaVsrScaleMode = 0;  // 0=Auto, 1=1.5x, 2=2.0x
        bool EnableNvidiaTrueHdr = false;
        int32_t StretchMode = 0;         // 0=Uniform, 1=UniformToFill, 2=Fill
        std::wstring VideoScaler = L"spline36"; // spline36 / lanczos / ewa_lanczos / bilinear
        bool EnableDeband = false;
        std::wstring DitherDepth = L"auto"; // auto / 8 / 10 / no
        std::wstring ToneMapping = L"auto"; // auto / bt.2446a / spline / reinhard / hable
        bool HdrPassthrough = false;
        int32_t TargetPeakNits = 0;      // 0=auto, 100..2000
        bool EnableGlslShaders = false;
        std::wstring ActiveShaderPreset;

        // 9. Playback -> Fullscreen
        bool LaunchInFullscreen = false;
        bool ExitFullscreenAtEnd = false;
        bool HideTitleBarInFullscreen = true;
        int32_t FullscreenMonitorIndex = -1; // -1=Current, 0..N=Monitor
        bool MatchRefreshRateInFullscreen = false;

        // 10. Playback -> Capture (Screenshots)
        std::wstring ScreenshotFormat = L"png"; // png / jpg / webp
        int32_t ScreenshotQuality = 90;
        bool ScreenshotIncludeSubs = true;
        std::wstring ScreenshotDirectory;
        std::wstring ScreenshotTemplate = L"Lightgate_%Y%m%d_%H%M%S";

        // 11. Internal Filters -> General & Audio Switcher
        std::wstring DeinterlaceMode = L"auto"; // auto / no / yes
        int32_t DemuxerCacheMb = 150;
        int32_t ReadAheadSeconds = 30;
        std::wstring AudioOutputDevice; // empty = auto/default
        bool AudioExclusive = false;
        bool AudioPitchCorrection = true;
        bool AudioNormalize = false;
        std::wstring AudioChannels = L"auto-safe"; // auto-safe / stereo / 5.1 / 7.1
        bool AudioPassthroughAc3 = false;
        bool AudioPassthroughEac3 = false;
        bool AudioPassthroughDts = false;
        bool AudioPassthroughDtsHd = false;
        bool AudioPassthroughTrueHd = false;
        int32_t AudioDelayMs = 0;
        int32_t MaxVolumePercent = 150;

        // 12. External Filters (Custom mpv chains)
        std::wstring CustomVideoFilter;
        std::wstring CustomAudioFilter;

        // 13. Subtitles -> General, Default Style, Misc
        bool AutoLoadSubtitles = true;
        std::wstring SubAutoMode = L"fuzzy"; // fuzzy / exact / all / no
        bool SubVisibleByDefault = true;
        int32_t SubtitleDelayMs = 0;
        std::wstring SubSearchPaths = L".;subtitles;subs";
        std::wstring SubFontFamily = L"Segoe UI";
        int32_t SubFontSize = 48;
        bool SubBold = false;
        int32_t SubBorderSize = 3;
        int32_t SubShadowOffset = 1;
        int32_t SubVerticalPos = 95;
        std::wstring SubAssOverride = L"no"; // no / yes / force / strip
        bool SubScaleByWindow = true;
        double SubScaleFactor = 1.0;
        bool SubFixTiming = false;
        std::wstring SubColor = L"#FFFFFFFF";
        std::wstring SubBackColor = L"#80000000";
        bool SubOpaqueBox = false;
        std::wstring SubCodepage = L"auto"; // auto / utf-8 / cp1251 / cp1252 / ...
        bool DualSubtitlesEnabled = false;
        std::wstring SecondarySubLang = L"eng,en";

        // 13b. Subtitles -> AI Subtitles, Translation, Chapters & Transcript
        std::wstring AiTargetLanguage = L"auto"; // auto (=system lang) / ru / en / de / fr / es / uk / zh / ja
        std::wstring AiComputeDevice = L"vulkan"; // vulkan / cuda / cpu
        bool AiAutoGenerateOnOpen = false;
        bool AiTranslateSubtitles = true;
        bool AiGenerateChapters = true;
        bool AiAutoSkipIntro = false;
        bool AiAutoSkipSponsor = false;
        bool AiAutoSkipOutro = false;
        bool AiAutoSkipRecap = false;
        bool AiExportTranscript = false;
        bool AiSaveFilesBesideMedia = false;
        std::wstring AiTranscriptDirectory;

        // 14. Miscellaneous (Color defaults)
        int32_t ColorBrightness = 0;
        int32_t ColorContrast = 0;
        int32_t ColorSaturation = 0;
        int32_t ColorGamma = 0;

        // 15. Advanced & Network (yt-dlp)
        std::wstring VideoSyncMode = L"audio"; // audio / display-resample / desync
        bool EnableInterpolation = false;
        bool IccProfileAuto = false;
        bool GpuShaderCache = true;
        bool EnableYtDlp = false;
        int32_t YtDlpMaxHeight = 1080; // 0=Best, 480, 720, 1080, 1440, 2160
        std::wstring YtDlpCookiesBrowser; // "" / chrome / edge / firefox / brave
        std::wstring YtDlpProxy;

        // Persisted video frame state (when RememberPanScanZoom is enabled)
        double LastVideoZoom = 0.0;
        int32_t LastVideoRotate = 0;
        std::wstring LastAspectRatio;

        // Updates & upstream tracking
        bool AutoCheckUpdates = true;
        bool AutoUpdateLibMpv = false;
        std::wstring LastUpdateCheckDate;
        std::wstring InstalledLibMpvTag;
        std::wstring TrackedMpcHcTag;

        // Paths
        std::wstring LastOpenDirectory;
    };

    class SettingsStore
    {
    public:
        explicit SettingsStore(bool forcePortable = false);

        bool IsPortable() const;
        std::wstring GetSettingsFilePath() const;
        std::wstring GetDataDirectory() const;

        bool Load();
        bool Save() const;
        static bool LoadFromFile(const std::wstring& path, AppSettings& outSettings);
        static bool SaveToFile(const std::wstring& path, const AppSettings& settings);

        bool LoadPositions();
        bool SavePositions() const;
        double GetSavedPosition(const std::wstring& path) const;
        void SetSavedPosition(const std::wstring& path, double seconds, double duration);
        void ClearSavedPositions();
        static std::wstring NormalizePathKey(const std::wstring& path);

        AppSettings& Data();
        const AppSettings& Data() const;

    private:
        static std::wstring GetExecutableDirectory();
        static std::wstring GetLocalAppDataDirectory();
        static bool FileExists(const std::wstring& path);
        static std::string EscapeJson(const std::string& raw);
        static std::string WideToUtf8(const std::wstring& wide);
        static std::wstring Utf8ToWide(const std::string& utf8);

        bool m_portable = false;
        std::wstring m_dataDir;
        std::wstring m_settingsPath;
        std::wstring m_positionsPath;
        AppSettings m_settings;
        std::unordered_map<std::wstring, double> m_positions;
    };
}
