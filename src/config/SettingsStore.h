#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

namespace MpcWin11::Config
{
    struct AppSettings
    {
        int SchemaVersion = 1;

        // Playback
        std::wstring PreferredBackend = L"mpv"; // L"mpv" or L"mf"
        double DefaultVolume = 100.0;
        bool Muted = false;
        bool RememberPosition = true;
        bool AutoPlayOnOpen = true;
        bool SingleInstance = true;
        bool SingleClickPlayPause = true;
        bool DoubleClickFullscreen = true;
        bool AutoHideControls = true;
        int32_t AutoHideDelaySeconds = 3;
        bool HideTitleBarInFullscreen = true;
        bool EnableSmtc = true;
        bool EnableTaskbarProgress = true;
        int32_t SeekStepSeconds = 5;
        int32_t VolumeStep = 5;
        int32_t RepeatModeIndex = 0; // 0=Off, 1=One, 2=All
        int32_t ThemeMode = 0;       // 0=System, 1=Dark, 2=Light
        int32_t StretchMode = 0;     // 0=Uniform, 1=UniformToFill, 2=Fill
        std::wstring HardwareDecoding = L"auto-safe";
        bool EnableNvidiaVsr = true;
        bool EnableNvidiaTrueHdr = false;
        std::wstring ActiveShaderPreset;

        // Subtitles, Audio & Advanced
        bool AutoLoadSubtitles = true;
        int32_t SubtitleDelayMs = 0;
        int32_t AudioDelayMs = 0;
        int32_t DemuxerCacheMb = 150;

        // Window & UI
        bool AlwaysOnTop = false;
        bool RememberWindowSize = true;
        bool UseMicaBackdrop = true;
        bool ShowSeekBar = true;
        bool ShowControls = true;
        bool ShowPlaylistPanel = false;
        bool ShowLegacyMenuBar = false;
        int32_t WindowWidth = 960;
        int32_t WindowHeight = 540;

        // Paths
        std::wstring LastOpenDirectory;
    };

    // Portable-aware atomic JSON settings store.
    // If portable.flag exists next to the executable (or forcePortable is true),
    // reads/writes settings.json beside the executable; otherwise uses
    // %LOCALAPPDATA%\MpcWin11\settings.json.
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
