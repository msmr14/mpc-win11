#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace MpcWin11::Config
{
    struct AppSettings
    {
        int SchemaVersion = 2;

        // 1. Player -> General
        bool SingleInstance = true;
        bool RememberPosition = true;
        bool RememberWindowSize = true;
        bool RememberPanScanZoom = false;
        bool PreventDisplaySleep = true;
        bool HighProcessPriority = false;
        bool PauseWhenMinimized = false;
        bool AlwaysOnTop = false;
        int32_t TitleBarDisplayMode = 0; // 0=Filename, 1=Full path, 2=App title only
        bool KeepOpenAtEnd = true;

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
        bool UseMicaBackdrop = true;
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
        // Logical (DIP) top-left; INT32_MIN = never saved / position unknown.
        int32_t WindowX = std::numeric_limits<int32_t>::min();
        int32_t WindowY = std::numeric_limits<int32_t>::min();

        // 4. Player -> Mouse
        bool SingleClickPlayPause = true;
        bool DoubleClickFullscreen = true;
        int32_t MiddleClickAction = 1;   // 0=None, 1=Fullscreen, 2=Mute, 3=PlayPause
        int32_t WheelAction = 0;         // 0=Volume, 1=Seek, 2=Zoom
        int32_t CtrlWheelAction = 1;     // 0=Volume, 1=Seek, 2=Speed
        int32_t VolumeStep = 5;

        // 5. Player -> Web Interface / IPC
        bool EnableIpcServer = false;
        std::wstring IpcPipeName = L"\\\\.\\pipe\\mpc-win11-mpv";

        // 6. Playback -> General
        bool AutoPlayOnOpen = true;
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

        // 7. Playback -> DVD
        std::wstring DvdMenuLang = L"en";
        bool DvdClosedCaptions = false;

        // 8. Playback -> Output & Shaders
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
        bool EnableGlslShaders = false;
        std::wstring ActiveShaderPreset;

        // 9. Playback -> Fullscreen
        bool LaunchInFullscreen = false;
        bool ExitFullscreenAtEnd = false;
        bool HideTitleBarInFullscreen = true;

        // 10. Playback -> Capture (Screenshots)
        std::wstring ScreenshotFormat = L"png"; // png / jpg / webp
        int32_t ScreenshotQuality = 90;
        bool ScreenshotIncludeSubs = true;
        std::wstring ScreenshotDirectory;

        // 11. Internal Filters -> General & Audio Switcher
        std::wstring DeinterlaceMode = L"auto"; // auto / no / yes
        int32_t DemuxerCacheMb = 150;
        int32_t ReadAheadSeconds = 30;
        bool AudioExclusive = false;
        bool AudioPitchCorrection = true;
        bool AudioNormalize = false;
        std::wstring AudioChannels = L"auto-safe"; // auto-safe / stereo / 5.1 / 7.1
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

        // 13b. Subtitles -> AI Subtitles, Translation, Chapters & Transcript
        std::wstring AiTargetLanguage = L"auto"; // auto (=system lang) / ru / en / de / fr / es / uk / zh / ja
        std::wstring AiComputeDevice = L"cuda";  // cuda / vulkan / cpu
        bool AiAutoGenerateOnOpen = false;
        bool AiTranslateSubtitles = true;
        bool AiGenerateChapters = true;
        bool AiExportTranscript = true;
        std::wstring AiTranscriptDirectory;

        // 14. Miscellaneous (Color defaults)
        int32_t ColorBrightness = 0;
        int32_t ColorContrast = 0;
        int32_t ColorSaturation = 0;
        int32_t ColorGamma = 0;

        // 15. Advanced
        std::wstring VideoSyncMode = L"audio"; // audio / display-resample / desync
        bool EnableInterpolation = false;
        bool IccProfileAuto = false;
        bool GpuShaderCache = true;

        // Paths
        std::wstring LastOpenDirectory;
        // Most-recently-played media (newest first, capped at 10). Runtime-maintained
        // by MainWindow; persisted under JSON key "recentMediaPaths" (absent = empty).
        std::vector<std::wstring> RecentMediaPaths;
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

        bool LoadPositions();
        bool SavePositions() const;
        double GetSavedPosition(const std::wstring& path) const;
        void SetSavedPosition(const std::wstring& path, double seconds, double duration);
        void ClearSavedPositions();
        static std::wstring NormalizePathKey(const std::wstring& path);

        // Recent-media MRU: dedupe by normalized path with promotion to the front, cap 10.
        void AddRecentMedia(const std::wstring& path);
        bool RemoveRecentMedia(const std::wstring& path);
        void ClearRecentMedia();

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
