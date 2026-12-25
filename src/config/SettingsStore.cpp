#include "SettingsStore.h"
#include "../core/Logger.h"

#include <Windows.h>
#include <ShlObj.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>
#include <unordered_map>

namespace MpcWin11::Config
{
    SettingsStore::SettingsStore(bool forcePortable)
    {
        std::wstring exeDir = GetExecutableDirectory();
        std::wstring flagPath = exeDir + L"\\portable.flag";
        m_portable = forcePortable || FileExists(flagPath);

        if (m_portable)
        {
            m_dataDir = exeDir;
        }
        else
        {
            m_dataDir = GetLocalAppDataDirectory() + L"\\MpcWin11";
            CreateDirectoryW(m_dataDir.c_str(), nullptr);
        }

        m_settingsPath = m_dataDir + L"\\settings.json";
        m_positionsPath = m_dataDir + L"\\positions.json";
    }

    bool SettingsStore::IsPortable() const
    {
        return m_portable;
    }

    std::wstring SettingsStore::GetSettingsFilePath() const
    {
        return m_settingsPath;
    }

    std::wstring SettingsStore::GetDataDirectory() const
    {
        return m_dataDir;
    }

    AppSettings& SettingsStore::Data()
    {
        return m_settings;
    }

    const AppSettings& SettingsStore::Data() const
    {
        return m_settings;
    }

    namespace
    {
        bool AtomicWriteUtf8File(const std::wstring& targetPath, const std::string& body)
        {
            const std::wstring tmpPath = targetPath + L".tmp";
            HANDLE hFile = CreateFileW(
                tmpPath.c_str(),
                GENERIC_WRITE,
                0,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (hFile == INVALID_HANDLE_VALUE)
            {
                ::MpcWin11::Core::Logger::LogWin32Error("SettingsStore", L"CreateFileW failed for " + tmpPath, GetLastError());
                return false;
            }
            DWORD written = 0;
            BOOL writeOk = body.empty() ? TRUE : WriteFile(hFile, body.data(), static_cast<DWORD>(body.size()), &written, nullptr);
            BOOL flushOk = writeOk ? FlushFileBuffers(hFile) : FALSE;
            DWORD ioErr = (!writeOk || !flushOk) ? GetLastError() : 0;
            CloseHandle(hFile);
            if (!writeOk || !flushOk || written != body.size())
            {
                ::MpcWin11::Core::Logger::LogWin32Error("SettingsStore", L"Write/Flush failed for " + tmpPath, ioErr);
                DeleteFileW(tmpPath.c_str());
                return false;
            }
            if (MoveFileExW(tmpPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0)
            {
                ::MpcWin11::Core::Logger::LogWin32Error("SettingsStore", L"MoveFileExW failed for " + targetPath, GetLastError());
                return false;
            }
            return true;
        }
    }

    std::wstring SettingsStore::GetExecutableDirectory()
    {
        std::wstring full(32768, L'\0');
        DWORD len = GetModuleFileNameW(nullptr, full.data(), static_cast<DWORD>(full.size()));
        full.resize(len);
        size_t pos = full.find_last_of(L"\\/");
        return (pos == std::wstring::npos) ? full : full.substr(0, pos);
    }

    std::wstring SettingsStore::GetLocalAppDataDirectory()
    {
        PWSTR path = nullptr;
        std::wstring result;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path)) && path)
        {
            result = path;
            CoTaskMemFree(path);
        }
        return result;
    }

    bool SettingsStore::FileExists(const std::wstring& path)
    {
        DWORD attrs = GetFileAttributesW(path.c_str());
        return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
    }

    std::string SettingsStore::WideToUtf8(const std::wstring& wide)
    {
        if (wide.empty())
        {
            return {};
        }
        int required = WideCharToMultiByte(
            CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
            nullptr, 0, nullptr, nullptr);
        if (required <= 0)
        {
            return {};
        }
        std::string utf8(static_cast<size_t>(required), '\0');
        WideCharToMultiByte(
            CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
            utf8.data(), required, nullptr, nullptr);
        return utf8;
    }

    std::wstring SettingsStore::Utf8ToWide(const std::string& utf8)
    {
        if (utf8.empty())
        {
            return {};
        }
        int required = MultiByteToWideChar(
            CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
            nullptr, 0);
        if (required <= 0)
        {
            return {};
        }
        std::wstring wide(static_cast<size_t>(required), L'\0');
        MultiByteToWideChar(
            CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
            wide.data(), required);
        return wide;
    }

    std::string SettingsStore::EscapeJson(const std::string& raw)
    {
        std::string out;
        out.reserve(raw.size() + 8);
        for (char c : raw)
        {
            switch (c)
            {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: {
                unsigned char uc = static_cast<unsigned char>(c);
                if (uc < 0x20) {
                    const char* hex = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[(uc >> 4) & 0xF];
                    out += hex[uc & 0xF];
                } else {
                    out.push_back(c);
                }
                break;
            }
            }
        }
        return out;
    }

    bool SettingsStore::Load()
    {
        std::ifstream file(m_settingsPath, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }

        std::ostringstream ss;
        ss << file.rdbuf();
        file.close();
        std::wstring wideJson = Utf8ToWide(ss.str());

        winrt::Windows::Data::Json::JsonObject root{ nullptr };
        if (!winrt::Windows::Data::Json::JsonObject::TryParse(wideJson, root) || !root)
        {
            // Preserve corrupted file as .bak without overwriting a prior good backup
            std::wstring bakPath = m_settingsPath + L".bak";
            CopyFileW(m_settingsPath.c_str(), bakPath.c_str(), TRUE);
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "SettingsStore", L"Failed to parse settings.json; backed up to .bak");
            return false;
        }

        auto getBool = [&](const char* key, bool& target) {
            winrt::hstring wk{ Utf8ToWide(key) };
            if (root.HasKey(wk))
            {
                auto v = root.GetNamedValue(wk);
                if (v.ValueType() == winrt::Windows::Data::Json::JsonValueType::Boolean)
                {
                    target = v.GetBoolean();
                }
            }
        };
        auto getInt = [&](const char* key, int32_t& target) {
            winrt::hstring wk{ Utf8ToWide(key) };
            if (root.HasKey(wk))
            {
                auto v = root.GetNamedValue(wk);
                if (v.ValueType() == winrt::Windows::Data::Json::JsonValueType::Number)
                {
                    double d = v.GetNumber();
                    if (std::isfinite(d))
                    {
                        target = static_cast<int32_t>(std::clamp(d, -2147483648.0, 2147483647.0));
                    }
                }
            }
        };
        auto getDouble = [&](const char* key, double& target) {
            winrt::hstring wk{ Utf8ToWide(key) };
            if (root.HasKey(wk))
            {
                auto v = root.GetNamedValue(wk);
                if (v.ValueType() == winrt::Windows::Data::Json::JsonValueType::Number)
                {
                    double d = v.GetNumber();
                    if (std::isfinite(d))
                    {
                        target = d;
                    }
                }
            }
        };
        auto getString = [&](const char* key, std::wstring& target) {
            winrt::hstring wk{ Utf8ToWide(key) };
            if (root.HasKey(wk))
            {
                auto v = root.GetNamedValue(wk);
                if (v.ValueType() == winrt::Windows::Data::Json::JsonValueType::String)
                {
                    target = v.GetString().c_str();
                }
            }
        };

        getInt("schemaVersion", m_settings.SchemaVersion);

        // 1. Player -> General
        getBool("singleInstance", m_settings.SingleInstance);
        getBool("rememberPosition", m_settings.RememberPosition);
        getBool("rememberWindowSize", m_settings.RememberWindowSize);
        getBool("autoFitWindowToVideo", m_settings.AutoFitWindowToVideo);
        getBool("rememberPanScanZoom", m_settings.RememberPanScanZoom);
        getBool("preventDisplaySleep", m_settings.PreventDisplaySleep);
        getBool("highProcessPriority", m_settings.HighProcessPriority);
        getBool("pauseWhenMinimized", m_settings.PauseWhenMinimized);
        getBool("alwaysOnTop", m_settings.AlwaysOnTop);
        getInt("titleBarDisplayMode", m_settings.TitleBarDisplayMode);
        getBool("keepOpenAtEnd", m_settings.KeepOpenAtEnd);

        // 2. Toolbar & Layout
        getBool("showControls", m_settings.ShowControls);
        getBool("showSeekBar", m_settings.ShowSeekBar);
        getBool("showTracksButton", m_settings.ShowTracksButton);
        getBool("showSpeedButton", m_settings.ShowSpeedButton);
        getBool("showVolumeSlider", m_settings.ShowVolumeSlider);
        getBool("showPlaylistButton", m_settings.ShowPlaylistButton);
        getBool("showFullscreenButton", m_settings.ShowFullscreenButton);
        getBool("dockFullWidth", m_settings.DockFullWidth);
        getInt("dockHorizontalMargin", m_settings.DockHorizontalMargin);
        getInt("dockBottomMargin", m_settings.DockBottomMargin);

        // 3. UI
        getString("uiLanguage", m_settings.UiLanguage);
        getInt("themeMode", m_settings.ThemeMode);
        getInt("backdropMode", m_settings.BackdropMode);
        getBool("showLegacyMenuBar", m_settings.ShowLegacyMenuBar);
        getBool("showPlaylistPanel", m_settings.ShowPlaylistPanel);
        getBool("autoHideControls", m_settings.AutoHideControls);
        getInt("autoHideDelaySeconds", m_settings.AutoHideDelaySeconds);
        getBool("showSeekHoverPreview", m_settings.ShowSeekHoverPreview);
        getBool("timeShowRemaining", m_settings.TimeShowRemaining);
        getBool("timeAlwaysShowHours", m_settings.TimeAlwaysShowHours);
        getBool("enableSmtc", m_settings.EnableSmtc);
        getBool("enableTaskbarProgress", m_settings.EnableTaskbarProgress);
        getInt("windowWidth", m_settings.WindowWidth);
        getInt("windowHeight", m_settings.WindowHeight);

        // 4. Mouse
        getBool("singleClickPlayPause", m_settings.SingleClickPlayPause);
        getBool("doubleClickFullscreen", m_settings.DoubleClickFullscreen);
        getInt("middleClickAction", m_settings.MiddleClickAction);
        getInt("wheelAction", m_settings.WheelAction);
        getInt("ctrlWheelAction", m_settings.CtrlWheelAction);
        getInt("volumeStep", m_settings.VolumeStep);

        // 5. Web / IPC
        getBool("enableIpcServer", m_settings.EnableIpcServer);
        getString("ipcPipeName", m_settings.IpcPipeName);

        // 6. Playback -> General
        getBool("autoPlayOnOpen", m_settings.AutoPlayOnOpen);
        getDouble("defaultVolume", m_settings.DefaultVolume);
        getBool("muted", m_settings.Muted);
        getInt("repeatModeIndex", m_settings.RepeatModeIndex);
        getBool("fastSeekKeyframes", m_settings.FastSeekKeyframes);
        getInt("seekStepSmallSeconds", m_settings.SeekStepSmallSeconds);
        getInt("seekStepSeconds", m_settings.SeekStepSeconds);
        getInt("seekStepLargeSeconds", m_settings.SeekStepLargeSeconds);
        getDouble("defaultPlaybackRate", m_settings.DefaultPlaybackRate);
        getDouble("speedStep", m_settings.SpeedStep);
        getString("preferredAudioLang", m_settings.PreferredAudioLang);
        getString("preferredSubLang", m_settings.PreferredSubLang);

        // 8. Output & Shaders
        getString("preferredBackend", m_settings.PreferredBackend);
        getString("videoRenderer", m_settings.VideoRenderer);
        getString("hardwareDecoding", m_settings.HardwareDecoding);
        getBool("enableNvidiaVsr", m_settings.EnableNvidiaVsr);
        getInt("nvidiaVsrScaleMode", m_settings.NvidiaVsrScaleMode);
        getBool("enableNvidiaTrueHdr", m_settings.EnableNvidiaTrueHdr);
        getInt("stretchMode", m_settings.StretchMode);
        getString("videoScaler", m_settings.VideoScaler);
        getBool("enableDeband", m_settings.EnableDeband);
        getString("ditherDepth", m_settings.DitherDepth);
        getString("toneMapping", m_settings.ToneMapping);
        getBool("enableGlslShaders", m_settings.EnableGlslShaders);
        getString("activeShaderPreset", m_settings.ActiveShaderPreset);

        // 9. Fullscreen
        getBool("launchInFullscreen", m_settings.LaunchInFullscreen);
        getBool("exitFullscreenAtEnd", m_settings.ExitFullscreenAtEnd);
        getBool("hideTitleBarInFullscreen", m_settings.HideTitleBarInFullscreen);

        // 10. Capture
        getString("screenshotFormat", m_settings.ScreenshotFormat);
        getInt("screenshotQuality", m_settings.ScreenshotQuality);
        getBool("screenshotIncludeSubs", m_settings.ScreenshotIncludeSubs);
        getString("screenshotDirectory", m_settings.ScreenshotDirectory);

        // 11. Internal Filters & Audio Switcher
        getString("deinterlaceMode", m_settings.DeinterlaceMode);
        getInt("demuxerCacheMb", m_settings.DemuxerCacheMb);
        getInt("readAheadSeconds", m_settings.ReadAheadSeconds);
        getBool("audioExclusive", m_settings.AudioExclusive);
        getBool("audioPitchCorrection", m_settings.AudioPitchCorrection);
        getBool("audioNormalize", m_settings.AudioNormalize);
        getString("audioChannels", m_settings.AudioChannels);
        getInt("audioDelayMs", m_settings.AudioDelayMs);
        getInt("maxVolumePercent", m_settings.MaxVolumePercent);

        // 12. External Filters
        getString("customVideoFilter", m_settings.CustomVideoFilter);
        getString("customAudioFilter", m_settings.CustomAudioFilter);

        // 13. Subtitles
        getBool("autoLoadSubtitles", m_settings.AutoLoadSubtitles);
        getString("subAutoMode", m_settings.SubAutoMode);
        getBool("subVisibleByDefault", m_settings.SubVisibleByDefault);
        getInt("subtitleDelayMs", m_settings.SubtitleDelayMs);
        getString("subSearchPaths", m_settings.SubSearchPaths);
        getString("subFontFamily", m_settings.SubFontFamily);
        getInt("subFontSize", m_settings.SubFontSize);
        getBool("subBold", m_settings.SubBold);
        getInt("subBorderSize", m_settings.SubBorderSize);
        getInt("subShadowOffset", m_settings.SubShadowOffset);
        getInt("subVerticalPos", m_settings.SubVerticalPos);
        getString("subAssOverride", m_settings.SubAssOverride);
        getBool("subScaleByWindow", m_settings.SubScaleByWindow);
        getDouble("subScaleFactor", m_settings.SubScaleFactor);
        getBool("subFixTiming", m_settings.SubFixTiming);
        getString("aiTargetLanguage", m_settings.AiTargetLanguage);
        getString("aiComputeDevice", m_settings.AiComputeDevice);
        getBool("aiAutoGenerateOnOpen", m_settings.AiAutoGenerateOnOpen);
        getBool("aiTranslateSubtitles", m_settings.AiTranslateSubtitles);
        getBool("aiGenerateChapters", m_settings.AiGenerateChapters);
        getBool("aiAutoSkipIntro", m_settings.AiAutoSkipIntro);
        getBool("aiAutoSkipSponsor", m_settings.AiAutoSkipSponsor);
        getBool("aiAutoSkipOutro", m_settings.AiAutoSkipOutro);
        getBool("aiAutoSkipRecap", m_settings.AiAutoSkipRecap);
        getBool("aiExportTranscript", m_settings.AiExportTranscript);
        getBool("aiSaveFilesBesideMedia", m_settings.AiSaveFilesBesideMedia);
        getString("aiTranscriptDirectory", m_settings.AiTranscriptDirectory);
        getBool("autoCheckUpdates", m_settings.AutoCheckUpdates);
        getBool("autoUpdateLibMpv", m_settings.AutoUpdateLibMpv);
        getString("lastUpdateCheckDate", m_settings.LastUpdateCheckDate);
        getString("installedLibMpvTag", m_settings.InstalledLibMpvTag);
        getString("trackedMpcHcTag", m_settings.TrackedMpcHcTag);

        // 14. Misc (Color)
        getInt("colorBrightness", m_settings.ColorBrightness);
        getInt("colorContrast", m_settings.ColorContrast);
        getInt("colorSaturation", m_settings.ColorSaturation);
        getInt("colorGamma", m_settings.ColorGamma);

        // 15. Advanced
        getString("videoSyncMode", m_settings.VideoSyncMode);
        getBool("enableInterpolation", m_settings.EnableInterpolation);
        getBool("iccProfileAuto", m_settings.IccProfileAuto);
        getBool("gpuShaderCache", m_settings.GpuShaderCache);

        getDouble("lastVideoZoom", m_settings.LastVideoZoom);
        getInt("lastVideoRotate", m_settings.LastVideoRotate);
        getString("lastAspectRatio", m_settings.LastAspectRatio);

        getString("lastOpenDirectory", m_settings.LastOpenDirectory);

        return true;
    }

    bool SettingsStore::Save() const
    {
        if (!m_portable)
        {
            CreateDirectoryW(m_dataDir.c_str(), nullptr);
        }

        std::ostringstream out;
        out.imbue(std::locale::classic());
        auto wb = [&](const char* k, bool v) { out << "  \"" << k << "\": " << (v ? "true" : "false") << ",\n"; };
        auto wi = [&](const char* k, int32_t v) { out << "  \"" << k << "\": " << v << ",\n"; };
        auto wd = [&](const char* k, double v) { out << "  \"" << k << "\": " << (std::isfinite(v) ? v : 0.0) << ",\n"; };
        auto ws = [&](const char* k, const std::wstring& v, bool last = false) {
            out << "  \"" << k << "\": \"" << EscapeJson(WideToUtf8(v)) << "\"" << (last ? "\n" : ",\n");
        };

        out << "{\n";
        wi("schemaVersion", m_settings.SchemaVersion);
        wb("singleInstance", m_settings.SingleInstance);
        wb("rememberPosition", m_settings.RememberPosition);
        wb("rememberWindowSize", m_settings.RememberWindowSize);
        wb("autoFitWindowToVideo", m_settings.AutoFitWindowToVideo);
        wb("rememberPanScanZoom", m_settings.RememberPanScanZoom);
        wb("preventDisplaySleep", m_settings.PreventDisplaySleep);
        wb("highProcessPriority", m_settings.HighProcessPriority);
        wb("pauseWhenMinimized", m_settings.PauseWhenMinimized);
        wb("alwaysOnTop", m_settings.AlwaysOnTop);
        wi("titleBarDisplayMode", m_settings.TitleBarDisplayMode);
        wb("keepOpenAtEnd", m_settings.KeepOpenAtEnd);

        wb("showControls", m_settings.ShowControls);
        wb("showSeekBar", m_settings.ShowSeekBar);
        wb("showTracksButton", m_settings.ShowTracksButton);
        wb("showSpeedButton", m_settings.ShowSpeedButton);
        wb("showVolumeSlider", m_settings.ShowVolumeSlider);
        wb("showPlaylistButton", m_settings.ShowPlaylistButton);
        wb("showFullscreenButton", m_settings.ShowFullscreenButton);
        wb("dockFullWidth", m_settings.DockFullWidth);
        wi("dockHorizontalMargin", m_settings.DockHorizontalMargin);
        wi("dockBottomMargin", m_settings.DockBottomMargin);

        ws("uiLanguage", m_settings.UiLanguage);
        wi("themeMode", m_settings.ThemeMode);
        wi("backdropMode", m_settings.BackdropMode);
        wb("showLegacyMenuBar", m_settings.ShowLegacyMenuBar);
        wb("showPlaylistPanel", m_settings.ShowPlaylistPanel);
        wb("autoHideControls", m_settings.AutoHideControls);
        wi("autoHideDelaySeconds", m_settings.AutoHideDelaySeconds);
        wb("showSeekHoverPreview", m_settings.ShowSeekHoverPreview);
        wb("timeShowRemaining", m_settings.TimeShowRemaining);
        wb("timeAlwaysShowHours", m_settings.TimeAlwaysShowHours);
        wb("enableSmtc", m_settings.EnableSmtc);
        wb("enableTaskbarProgress", m_settings.EnableTaskbarProgress);
        wi("windowWidth", m_settings.WindowWidth);
        wi("windowHeight", m_settings.WindowHeight);

        wb("singleClickPlayPause", m_settings.SingleClickPlayPause);
        wb("doubleClickFullscreen", m_settings.DoubleClickFullscreen);
        wi("middleClickAction", m_settings.MiddleClickAction);
        wi("wheelAction", m_settings.WheelAction);
        wi("ctrlWheelAction", m_settings.CtrlWheelAction);
        wi("volumeStep", m_settings.VolumeStep);

        wb("enableIpcServer", m_settings.EnableIpcServer);
        ws("ipcPipeName", m_settings.IpcPipeName);

        wb("autoPlayOnOpen", m_settings.AutoPlayOnOpen);
        wd("defaultVolume", m_settings.DefaultVolume);
        wb("muted", m_settings.Muted);
        wi("repeatModeIndex", m_settings.RepeatModeIndex);
        wb("fastSeekKeyframes", m_settings.FastSeekKeyframes);
        wi("seekStepSmallSeconds", m_settings.SeekStepSmallSeconds);
        wi("seekStepSeconds", m_settings.SeekStepSeconds);
        wi("seekStepLargeSeconds", m_settings.SeekStepLargeSeconds);
        wd("defaultPlaybackRate", m_settings.DefaultPlaybackRate);
        wd("speedStep", m_settings.SpeedStep);
        ws("preferredAudioLang", m_settings.PreferredAudioLang);
        ws("preferredSubLang", m_settings.PreferredSubLang);

        ws("preferredBackend", m_settings.PreferredBackend);
        ws("videoRenderer", m_settings.VideoRenderer);
        ws("hardwareDecoding", m_settings.HardwareDecoding);
        wb("enableNvidiaVsr", m_settings.EnableNvidiaVsr);
        wi("nvidiaVsrScaleMode", m_settings.NvidiaVsrScaleMode);
        wb("enableNvidiaTrueHdr", m_settings.EnableNvidiaTrueHdr);
        wi("stretchMode", m_settings.StretchMode);
        ws("videoScaler", m_settings.VideoScaler);
        wb("enableDeband", m_settings.EnableDeband);
        ws("ditherDepth", m_settings.DitherDepth);
        ws("toneMapping", m_settings.ToneMapping);
        wb("enableGlslShaders", m_settings.EnableGlslShaders);
        ws("activeShaderPreset", m_settings.ActiveShaderPreset);

        wb("launchInFullscreen", m_settings.LaunchInFullscreen);
        wb("exitFullscreenAtEnd", m_settings.ExitFullscreenAtEnd);
        wb("hideTitleBarInFullscreen", m_settings.HideTitleBarInFullscreen);

        ws("screenshotFormat", m_settings.ScreenshotFormat);
        wi("screenshotQuality", m_settings.ScreenshotQuality);
        wb("screenshotIncludeSubs", m_settings.ScreenshotIncludeSubs);
        ws("screenshotDirectory", m_settings.ScreenshotDirectory);

        ws("deinterlaceMode", m_settings.DeinterlaceMode);
        wi("demuxerCacheMb", m_settings.DemuxerCacheMb);
        wi("readAheadSeconds", m_settings.ReadAheadSeconds);
        wb("audioExclusive", m_settings.AudioExclusive);
        wb("audioPitchCorrection", m_settings.AudioPitchCorrection);
        wb("audioNormalize", m_settings.AudioNormalize);
        ws("audioChannels", m_settings.AudioChannels);
        wi("audioDelayMs", m_settings.AudioDelayMs);
        wi("maxVolumePercent", m_settings.MaxVolumePercent);

        ws("customVideoFilter", m_settings.CustomVideoFilter);
        ws("customAudioFilter", m_settings.CustomAudioFilter);

        wb("autoLoadSubtitles", m_settings.AutoLoadSubtitles);
        ws("subAutoMode", m_settings.SubAutoMode);
        wb("subVisibleByDefault", m_settings.SubVisibleByDefault);
        wi("subtitleDelayMs", m_settings.SubtitleDelayMs);
        ws("subSearchPaths", m_settings.SubSearchPaths);
        ws("subFontFamily", m_settings.SubFontFamily);
        wi("subFontSize", m_settings.SubFontSize);
        wb("subBold", m_settings.SubBold);
        wi("subBorderSize", m_settings.SubBorderSize);
        wi("subShadowOffset", m_settings.SubShadowOffset);
        wi("subVerticalPos", m_settings.SubVerticalPos);
        ws("subAssOverride", m_settings.SubAssOverride);
        wb("subScaleByWindow", m_settings.SubScaleByWindow);
        wd("subScaleFactor", m_settings.SubScaleFactor);
        wb("subFixTiming", m_settings.SubFixTiming);
        ws("aiTargetLanguage", m_settings.AiTargetLanguage);
        ws("aiComputeDevice", m_settings.AiComputeDevice);
        wb("aiAutoGenerateOnOpen", m_settings.AiAutoGenerateOnOpen);
        wb("aiTranslateSubtitles", m_settings.AiTranslateSubtitles);
        wb("aiGenerateChapters", m_settings.AiGenerateChapters);
        wb("aiAutoSkipIntro", m_settings.AiAutoSkipIntro);
        wb("aiAutoSkipSponsor", m_settings.AiAutoSkipSponsor);
        wb("aiAutoSkipOutro", m_settings.AiAutoSkipOutro);
        wb("aiAutoSkipRecap", m_settings.AiAutoSkipRecap);
        wb("aiExportTranscript", m_settings.AiExportTranscript);
        wb("aiSaveFilesBesideMedia", m_settings.AiSaveFilesBesideMedia);
        ws("aiTranscriptDirectory", m_settings.AiTranscriptDirectory);
        wb("autoCheckUpdates", m_settings.AutoCheckUpdates);
        wb("autoUpdateLibMpv", m_settings.AutoUpdateLibMpv);
        ws("lastUpdateCheckDate", m_settings.LastUpdateCheckDate);
        ws("installedLibMpvTag", m_settings.InstalledLibMpvTag);
        ws("trackedMpcHcTag", m_settings.TrackedMpcHcTag);

        wi("colorBrightness", m_settings.ColorBrightness);
        wi("colorContrast", m_settings.ColorContrast);
        wi("colorSaturation", m_settings.ColorSaturation);
        wi("colorGamma", m_settings.ColorGamma);

        ws("videoSyncMode", m_settings.VideoSyncMode);
        wb("enableInterpolation", m_settings.EnableInterpolation);
        wb("iccProfileAuto", m_settings.IccProfileAuto);
        wb("gpuShaderCache", m_settings.GpuShaderCache);

        wd("lastVideoZoom", m_settings.LastVideoZoom);
        wi("lastVideoRotate", m_settings.LastVideoRotate);
        ws("lastAspectRatio", m_settings.LastAspectRatio);

        ws("lastOpenDirectory", m_settings.LastOpenDirectory, true);
        out << "}\n";

        return AtomicWriteUtf8File(m_settingsPath, out.str());
    }

    bool SettingsStore::LoadPositions()
    {
        m_positions.clear();
        std::ifstream file(m_positionsPath, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }
        std::ostringstream ss;
        ss << file.rdbuf();
        file.close();

        winrt::Windows::Data::Json::JsonObject root{ nullptr };
        if (!winrt::Windows::Data::Json::JsonObject::TryParse(Utf8ToWide(ss.str()), root) || !root)
        {
            CopyFileW(m_positionsPath.c_str(), (m_positionsPath + L".bak").c_str(), TRUE);
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "SettingsStore", L"Failed to parse positions.json; backed up to .bak");
            return false;
        }
        for (auto const& pair : root)
        {
            if (pair.Value().ValueType() == winrt::Windows::Data::Json::JsonValueType::Number)
            {
                double secs = pair.Value().GetNumber();
                std::wstring key{ pair.Key().c_str() };
                if (!key.empty() && secs >= 1.0)
                {
                    m_positions[NormalizePathKey(key)] = secs;
                }
            }
        }
        return true;
    }

    bool SettingsStore::SavePositions() const
    {
        if (!m_portable)
        {
            CreateDirectoryW(m_dataDir.c_str(), nullptr);
        }

        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << "{\n";
        size_t i = 0;
        const size_t total = m_positions.size();
        for (auto const& [path, secs] : m_positions)
        {
            out << "  \"" << EscapeJson(WideToUtf8(path)) << "\": " << secs;
            if (++i < total) out << ",";
            out << "\n";
        }
        out << "}\n";

        return AtomicWriteUtf8File(m_positionsPath, out.str());
    }

    std::wstring SettingsStore::NormalizePathKey(const std::wstring& path)
    {
        if (path.empty()) return {};
        if (path.find(L"://") != std::wstring::npos)
        {
            return path;
        }
        std::wstring out = path;
        std::error_code ec;
        auto canon = std::filesystem::weakly_canonical(std::filesystem::path(path), ec);
        if (!ec && !canon.empty())
        {
            out = canon.wstring();
        }
        std::replace(out.begin(), out.end(), L'/', L'\\');
        for (auto& ch : out)
        {
            ch = static_cast<wchar_t>(std::towlower(ch));
        }
        return out;
    }

    double SettingsStore::GetSavedPosition(const std::wstring& path) const
    {
        if (path.empty()) return 0.0;
        std::wstring key = NormalizePathKey(path);
        auto it = m_positions.find(key);
        return (it != m_positions.end()) ? it->second : 0.0;
    }

    void SettingsStore::SetSavedPosition(const std::wstring& path, double seconds, double duration)
    {
        if (path.empty() || !std::isfinite(seconds)) return;
        std::wstring key = NormalizePathKey(path);
        const bool finished = (duration > 3.0) && (seconds >= duration - 3.0 || (seconds / duration) >= 0.985);
        if (finished)
        {
            m_positions.erase(key);
            return;
        }
        // Never wipe an existing saved position just because playback reported < 1.0s
        // during startup, seek settling, or quick close before resume landed.
        if (seconds < 1.0)
        {
            return;
        }
        if (m_positions.size() >= 200 && m_positions.find(key) == m_positions.end())
        {
            m_positions.erase(m_positions.begin());
        }
        m_positions[key] = seconds;
    }

    void SettingsStore::ClearSavedPositions()
    {
        m_positions.clear();
        SavePositions();
    }
}
