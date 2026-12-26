#include "SettingsStore.h"
#include "../core/Logger.h"

#include <Windows.h>
#include <ShlObj.h>
#include <appmodel.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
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
        UINT32 pkgLen = 0;
        const bool isPackaged = (GetCurrentPackageFullName(&pkgLen, nullptr) == ERROR_INSUFFICIENT_BUFFER);
        if (isPackaged)
        {
            m_portable = false;
            m_dataDir = winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path().c_str();
            CreateDirectoryW(m_dataDir.c_str(), nullptr);
        }
        else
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
        return LoadFromFile(m_settingsPath, m_settings);
    }

    bool SettingsStore::LoadFromFile(const std::wstring& path, AppSettings& outSettings)
    {
        std::ifstream file(path, std::ios::binary);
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
            std::wstring bakPath = path + L".bak";
            CopyFileW(path.c_str(), bakPath.c_str(), TRUE);
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "SettingsStore", L"Failed to parse settings JSON; backed up to .bak");
            return false;
        }

        AppSettings& s = outSettings;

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

        getInt("schemaVersion", s.SchemaVersion);

        // 1. Player -> General
        getBool("singleInstance", s.SingleInstance);
        getBool("rememberPosition", s.RememberPosition);
        getBool("rememberWindowSize", s.RememberWindowSize);
        getBool("autoFitWindowToVideo", s.AutoFitWindowToVideo);
        getBool("rememberPanScanZoom", s.RememberPanScanZoom);
        getBool("preventDisplaySleep", s.PreventDisplaySleep);
        getBool("highProcessPriority", s.HighProcessPriority);
        getBool("pauseWhenMinimized", s.PauseWhenMinimized);
        getBool("alwaysOnTop", s.AlwaysOnTop);
        getInt("titleBarDisplayMode", s.TitleBarDisplayMode);
        getBool("keepOpenAtEnd", s.KeepOpenAtEnd);
        getBool("assocVideo", s.AssocVideo);
        getBool("assocAudio", s.AssocAudio);
        getBool("assocPlaylists", s.AssocPlaylists);
        getBool("assocSubtitles", s.AssocSubtitles);

        // 2. Toolbar & Layout
        getBool("showControls", s.ShowControls);
        getBool("showSeekBar", s.ShowSeekBar);
        getBool("showTracksButton", s.ShowTracksButton);
        getBool("showSpeedButton", s.ShowSpeedButton);
        getBool("showVolumeSlider", s.ShowVolumeSlider);
        getBool("showPlaylistButton", s.ShowPlaylistButton);
        getBool("showFullscreenButton", s.ShowFullscreenButton);
        getBool("dockFullWidth", s.DockFullWidth);
        getInt("dockHorizontalMargin", s.DockHorizontalMargin);
        getInt("dockBottomMargin", s.DockBottomMargin);

        // 3. UI
        getString("uiLanguage", s.UiLanguage);
        getInt("themeMode", s.ThemeMode);
        getInt("backdropMode", s.BackdropMode);
        getBool("showLegacyMenuBar", s.ShowLegacyMenuBar);
        getBool("showPlaylistPanel", s.ShowPlaylistPanel);
        getBool("autoHideControls", s.AutoHideControls);
        getInt("autoHideDelaySeconds", s.AutoHideDelaySeconds);
        getBool("showSeekHoverPreview", s.ShowSeekHoverPreview);
        getBool("timeShowRemaining", s.TimeShowRemaining);
        getBool("timeAlwaysShowHours", s.TimeAlwaysShowHours);
        getBool("enableSmtc", s.EnableSmtc);
        getBool("enableTaskbarProgress", s.EnableTaskbarProgress);
        getInt("windowWidth", s.WindowWidth);
        getInt("windowHeight", s.WindowHeight);

        // 4. Mouse & Hotkeys
        getBool("singleClickPlayPause", s.SingleClickPlayPause);
        getBool("doubleClickFullscreen", s.DoubleClickFullscreen);
        getInt("middleClickAction", s.MiddleClickAction);
        getInt("mouseX1Action", s.MouseX1Action);
        getInt("mouseX2Action", s.MouseX2Action);
        getInt("wheelAction", s.WheelAction);
        getInt("ctrlWheelAction", s.CtrlWheelAction);
        getInt("shiftWheelAction", s.ShiftWheelAction);
        getInt("volumeStep", s.VolumeStep);
        getString("hotkeyOverrides", s.HotkeyOverrides);

        // 5. Web / IPC
        getBool("enableIpcServer", s.EnableIpcServer);
        getString("ipcPipeName", s.IpcPipeName);

        // 6. Playback -> General
        getBool("autoPlayOnOpen", s.AutoPlayOnOpen);
        getInt("afterPlaybackAction", s.AfterPlaybackAction);
        getDouble("defaultVolume", s.DefaultVolume);
        getBool("muted", s.Muted);
        getInt("repeatModeIndex", s.RepeatModeIndex);
        getBool("fastSeekKeyframes", s.FastSeekKeyframes);
        getInt("seekStepSmallSeconds", s.SeekStepSmallSeconds);
        getInt("seekStepSeconds", s.SeekStepSeconds);
        getInt("seekStepLargeSeconds", s.SeekStepLargeSeconds);
        getDouble("defaultPlaybackRate", s.DefaultPlaybackRate);
        getDouble("speedStep", s.SpeedStep);
        getString("preferredAudioLang", s.PreferredAudioLang);
        getString("preferredSubLang", s.PreferredSubLang);

        // 8. Output & Shaders
        getString("preferredBackend", s.PreferredBackend);
        getString("videoRenderer", s.VideoRenderer);
        getString("hardwareDecoding", s.HardwareDecoding);
        getBool("enableNvidiaVsr", s.EnableNvidiaVsr);
        getInt("nvidiaVsrScaleMode", s.NvidiaVsrScaleMode);
        getBool("enableNvidiaTrueHdr", s.EnableNvidiaTrueHdr);
        getInt("stretchMode", s.StretchMode);
        getString("videoScaler", s.VideoScaler);
        getBool("enableDeband", s.EnableDeband);
        getString("ditherDepth", s.DitherDepth);
        getString("toneMapping", s.ToneMapping);
        getBool("hdrPassthrough", s.HdrPassthrough);
        getInt("targetPeakNits", s.TargetPeakNits);
        getBool("enableGlslShaders", s.EnableGlslShaders);
        getString("activeShaderPreset", s.ActiveShaderPreset);

        // 9. Fullscreen
        getBool("launchInFullscreen", s.LaunchInFullscreen);
        getBool("exitFullscreenAtEnd", s.ExitFullscreenAtEnd);
        getBool("hideTitleBarInFullscreen", s.HideTitleBarInFullscreen);
        getInt("fullscreenMonitorIndex", s.FullscreenMonitorIndex);
        getBool("matchRefreshRateInFullscreen", s.MatchRefreshRateInFullscreen);

        // 10. Capture
        getString("screenshotFormat", s.ScreenshotFormat);
        getInt("screenshotQuality", s.ScreenshotQuality);
        getBool("screenshotIncludeSubs", s.ScreenshotIncludeSubs);
        getString("screenshotDirectory", s.ScreenshotDirectory);
        getString("screenshotTemplate", s.ScreenshotTemplate);

        // 11. Internal Filters & Audio Switcher
        getString("deinterlaceMode", s.DeinterlaceMode);
        getInt("demuxerCacheMb", s.DemuxerCacheMb);
        getInt("readAheadSeconds", s.ReadAheadSeconds);
        getString("audioOutputDevice", s.AudioOutputDevice);
        getBool("audioExclusive", s.AudioExclusive);
        getBool("audioPitchCorrection", s.AudioPitchCorrection);
        getBool("audioNormalize", s.AudioNormalize);
        getString("audioChannels", s.AudioChannels);
        getBool("audioPassthroughAc3", s.AudioPassthroughAc3);
        getBool("audioPassthroughEac3", s.AudioPassthroughEac3);
        getBool("audioPassthroughDts", s.AudioPassthroughDts);
        getBool("audioPassthroughDtsHd", s.AudioPassthroughDtsHd);
        getBool("audioPassthroughTrueHd", s.AudioPassthroughTrueHd);
        getInt("audioDelayMs", s.AudioDelayMs);
        getInt("maxVolumePercent", s.MaxVolumePercent);

        // 12. External Filters
        getString("customVideoFilter", s.CustomVideoFilter);
        getString("customAudioFilter", s.CustomAudioFilter);

        // 13. Subtitles
        getBool("autoLoadSubtitles", s.AutoLoadSubtitles);
        getString("subAutoMode", s.SubAutoMode);
        getBool("subVisibleByDefault", s.SubVisibleByDefault);
        getInt("subtitleDelayMs", s.SubtitleDelayMs);
        getString("subSearchPaths", s.SubSearchPaths);
        getString("subFontFamily", s.SubFontFamily);
        getInt("subFontSize", s.SubFontSize);
        getBool("subBold", s.SubBold);
        getInt("subBorderSize", s.SubBorderSize);
        getInt("subShadowOffset", s.SubShadowOffset);
        getInt("subVerticalPos", s.SubVerticalPos);
        getString("subAssOverride", s.SubAssOverride);
        getBool("subScaleByWindow", s.SubScaleByWindow);
        getDouble("subScaleFactor", s.SubScaleFactor);
        getBool("subFixTiming", s.SubFixTiming);
        getString("subColor", s.SubColor);
        getString("subBackColor", s.SubBackColor);
        getBool("subOpaqueBox", s.SubOpaqueBox);
        getString("subCodepage", s.SubCodepage);
        getBool("dualSubtitlesEnabled", s.DualSubtitlesEnabled);
        getString("secondarySubLang", s.SecondarySubLang);
        getString("aiTargetLanguage", s.AiTargetLanguage);
        getString("aiComputeDevice", s.AiComputeDevice);
        getBool("aiAutoGenerateOnOpen", s.AiAutoGenerateOnOpen);
        getBool("aiTranslateSubtitles", s.AiTranslateSubtitles);
        getBool("aiGenerateChapters", s.AiGenerateChapters);
        getBool("aiAutoSkipIntro", s.AiAutoSkipIntro);
        getBool("aiAutoSkipSponsor", s.AiAutoSkipSponsor);
        getBool("aiAutoSkipOutro", s.AiAutoSkipOutro);
        getBool("aiAutoSkipRecap", s.AiAutoSkipRecap);
        getBool("aiExportTranscript", s.AiExportTranscript);
        getBool("aiSaveFilesBesideMedia", s.AiSaveFilesBesideMedia);
        getString("aiTranscriptDirectory", s.AiTranscriptDirectory);
        getBool("autoCheckUpdates", s.AutoCheckUpdates);
        getBool("autoUpdateLibMpv", s.AutoUpdateLibMpv);
        getString("lastUpdateCheckDate", s.LastUpdateCheckDate);
        getString("installedLibMpvTag", s.InstalledLibMpvTag);
        getString("trackedMpcHcTag", s.TrackedMpcHcTag);

        // 14. Misc (Color)
        getInt("colorBrightness", s.ColorBrightness);
        getInt("colorContrast", s.ColorContrast);
        getInt("colorSaturation", s.ColorSaturation);
        getInt("colorGamma", s.ColorGamma);

        // 15. Advanced & Network
        getString("videoSyncMode", s.VideoSyncMode);
        getBool("enableInterpolation", s.EnableInterpolation);
        getBool("iccProfileAuto", s.IccProfileAuto);
        getBool("gpuShaderCache", s.GpuShaderCache);
        getBool("enableYtDlp", s.EnableYtDlp);
        getInt("ytDlpMaxHeight", s.YtDlpMaxHeight);
        getString("ytDlpCookiesBrowser", s.YtDlpCookiesBrowser);
        getString("ytDlpProxy", s.YtDlpProxy);

        getDouble("lastVideoZoom", s.LastVideoZoom);
        getInt("lastVideoRotate", s.LastVideoRotate);
        getString("lastAspectRatio", s.LastAspectRatio);

        getString("lastOpenDirectory", s.LastOpenDirectory);

        return true;
    }

    bool SettingsStore::Save() const
    {
        if (!m_portable)
        {
            CreateDirectoryW(m_dataDir.c_str(), nullptr);
        }
        return SaveToFile(m_settingsPath, m_settings);
    }

    bool SettingsStore::SaveToFile(const std::wstring& path, const AppSettings& s)
    {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        auto wb = [&](const char* k, bool v) { out << "  \"" << k << "\": " << (v ? "true" : "false") << ",\n"; };
        auto wi = [&](const char* k, int32_t v) { out << "  \"" << k << "\": " << v << ",\n"; };
        auto wd = [&](const char* k, double v) { out << "  \"" << k << "\": " << (std::isfinite(v) ? v : 0.0) << ",\n"; };
        auto ws = [&](const char* k, const std::wstring& v, bool last = false) {
            out << "  \"" << k << "\": \"" << EscapeJson(WideToUtf8(v)) << "\"" << (last ? "\n" : ",\n");
        };

        out << "{\n";
        wi("schemaVersion", s.SchemaVersion);
        wb("singleInstance", s.SingleInstance);
        wb("rememberPosition", s.RememberPosition);
        wb("rememberWindowSize", s.RememberWindowSize);
        wb("autoFitWindowToVideo", s.AutoFitWindowToVideo);
        wb("rememberPanScanZoom", s.RememberPanScanZoom);
        wb("preventDisplaySleep", s.PreventDisplaySleep);
        wb("highProcessPriority", s.HighProcessPriority);
        wb("pauseWhenMinimized", s.PauseWhenMinimized);
        wb("alwaysOnTop", s.AlwaysOnTop);
        wi("titleBarDisplayMode", s.TitleBarDisplayMode);
        wb("keepOpenAtEnd", s.KeepOpenAtEnd);
        wb("assocVideo", s.AssocVideo);
        wb("assocAudio", s.AssocAudio);
        wb("assocPlaylists", s.AssocPlaylists);
        wb("assocSubtitles", s.AssocSubtitles);

        wb("showControls", s.ShowControls);
        wb("showSeekBar", s.ShowSeekBar);
        wb("showTracksButton", s.ShowTracksButton);
        wb("showSpeedButton", s.ShowSpeedButton);
        wb("showVolumeSlider", s.ShowVolumeSlider);
        wb("showPlaylistButton", s.ShowPlaylistButton);
        wb("showFullscreenButton", s.ShowFullscreenButton);
        wb("dockFullWidth", s.DockFullWidth);
        wi("dockHorizontalMargin", s.DockHorizontalMargin);
        wi("dockBottomMargin", s.DockBottomMargin);

        ws("uiLanguage", s.UiLanguage);
        wi("themeMode", s.ThemeMode);
        wi("backdropMode", s.BackdropMode);
        wb("showLegacyMenuBar", s.ShowLegacyMenuBar);
        wb("showPlaylistPanel", s.ShowPlaylistPanel);
        wb("autoHideControls", s.AutoHideControls);
        wi("autoHideDelaySeconds", s.AutoHideDelaySeconds);
        wb("showSeekHoverPreview", s.ShowSeekHoverPreview);
        wb("timeShowRemaining", s.TimeShowRemaining);
        wb("timeAlwaysShowHours", s.TimeAlwaysShowHours);
        wb("enableSmtc", s.EnableSmtc);
        wb("enableTaskbarProgress", s.EnableTaskbarProgress);
        wi("windowWidth", s.WindowWidth);
        wi("windowHeight", s.WindowHeight);

        wb("singleClickPlayPause", s.SingleClickPlayPause);
        wb("doubleClickFullscreen", s.DoubleClickFullscreen);
        wi("middleClickAction", s.MiddleClickAction);
        wi("mouseX1Action", s.MouseX1Action);
        wi("mouseX2Action", s.MouseX2Action);
        wi("wheelAction", s.WheelAction);
        wi("ctrlWheelAction", s.CtrlWheelAction);
        wi("shiftWheelAction", s.ShiftWheelAction);
        wi("volumeStep", s.VolumeStep);
        ws("hotkeyOverrides", s.HotkeyOverrides);

        wb("enableIpcServer", s.EnableIpcServer);
        ws("ipcPipeName", s.IpcPipeName);

        wb("autoPlayOnOpen", s.AutoPlayOnOpen);
        wi("afterPlaybackAction", s.AfterPlaybackAction);
        wd("defaultVolume", s.DefaultVolume);
        wb("muted", s.Muted);
        wi("repeatModeIndex", s.RepeatModeIndex);
        wb("fastSeekKeyframes", s.FastSeekKeyframes);
        wi("seekStepSmallSeconds", s.SeekStepSmallSeconds);
        wi("seekStepSeconds", s.SeekStepSeconds);
        wi("seekStepLargeSeconds", s.SeekStepLargeSeconds);
        wd("defaultPlaybackRate", s.DefaultPlaybackRate);
        wd("speedStep", s.SpeedStep);
        ws("preferredAudioLang", s.PreferredAudioLang);
        ws("preferredSubLang", s.PreferredSubLang);

        ws("preferredBackend", s.PreferredBackend);
        ws("videoRenderer", s.VideoRenderer);
        ws("hardwareDecoding", s.HardwareDecoding);
        wb("enableNvidiaVsr", s.EnableNvidiaVsr);
        wi("nvidiaVsrScaleMode", s.NvidiaVsrScaleMode);
        wb("enableNvidiaTrueHdr", s.EnableNvidiaTrueHdr);
        wi("stretchMode", s.StretchMode);
        ws("videoScaler", s.VideoScaler);
        wb("enableDeband", s.EnableDeband);
        ws("ditherDepth", s.DitherDepth);
        ws("toneMapping", s.ToneMapping);
        wb("hdrPassthrough", s.HdrPassthrough);
        wi("targetPeakNits", s.TargetPeakNits);
        wb("enableGlslShaders", s.EnableGlslShaders);
        ws("activeShaderPreset", s.ActiveShaderPreset);

        wb("launchInFullscreen", s.LaunchInFullscreen);
        wb("exitFullscreenAtEnd", s.ExitFullscreenAtEnd);
        wb("hideTitleBarInFullscreen", s.HideTitleBarInFullscreen);
        wi("fullscreenMonitorIndex", s.FullscreenMonitorIndex);
        wb("matchRefreshRateInFullscreen", s.MatchRefreshRateInFullscreen);

        ws("screenshotFormat", s.ScreenshotFormat);
        wi("screenshotQuality", s.ScreenshotQuality);
        wb("screenshotIncludeSubs", s.ScreenshotIncludeSubs);
        ws("screenshotDirectory", s.ScreenshotDirectory);
        ws("screenshotTemplate", s.ScreenshotTemplate);

        ws("deinterlaceMode", s.DeinterlaceMode);
        wi("demuxerCacheMb", s.DemuxerCacheMb);
        wi("readAheadSeconds", s.ReadAheadSeconds);
        ws("audioOutputDevice", s.AudioOutputDevice);
        wb("audioExclusive", s.AudioExclusive);
        wb("audioPitchCorrection", s.AudioPitchCorrection);
        wb("audioNormalize", s.AudioNormalize);
        ws("audioChannels", s.AudioChannels);
        wb("audioPassthroughAc3", s.AudioPassthroughAc3);
        wb("audioPassthroughEac3", s.AudioPassthroughEac3);
        wb("audioPassthroughDts", s.AudioPassthroughDts);
        wb("audioPassthroughDtsHd", s.AudioPassthroughDtsHd);
        wb("audioPassthroughTrueHd", s.AudioPassthroughTrueHd);
        wi("audioDelayMs", s.AudioDelayMs);
        wi("maxVolumePercent", s.MaxVolumePercent);

        ws("customVideoFilter", s.CustomVideoFilter);
        ws("customAudioFilter", s.CustomAudioFilter);

        wb("autoLoadSubtitles", s.AutoLoadSubtitles);
        ws("subAutoMode", s.SubAutoMode);
        wb("subVisibleByDefault", s.SubVisibleByDefault);
        wi("subtitleDelayMs", s.SubtitleDelayMs);
        ws("subSearchPaths", s.SubSearchPaths);
        ws("subFontFamily", s.SubFontFamily);
        wi("subFontSize", s.SubFontSize);
        wb("subBold", s.SubBold);
        wi("subBorderSize", s.SubBorderSize);
        wi("subShadowOffset", s.SubShadowOffset);
        wi("subVerticalPos", s.SubVerticalPos);
        ws("subAssOverride", s.SubAssOverride);
        wb("subScaleByWindow", s.SubScaleByWindow);
        wd("subScaleFactor", s.SubScaleFactor);
        wb("subFixTiming", s.SubFixTiming);
        ws("subColor", s.SubColor);
        ws("subBackColor", s.SubBackColor);
        wb("subOpaqueBox", s.SubOpaqueBox);
        ws("subCodepage", s.SubCodepage);
        wb("dualSubtitlesEnabled", s.DualSubtitlesEnabled);
        ws("secondarySubLang", s.SecondarySubLang);
        ws("aiTargetLanguage", s.AiTargetLanguage);
        ws("aiComputeDevice", s.AiComputeDevice);
        wb("aiAutoGenerateOnOpen", s.AiAutoGenerateOnOpen);
        wb("aiTranslateSubtitles", s.AiTranslateSubtitles);
        wb("aiGenerateChapters", s.AiGenerateChapters);
        wb("aiAutoSkipIntro", s.AiAutoSkipIntro);
        wb("aiAutoSkipSponsor", s.AiAutoSkipSponsor);
        wb("aiAutoSkipOutro", s.AiAutoSkipOutro);
        wb("aiAutoSkipRecap", s.AiAutoSkipRecap);
        wb("aiExportTranscript", s.AiExportTranscript);
        wb("aiSaveFilesBesideMedia", s.AiSaveFilesBesideMedia);
        ws("aiTranscriptDirectory", s.AiTranscriptDirectory);
        wb("autoCheckUpdates", s.AutoCheckUpdates);
        wb("autoUpdateLibMpv", s.AutoUpdateLibMpv);
        ws("lastUpdateCheckDate", s.LastUpdateCheckDate);
        ws("installedLibMpvTag", s.InstalledLibMpvTag);
        ws("trackedMpcHcTag", s.TrackedMpcHcTag);

        wi("colorBrightness", s.ColorBrightness);
        wi("colorContrast", s.ColorContrast);
        wi("colorSaturation", s.ColorSaturation);
        wi("colorGamma", s.ColorGamma);

        ws("videoSyncMode", s.VideoSyncMode);
        wb("enableInterpolation", s.EnableInterpolation);
        wb("iccProfileAuto", s.IccProfileAuto);
        wb("gpuShaderCache", s.GpuShaderCache);
        wb("enableYtDlp", s.EnableYtDlp);
        wi("ytDlpMaxHeight", s.YtDlpMaxHeight);
        ws("ytDlpCookiesBrowser", s.YtDlpCookiesBrowser);
        ws("ytDlpProxy", s.YtDlpProxy);

        wd("lastVideoZoom", s.LastVideoZoom);
        wi("lastVideoRotate", s.LastVideoRotate);
        ws("lastAspectRatio", s.LastAspectRatio);

        ws("lastOpenDirectory", s.LastOpenDirectory, true);
        out << "}\n";

        return AtomicWriteUtf8File(path, out.str());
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
            // Erase the entry with the lowest saved timestamp (simple deterministic fallback)
            auto victim = m_positions.begin();
            for (auto it = m_positions.begin(); it != m_positions.end(); ++it)
            {
                if (it->second < victim->second) victim = it;
            }
            m_positions.erase(victim);
        }
        m_positions[key] = seconds;
    }

    void SettingsStore::ClearSavedPositions()
    {
        m_positions.clear();
        SavePositions();
    }
}
