#include "MpvBackend.h"
#include "../config/SettingsStore.h"
#include "../core/Localization.h"
#include "../core/Logger.h"

#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <iomanip>
#include <locale>
#include <sstream>
#include <vector>

#ifdef MPC_HAS_LIBMPV
#include <d3d11.h>
#include <dxgi1_2.h>
#include <microsoft.ui.xaml.media.dxinterop.h>
#include <mpv/client.h>
#pragma comment(lib, "dxgi.lib")
#endif

namespace MpcWin11::Playback
{
    namespace
    {
        bool DetectNvidiaAdapter()
        {
#ifdef MPC_HAS_LIBMPV
            IDXGIFactory1* factory = nullptr;
            if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory)
            {
                return false;
            }
            bool found = false;
            for (UINT i = 0; ; ++i)
            {
                IDXGIAdapter1* adapter = nullptr;
                if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND)
                {
                    break;
                }
                if (adapter)
                {
                    DXGI_ADAPTER_DESC1 desc{};
                    if (SUCCEEDED(adapter->GetDesc1(&desc)) && desc.VendorId == 0x10DE)
                    {
                        std::wstring name(desc.Description);
                        for (auto& ch : name) ch = static_cast<wchar_t>(towlower(ch));
                        // Exclude pre-RTX / non-VSR NVIDIA GPUs (Pascal/Maxwell/Kepler/GTX 16xx/MX)
                        const bool isLegacy =
                            name.find(L"gtx 10") != std::wstring::npos ||
                            name.find(L"gtx 16") != std::wstring::npos ||
                            name.find(L"gtx 9") != std::wstring::npos ||
                            name.find(L"gtx 7") != std::wstring::npos ||
                            name.find(L"gtx 6") != std::wstring::npos ||
                            name.find(L"gt ") != std::wstring::npos ||
                            name.find(L"mx") != std::wstring::npos ||
                            name.find(L"quadro p") != std::wstring::npos ||
                            name.find(L"quadro m") != std::wstring::npos ||
                            name.find(L"quadro k") != std::wstring::npos;
                        if (!isLegacy)
                        {
                            found = true;
                        }
                    }
                    adapter->Release();
                }
                if (found) break;
            }
            factory->Release();
            return found;
#else
            return false;
#endif
        }
    }

    MpvBackend::MpvBackend()
        : m_hasNvidiaGpu(DetectNvidiaAdapter())
    {
    }

    MpvBackend::~MpvBackend()
    {
        Shutdown();
    }

    std::wstring MpvBackend::Name() const
    {
        return L"libmpv (gpu-next D3D11)";
    }

    bool MpvBackend::IsAvailable() const
    {
#ifdef MPC_HAS_LIBMPV
        return true;
#else
        return false;
#endif
    }

    void MpvBackend::SetNvidiaVsrEnabled(bool enabled)
    {
#ifdef MPC_HAS_LIBMPV
        std::lock_guard<std::mutex> lock(m_mutex);
        m_vsrEnabled = enabled;
        if (!m_mpv)
        {
            return;
        }
        // Always cleanly remove any prior @vsr filter first without touching custom user filters
        const char* rmVsr[] = { "no-osd", "vf", "remove", "@vsr", nullptr };
        mpv_command(m_mpv, rmVsr);
        if (!enabled || !m_hasNvidiaGpu)
        {
            std::string hw = m_userHwdec.empty() ? "auto-safe" : WideToUtf8(m_userHwdec);
            mpv_set_property_string(m_mpv, "hwdec", hw.c_str());
            return;
        }

        // Native NVIDIA RTX Video Super Resolution via Direct3D 11 video processor (d3d11vpp)
        mpv_set_property_string(m_mpv, "hwdec", "d3d11va");

        int64_t w = 0, h = 0;
        mpv_get_property(m_mpv, "video-params/w", MPV_FORMAT_INT64, &w);
        mpv_get_property(m_mpv, "video-params/h", MPV_FORMAT_INT64, &h);

        if (w >= 3840 || h >= 2160)
        {
            // Already 4K+: bypass VSR (NVIDIA VSR hard ceiling is 3840x2160)
            return;
        }

        double scale = 2.0;
        if (w > 0 && h > 0)
        {
            // Compute clean scale factor within NVIDIA's 4K ceiling (3840x2160)
            double maxScaleW = 3840.0 / static_cast<double>(w);
            double maxScaleH = 2160.0 / static_cast<double>(h);
            double ceiling = (maxScaleW < maxScaleH) ? maxScaleW : maxScaleH;

            if (m_vsrScaleMode == 1)
            {
                scale = (1.5 < ceiling) ? 1.5 : ceiling;
            }
            else if (m_vsrScaleMode == 2)
            {
                scale = (2.0 < ceiling) ? 2.0 : ceiling;
            }
            else
            {
                double targetW = static_cast<double>(m_viewWidth > 0 ? m_viewWidth : 1920);
                double targetH = static_cast<double>(m_viewHeight > 0 ? m_viewHeight : 1080);
                double fitScale = (targetW / static_cast<double>(w) > targetH / static_cast<double>(h))
                    ? (targetW / static_cast<double>(w))
                    : (targetH / static_cast<double>(h));
                if (fitScale < 1.5) fitScale = 1.5;
                if (fitScale > 2.0) fitScale = 2.0;
                scale = (fitScale < ceiling) ? fitScale : ceiling;
            }
            if (scale <= 1.05)
            {
                return;
            }
        }

        auto fmtFixed = [](double val, int prec) -> std::string
        {
            std::ostringstream oss;
            oss.imbue(std::locale::classic());
            oss << std::fixed << std::setprecision(prec) << val;
            return oss.str();
        };
        std::string spec;
        if (m_trueHdrEnabled)
        {
            spec = "@vsr:d3d11vpp=scale=" + fmtFixed(scale, 2) + ":scaling-mode=nvidia:nvidia-true-hdr=yes:format=bgra";
        }
        else
        {
            spec = "@vsr:d3d11vpp=scale=" + fmtFixed(scale, 2) + ":scaling-mode=nvidia:format=bgra";
        }
        const char* addVsr[] = { "no-osd", "vf", "add", spec.c_str(), nullptr };
        int rc = mpv_command(m_mpv, addVsr);
        if (rc < 0)
        {
            ::MpcWin11::Core::Logger::LogUtf8(::MpcWin11::Core::LogLevel::Warn, "MpvBackend",
                std::string("Failed to enable VSR filter: ") + mpv_error_string(rc));
        }
#else
        (void)enabled;
#endif
    }

    void MpvBackend::SetNvidiaTrueHdrEnabled(bool enabled)
    {
        bool vsr = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_trueHdrEnabled = enabled;
            vsr = m_vsrEnabled;
        }
        if (vsr)
        {
            SetNvidiaVsrEnabled(true);
        }
    }

    void MpvBackend::SetDisplayFps(double fps)
    {
#ifdef MPC_HAS_LIBMPV
        if (!std::isfinite(fps) || fps <= 0.0)
        {
            return;
        }

        fps = std::clamp(fps, 1.0, 1000.0);
        m_displayFps.store(fps);

        if (!m_mpv)
        {
            return;
        }

        std::ostringstream fpsOss;
        fpsOss.imbue(std::locale::classic());
        fpsOss << std::fixed << std::setprecision(3) << fps;
        const std::string fpsText = fpsOss.str();
        if (mpv_set_property_string(m_mpv, "display-fps-override", fpsText.c_str()) < 0)
        {
            mpv_set_property_string(m_mpv, "override-display-fps", fpsText.c_str());
        }
#else
        (void)fps;
#endif
    }

    void MpvBackend::ApplyAppSettings(const ::MpcWin11::Config::AppSettings& s)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;

        auto setStr = [&](const char* prop, const std::wstring& val)
        {
            if (!val.empty())
            {
                std::string u8 = WideToUtf8(val);
                mpv_set_property_string(m_mpv, prop, u8.c_str());
            }
        };
        auto setBool = [&](const char* prop, bool val)
        {
            mpv_set_property_string(m_mpv, prop, val ? "yes" : "no");
        };
        auto setInt = [&](const char* prop, int64_t val)
        {
            mpv_set_property_async(m_mpv, 0, prop, MPV_FORMAT_INT64, &val);
        };
        auto setDbl = [&](const char* prop, double val)
        {
            mpv_set_property_async(m_mpv, 0, prop, MPV_FORMAT_DOUBLE, &val);
        };

        // Playback & Languages
        setBool("keep-open", s.KeepOpenAtEnd);
        setStr("alang", s.PreferredAudioLang);
        setStr("slang", s.PreferredSubLang);

        // Video Output & Processing
        const bool useVsr = s.EnableNvidiaVsr && m_hasNvidiaGpu;
        setStr("hwdec", useVsr ? L"d3d11va" : (s.HardwareDecoding.empty() ? L"auto-safe" : s.HardwareDecoding));
        setStr("scale", s.VideoScaler);
        setBool("deband", s.EnableDeband);
        setStr("dither-depth", s.DitherDepth);
        setStr("tone-mapping", s.ToneMapping);
        setBool("target-colorspace-hint", s.HdrPassthrough);
        if (s.TargetPeakNits > 0)
        {
            std::string peak = std::to_string(std::clamp(s.TargetPeakNits, 100, 2000));
            mpv_set_property_string(m_mpv, "target-peak", peak.c_str());
        }
        else
        {
            mpv_set_property_string(m_mpv, "target-peak", "auto");
        }
        setStr("deinterlace", s.DeinterlaceMode);

        // Shaders
        if (s.EnableGlslShaders && !s.ActiveShaderPreset.empty())
        {
            setStr("glsl-shaders", s.ActiveShaderPreset);
        }
        else
        {
            mpv_set_property_string(m_mpv, "glsl-shaders", "");
        }

        // Video Stretch / Crop mode (0=Fit, 1=Crop, 2=Stretch)
        if (s.StretchMode == 1)
        {
            mpv_set_property_string(m_mpv, "keepaspect", "yes");
            mpv_set_property_string(m_mpv, "panscan", "1.0");
        }
        else if (s.StretchMode == 2)
        {
            mpv_set_property_string(m_mpv, "keepaspect", "no");
            mpv_set_property_string(m_mpv, "panscan", "0.0");
        }
        else
        {
            mpv_set_property_string(m_mpv, "keepaspect", "yes");
            mpv_set_property_string(m_mpv, "panscan", "0.0");
        }

        // Screenshot options
        setStr("screenshot-format", s.ScreenshotFormat);
        int64_t shotQ = std::clamp(s.ScreenshotQuality, 1, 100);
        setInt("screenshot-jpeg-quality", shotQ);
        setInt("screenshot-webp-quality", shotQ);

        // Demuxer / Cache
        std::string cacheBytes = std::to_string(std::clamp(s.DemuxerCacheMb, 16, 2048)) + "MiB";
        mpv_set_property_string(m_mpv, "demuxer-max-bytes", cacheBytes.c_str());
        setDbl("demuxer-readahead-secs", static_cast<double>(std::clamp(s.ReadAheadSeconds, 1, 600)));

        // Audio Switcher & Bitstream Passthrough
        if (!s.AudioOutputDevice.empty())
        {
            setStr("audio-device", s.AudioOutputDevice);
        }
        else
        {
            mpv_set_property_string(m_mpv, "audio-device", "auto");
        }
        setBool("audio-exclusive", s.AudioExclusive);
        setBool("audio-pitch-correction", s.AudioPitchCorrection);
        setStr("audio-channels", s.AudioChannels);
        {
            std::string spdif;
            auto appendCodec = [&](bool on, const char* name) {
                if (!on) return;
                if (!spdif.empty()) spdif += ",";
                spdif += name;
            };
            appendCodec(s.AudioPassthroughAc3, "ac3");
            appendCodec(s.AudioPassthroughEac3, "eac3");
            appendCodec(s.AudioPassthroughDts, "dts");
            appendCodec(s.AudioPassthroughDtsHd, "dts-hd");
            appendCodec(s.AudioPassthroughTrueHd, "truehd");
            mpv_set_property_string(m_mpv, "audio-spdif", spdif.c_str());
        }
        setDbl("volume-max", static_cast<double>(std::clamp(s.MaxVolumePercent, 100, 200)));
        SetAudioDelayMs(s.AudioDelayMs);

        // Audio Filters (Normalize + Custom, reject control chars)
        std::string afChain;
        if (s.AudioNormalize) afChain = "lavfi=[dynaudnorm]";
        if (!s.CustomAudioFilter.empty() && s.CustomAudioFilter.find_first_of(L"\r\n\t") == std::wstring::npos)
        {
            if (!afChain.empty()) afChain += ",";
            afChain += WideToUtf8(s.CustomAudioFilter);
        }
        mpv_set_property_string(m_mpv, "af", afChain.c_str());

        // Subtitles (General, Default Style, Misc)
        setStr("sub-auto", s.AutoLoadSubtitles ? s.SubAutoMode : L"no");
        setBool("sub-visibility", s.SubVisibleByDefault);
        SetSubtitleDelayMs(s.SubtitleDelayMs);
        setStr("sub-file-paths", s.SubSearchPaths);
        setStr("sub-font", s.SubFontFamily);
        setInt("sub-font-size", std::clamp(s.SubFontSize, 16, 120));
        setBool("sub-bold", s.SubBold);
        setInt("sub-border-size", std::clamp(s.SubBorderSize, 0, 10));
        setInt("sub-shadow-offset", std::clamp(s.SubShadowOffset, 0, 10));
        setInt("sub-pos", std::clamp(s.SubVerticalPos, 0, 100));
        setStr("sub-ass-override", s.SubAssOverride);
        setBool("sub-scale-by-window", s.SubScaleByWindow);
        setDbl("sub-scale", std::clamp(s.SubScaleFactor, 0.25, 3.0));
        setBool("sub-fix-timing", s.SubFixTiming);
        if (!s.SubColor.empty()) setStr("sub-color", s.SubColor);
        if (!s.SubBackColor.empty()) setStr("sub-back-color", s.SubBackColor);
        mpv_set_property_string(m_mpv, "sub-border-style", s.SubOpaqueBox ? "opaque-box" : "outline-and-shadow");
        if (!s.SubCodepage.empty()) setStr("sub-codepage", s.SubCodepage);
        setBool("secondary-sub-visibility", s.DualSubtitlesEnabled);
        {
            bool prevDual = false;
            std::wstring prevLang;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                prevDual = m_dualSubEnabled;
                prevLang = m_secondarySubLang;
                m_dualSubEnabled = s.DualSubtitlesEnabled;
                m_secondarySubLang = s.SecondarySubLang;
                if (prevLang != s.SecondarySubLang) m_secondarySubManuallyChosen = false;
            }
            if (s.DualSubtitlesEnabled && (!prevDual || prevLang != s.SecondarySubLang))
            {
                EmitTrackList();
            }
            else if (!s.DualSubtitlesEnabled && prevDual)
            {
                mpv_set_property_string(m_mpv, "secondary-sid", "no");
            }
        }

        // Color / Misc
        SetVideoColor(s.ColorBrightness, s.ColorContrast, s.ColorSaturation, s.ColorGamma);

        // Advanced
        setStr("video-sync", s.VideoSyncMode);
        setBool("interpolation", s.EnableInterpolation);
        if (s.EnableInterpolation || s.VideoSyncMode.rfind(L"display-", 0) == 0)
        {
            const double displayFps = m_displayFps.load();
            if (displayFps > 0.0)
            {
                char fpsText[32]{};
                std::snprintf(fpsText, sizeof(fpsText), "%.3f", displayFps);
                if (mpv_set_property_string(m_mpv, "display-fps-override", fpsText) < 0)
                {
                    mpv_set_property_string(m_mpv, "override-display-fps", fpsText);
                }
            }
        }
        setBool("icc-profile-auto", s.IccProfileAuto);
        setBool("gpu-shader-cache", s.GpuShaderCache);

        // IPC Pipe (strictly confined to Windows named-pipe namespace)
        if (s.EnableIpcServer &&
            s.IpcPipeName.rfind(L"\\\\.\\pipe\\", 0) == 0 &&
            s.IpcPipeName.size() > 9 &&
            s.IpcPipeName.find(L"..") == std::wstring::npos &&
            s.IpcPipeName.find_first_of(L"\"\r\n\t;") == std::wstring::npos)
        {
            setStr("input-ipc-server", s.IpcPipeName);
        }
        else
        {
            mpv_set_property_string(m_mpv, "input-ipc-server", "");
        }

        // Network / yt-dlp (opt-in, strictly validated)
        setBool("ytdl", s.EnableYtDlp);
        if (s.EnableYtDlp)
        {
            int h = s.YtDlpMaxHeight;
            if (h == 480 || h == 720 || h == 1080 || h == 1440 || h == 2160)
            {
                std::string fmt = "bestvideo[height<=" + std::to_string(h) + "]+bestaudio/best[height<=" + std::to_string(h) + "]/best";
                mpv_set_property_string(m_mpv, "ytdl-format", fmt.c_str());
            }
            else
            {
                mpv_set_property_string(m_mpv, "ytdl-format", "bestvideo+bestaudio/best");
            }
            std::string rawOpts;
            if (s.YtDlpCookiesBrowser == L"chrome" || s.YtDlpCookiesBrowser == L"edge" ||
                s.YtDlpCookiesBrowser == L"firefox" || s.YtDlpCookiesBrowser == L"brave")
            {
                rawOpts = "cookies-from-browser=" + WideToUtf8(s.YtDlpCookiesBrowser);
            }
            if (!s.YtDlpProxy.empty())
            {
                std::string proxy = WideToUtf8(s.YtDlpProxy);
                const bool validScheme =
                    proxy.rfind("http://", 0) == 0 ||
                    proxy.rfind("https://", 0) == 0 ||
                    proxy.rfind("socks5://", 0) == 0;
                const bool safeChars = (proxy.find_first_of("\"'`,;\r\n\t ") == std::string::npos);
                if (validScheme && safeChars)
                {
                    if (!rawOpts.empty()) rawOpts += ",";
                    rawOpts += "proxy=" + proxy;
                }
            }
            mpv_set_property_string(m_mpv, "ytdl-raw-options", rawOpts.c_str());
        }
        else
        {
            mpv_set_property_string(m_mpv, "ytdl-raw-options", "");
        }

        // VSR + True HDR + Scale mode + Screenshot subs + Custom VF (non-duplicating, injection-safe)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_vsrScaleMode = s.NvidiaVsrScaleMode;
            m_trueHdrEnabled = s.EnableNvidiaTrueHdr;
            m_userHwdec = s.HardwareDecoding.empty() ? L"auto-safe" : s.HardwareDecoding;
            m_screenshotIncludeSubs = s.ScreenshotIncludeSubs;
            m_customVideoFilter = s.CustomVideoFilter;
            m_videoRenderer = (s.VideoRenderer == L"gpu") ? L"gpu" : L"gpu-next";
        }
        SetNvidiaVsrEnabled(s.EnableNvidiaVsr);
        const char* rmCustom[] = { "no-osd", "vf", "remove", "@custom", nullptr };
        mpv_command(m_mpv, rmCustom);
        if (!s.CustomVideoFilter.empty() && s.CustomVideoFilter.find_first_of(L"\r\n\t") == std::wstring::npos)
        {
            std::string spec = "@custom:" + WideToUtf8(s.CustomVideoFilter);
            const char* addCustom[] = { "no-osd", "vf", "add", spec.c_str(), nullptr };
            int rc = mpv_command(m_mpv, addCustom);
            if (rc < 0)
            {
                ::MpcWin11::Core::Logger::LogUtf8(::MpcWin11::Core::LogLevel::Warn, "Mpv", std::string("Failed to add custom vf: ") + mpv_error_string(rc));
            }
        }
#else
        (void)s;
#endif
    }

    std::string MpvBackend::WideToUtf8(const std::wstring& wide)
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

    std::wstring MpvBackend::Utf8ToWide(const std::string& utf8)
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

    void MpvBackend::SetState(PlaybackState state)
    {
        PlaybackCallbacks cb;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_state == state)
            {
                return;
            }
            m_state = state;
            cb = m_callbacks;
        }
        if (cb.OnStateChanged)
        {
            cb.OnStateChanged(state);
        }
    }

    bool MpvBackend::Initialize(void* swapChainPanelInspectable, const PlaybackCallbacks& callbacks)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_callbacks = callbacks;
        }

#ifdef MPC_HAS_LIBMPV
        if (m_initialized.load())
        {
            return true;
        }

        if (swapChainPanelInspectable != nullptr)
        {
            auto* unknown = static_cast<IUnknown*>(swapChainPanelInspectable);
            ISwapChainPanelNative* panelNative = nullptr;
            if (SUCCEEDED(unknown->QueryInterface(IID_PPV_ARGS(&panelNative))))
            {
                m_swapChainPanelNative = panelNative;
            }
        }

        m_mpv = mpv_create();
        if (!m_mpv)
        {
            DetachSwapChain();
            SetState(PlaybackState::Error);
            if (callbacks.OnError)
            {
                callbacks.OnError(::MpcWin11::Core::L10n("mw_err_mpv_create"));
            }
            return false;
        }

        // Security hardening: prevent untrusted user configs, Lua scripts, or ytdl subprocess hooks
        mpv_set_option_string(m_mpv, "config", "no");
        mpv_set_option_string(m_mpv, "load-scripts", "no");
        mpv_set_option_string(m_mpv, "ytdl", "no");

        // Configure gpu-next (libplacebo) or gpu D3D11 composition swapchain.
        std::string voName;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            voName = (m_videoRenderer == L"gpu") ? "gpu" : "gpu-next";
        }
        mpv_set_option_string(m_mpv, "vo", voName.c_str());
        mpv_set_option_string(m_mpv, "gpu-api", "d3d11");
        mpv_set_option_string(m_mpv, "gpu-context", "d3d11");
        mpv_set_option_string(m_mpv, "d3d11-output-mode", "composition");
        mpv_set_option_string(m_mpv, "d3d11-composition-size", "1280x720");
        mpv_set_option_string(m_mpv, "force-window", "yes");
        mpv_set_option_string(m_mpv, "osd-level", "0");
        mpv_set_option_string(m_mpv, "osc", "no");
        if (m_hasNvidiaGpu)
        {
            mpv_set_option_string(m_mpv, "hwdec", "d3d11va");
        }
        else
        {
            mpv_set_option_string(m_mpv, "hwdec", "auto-safe");
        }
        mpv_set_option_string(m_mpv, "keep-open", "yes");
        mpv_set_option_string(m_mpv, "idle", "yes");
        mpv_set_option_string(m_mpv, "hr-seek-framedrop", "yes");
        mpv_set_option_string(m_mpv, "demuxer-seekable-cache", "yes");

        int initRc = mpv_initialize(m_mpv);
        if (initRc < 0)
        {
            std::string errDetail = mpv_error_string(initRc) ? mpv_error_string(initRc) : "unknown";
            ::MpcWin11::Core::Logger::LogUtf8(::MpcWin11::Core::LogLevel::Error, "Mpv", "mpv_initialize failed: " + errDetail);
            mpv_terminate_destroy(m_mpv);
            m_mpv = nullptr;
            DetachSwapChain();
            SetState(PlaybackState::Error);
            if (callbacks.OnError)
            {
                callbacks.OnError(::MpcWin11::Core::L10n("mw_err_mpv_init") + L" (" + Utf8ToWide(errDetail) + L")");
            }
            return false;
        }
        mpv_request_log_messages(m_mpv, "warn");

        mpv_observe_property(m_mpv, 1, "time-pos", MPV_FORMAT_DOUBLE);
        mpv_observe_property(m_mpv, 2, "duration", MPV_FORMAT_DOUBLE);
        mpv_observe_property(m_mpv, 3, "pause", MPV_FORMAT_FLAG);
        mpv_observe_property(m_mpv, 4, "display-swapchain", MPV_FORMAT_INT64);
        mpv_observe_property(m_mpv, 5, "track-list", MPV_FORMAT_NONE);
        mpv_observe_property(m_mpv, 6, "chapter-list", MPV_FORMAT_NONE);
        mpv_observe_property(m_mpv, 7, "audio-device-list", MPV_FORMAT_NONE);
        mpv_observe_property(m_mpv, 8, "audio-device", MPV_FORMAT_NONE);

        AttachSwapChainFromMpv();

        m_running.store(true);
        m_initialized.store(true);
        m_eventThread = std::thread(&MpvBackend::EventLoop, this);
        SetState(PlaybackState::Idle);
        return true;
#else
        (void)swapChainPanelInspectable;
        SetState(PlaybackState::Error);
        if (callbacks.OnError)
        {
            callbacks.OnError(
                L"libmpv backend is not compiled in this build (define MPC_HAS_LIBMPV and link libmpv-2.dll).");
        }
        return false;
#endif
    }

#ifdef MPC_HAS_LIBMPV
    bool MpvBackend::AttachSwapChainFromMpv()
    {
        if (!m_mpv || !m_swapChainPanelNative)
        {
            return false;
        }

        int64_t swapChainPtr = 0;
        if (mpv_get_property(m_mpv, "display-swapchain", MPV_FORMAT_INT64, &swapChainPtr) < 0 || swapChainPtr == 0)
        {
            return false;
        }

        auto* swapChain = reinterpret_cast<IDXGISwapChain*>(swapChainPtr);
        auto* panelNative = static_cast<ISwapChainPanelNative*>(m_swapChainPanelNative);
        HRESULT hr = panelNative->SetSwapChain(swapChain);
        if (FAILED(hr))
        {
            wchar_t buf[128]{};
            std::swprintf(buf, _countof(buf), L"SetSwapChain failed: HRESULT 0x%08lX", static_cast<unsigned long>(hr));
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "Mpv", buf);
            return false;
        }
        return true;
    }

    void MpvBackend::DetachSwapChain()
    {
        if (m_swapChainPanelNative)
        {
            auto* panelNative = static_cast<ISwapChainPanelNative*>(m_swapChainPanelNative);
            panelNative->SetSwapChain(nullptr);
            panelNative->Release();
            m_swapChainPanelNative = nullptr;
        }
    }

    void MpvBackend::EventLoop()
    {
        double lastPos = 0.0;
        double lastDuration = 0.0;
        int64_t lastSwapChain = 0;
        int64_t lastVideoW = 0;
        int64_t lastVideoH = 0;

        auto emitVideoSize = [&]()
        {
            if (!m_mpv)
            {
                return;
            }
            int64_t vw = 0;
            int64_t vh = 0;
            mpv_get_property(m_mpv, "dwidth", MPV_FORMAT_INT64, &vw);
            mpv_get_property(m_mpv, "dheight", MPV_FORMAT_INT64, &vh);
            if (vw <= 0 || vh <= 0)
            {
                mpv_get_property(m_mpv, "video-params/dw", MPV_FORMAT_INT64, &vw);
                mpv_get_property(m_mpv, "video-params/dh", MPV_FORMAT_INT64, &vh);
            }
            if (vw <= 0 || vh <= 0)
            {
                mpv_get_property(m_mpv, "video-params/w", MPV_FORMAT_INT64, &vw);
                mpv_get_property(m_mpv, "video-params/h", MPV_FORMAT_INT64, &vh);
                int64_t rot = 0;
                mpv_get_property(m_mpv, "video-params/rotate", MPV_FORMAT_INT64, &rot);
                rot = ((rot % 360) + 360) % 360;
                if (rot == 90 || rot == 270)
                {
                    std::swap(vw, vh);
                }
            }
            if (vw <= 0 || vh <= 0 || (vw == lastVideoW && vh == lastVideoH))
            {
                return;
            }
            lastVideoW = vw;
            lastVideoH = vh;
            PlaybackCallbacks cb;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                cb = m_callbacks;
            }
            if (cb.OnVideoSizeChanged)
            {
                cb.OnVideoSizeChanged(static_cast<uint32_t>(vw), static_cast<uint32_t>(vh));
            }
        };

        auto notifySwapChain = [&](int64_t ptr)
        {
            if (ptr == lastSwapChain)
            {
                return;
            }
            lastSwapChain = ptr;
            PlaybackCallbacks cb;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                cb = m_callbacks;
            }
            if (cb.OnSwapChainReady)
            {
                // Transfer an AddRef'd COM reference to the UI thread callback so the
                // IDXGISwapChain cannot be freed before SwapChainPanel::SetSwapChain runs.
                auto* sc = reinterpret_cast<IDXGISwapChain*>(ptr);
                if (sc)
                {
                    sc->AddRef();
                }
                cb.OnSwapChainReady(sc);
            }
        };

        while (m_running.load() && m_mpv)
        {
            mpv_event* event = mpv_wait_event(m_mpv, 0.1);
            if (!event || event->event_id == MPV_EVENT_NONE)
            {
                continue;
            }

            if (event->event_id == MPV_EVENT_SHUTDOWN)
            {
                break;
            }

            if (event->event_id == MPV_EVENT_LOG_MESSAGE && event->data)
            {
                auto* logMsg = static_cast<mpv_event_log_message*>(event->data);
                if (logMsg->text && logMsg->prefix)
                {
                    std::string line = std::string("[") + logMsg->prefix + "] " + logMsg->text;
                    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
                    auto lvl = (logMsg->log_level <= MPV_LOG_LEVEL_ERROR) ? ::MpcWin11::Core::LogLevel::Error : ::MpcWin11::Core::LogLevel::Warn;
                    ::MpcWin11::Core::Logger::LogUtf8(lvl, "libmpv", line);

                    // Auto-recover from DXGI_ERROR_DEVICE_REMOVED / TDR / D3D11 device reset
                    std::string lowerLine = line;
                    for (auto& ch : lowerLine) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    const bool isDeviceLost =
                        lowerLine.find("dxgi_error_device_removed") != std::string::npos ||
                        lowerLine.find("dxgi_error_device_reset") != std::string::npos ||
                        lowerLine.find("dxgi_error_device_hung") != std::string::npos ||
                        lowerLine.find("device removed") != std::string::npos ||
                        lowerLine.find("device lost") != std::string::npos;
                    if (isDeviceLost)
                    {
                        uint64_t nowMs = GetTickCount64();
                        uint64_t prevMs = m_lastDeviceRecoveryMs.load();
                        int32_t attempts = m_deviceRecoveryAttempts.load();
                        if (attempts < 2 && (nowMs - prevMs >= 2000))
                        {
                            m_lastDeviceRecoveryMs.store(nowMs);
                            m_deviceRecoveryAttempts.store(attempts + 1);
                            const char* fallbackHwdec = (attempts == 0) ? "d3d11va-copy" : "no";
                            ::MpcWin11::Core::Logger::LogUtf8(
                                ::MpcWin11::Core::LogLevel::Warn,
                                "Mpv",
                                std::string("D3D11 device loss detected; falling back hwdec to ") + fallbackHwdec);
                            PlaybackCallbacks cb;
                            {
                                std::lock_guard<std::mutex> lock(m_mutex);
                                m_vsrEnabled.store(false);
                                m_userHwdec = Utf8ToWide(fallbackHwdec);
                                cb = m_callbacks;
                            }
                            const char* rmVsr[] = { "no-osd", "vf", "remove", "@vsr", nullptr };
                            mpv_command(m_mpv, rmVsr);
                            mpv_set_property_string(m_mpv, "hwdec", fallbackHwdec);
                            if (cb.OnError)
                            {
                                cb.OnError(L"GPU device reset detected; switched hardware decoding to " + Utf8ToWide(fallbackHwdec) + L" to recover.");
                            }
                        }
                    }
                }
                continue;
            }

            if (event->event_id == MPV_EVENT_START_FILE)
            {
                lastPos = 0.0;
                lastDuration = 0.0;
                lastVideoW = 0;
                lastVideoH = 0;
                m_deviceRecoveryAttempts.store(0);
                SetState(PlaybackState::Loading);
            }
            else if (event->event_id == MPV_EVENT_FILE_LOADED || event->event_id == MPV_EVENT_VIDEO_RECONFIG)
            {
                int64_t scPtr = 0;
                if (mpv_get_property(m_mpv, "display-swapchain", MPV_FORMAT_INT64, &scPtr) >= 0 && scPtr != 0)
                {
                    notifySwapChain(scPtr);
                }
                emitVideoSize();
                if (event->event_id == MPV_EVENT_FILE_LOADED)
                {
                    if (m_vsrEnabled.load())
                    {
                        SetNvidiaVsrEnabled(true);
                    }
                    double dur = 0.0;
                    if (mpv_get_property(m_mpv, "duration", MPV_FORMAT_DOUBLE, &dur) >= 0 && std::isfinite(dur) && dur > 0.0)
                    {
                        lastDuration = dur;
                    }
                    PlaybackCallbacks cb;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        cb = m_callbacks;
                    }
                    if (cb.OnFileLoaded)
                    {
                        cb.OnFileLoaded();
                    }
                    EmitTrackList();
                    EmitChapterList();
                    EmitAudioDeviceList();
                    int pausedFlag = 0;
                    mpv_get_property(m_mpv, "pause", MPV_FORMAT_FLAG, &pausedFlag);
                    SetState(pausedFlag ? PlaybackState::Paused : PlaybackState::Playing);
                }
            }
            else if (event->event_id == MPV_EVENT_END_FILE)
            {
                lastPos = 0.0;
                lastDuration = 0.0;
                lastVideoW = 0;
                lastVideoH = 0;
                auto* endData = static_cast<mpv_event_end_file*>(event->data);
                if (endData && endData->reason == MPV_END_FILE_REASON_EOF)
                {
                    PlaybackCallbacks cb;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        cb = m_callbacks;
                    }
                    if (cb.OnFileEnded)
                    {
                        cb.OnFileEnded();
                    }
                }
                else if (endData && endData->reason == MPV_END_FILE_REASON_ERROR)
                {
                    PlaybackCallbacks cb;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        cb = m_callbacks;
                    }
                    SetState(PlaybackState::Error);
                    if (cb.OnError)
                    {
                        const char* errText = mpv_error_string(endData->error);
                        cb.OnError(::MpcWin11::Core::L10n("mw_err_playback_failed") + Utf8ToWide(errText ? errText : "unknown error"));
                    }
                }
                else
                {
                    SetState(PlaybackState::Stopped);
                }
            }
            else if (event->event_id == MPV_EVENT_PROPERTY_CHANGE && event->data)
            {
                auto* prop = static_cast<mpv_event_property*>(event->data);
                if (prop->name && prop->format == MPV_FORMAT_DOUBLE && prop->data)
                {
                    double value = *static_cast<double*>(prop->data);
                    if (!std::isfinite(value) || value < 0.0)
                    {
                        continue;
                    }
                    bool forceEmit = false;
                    if (std::string_view(prop->name) == "time-pos")
                    {
                        if (std::abs(value - lastPos) > 1.0)
                        {
                            forceEmit = true;
                        }
                        lastPos = value;
                    }
                    else if (std::string_view(prop->name) == "duration")
                    {
                        if (std::abs(value - lastDuration) > 0.05)
                        {
                            forceEmit = true;
                        }
                        lastDuration = value;
                    }

                    static thread_local uint64_t lastPosEmitMs = 0;
                    const uint64_t nowMs = GetTickCount64();
                    if (!forceEmit && (nowMs - lastPosEmitMs) < 50)
                    {
                        continue;
                    }
                    lastPosEmitMs = nowMs;

                    PlaybackCallbacks cb;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        cb = m_callbacks;
                    }
                    if (cb.OnPositionChanged)
                    {
                        cb.OnPositionChanged(lastPos, lastDuration);
                    }
                }
                else if (prop->name && prop->format == MPV_FORMAT_FLAG && prop->data &&
                         std::string_view(prop->name) == "pause")
                {
                    int paused = *static_cast<int*>(prop->data);
                    SetState(paused ? PlaybackState::Paused : PlaybackState::Playing);
                }
                else if (prop->name && prop->format == MPV_FORMAT_INT64 && prop->data &&
                         std::string_view(prop->name) == "display-swapchain")
                {
                    notifySwapChain(*static_cast<int64_t*>(prop->data));
                }
                else if (prop->name && std::string_view(prop->name) == "track-list")
                {
                    EmitTrackList();
                }
                else if (prop->name && std::string_view(prop->name) == "chapter-list")
                {
                    EmitChapterList();
                }
                else if (prop->name && (std::string_view(prop->name) == "audio-device-list" || std::string_view(prop->name) == "audio-device"))
                {
                    EmitAudioDeviceList();
                }
            }
        }
    }

    void MpvBackend::EmitTrackList()
    {
        if (!m_mpv) return;
        mpv_node node{};
        if (mpv_get_property(m_mpv, "track-list", MPV_FORMAT_NODE, &node) < 0)
        {
            return;
        }

        std::vector<TrackInfo> tracks;
        int64_t selectedSubId = -1;
        if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list)
        {
            for (int i = 0; i < node.u.list->num; ++i)
            {
                auto const& item = node.u.list->values[i];
                if (item.format != MPV_FORMAT_NODE_MAP || !item.u.list) continue;

                TrackInfo info{};
                for (int j = 0; j < item.u.list->num; ++j)
                {
                    const char* k = item.u.list->keys[j];
                    auto const& v = item.u.list->values[j];
                    if (!k) continue;
                    std::string_view key{ k };
                    if (key == "id" && v.format == MPV_FORMAT_INT64) info.Id = v.u.int64;
                    else if (key == "type" && v.format == MPV_FORMAT_STRING && v.u.string) info.Kind = Utf8ToWide(v.u.string);
                    else if (key == "title" && v.format == MPV_FORMAT_STRING && v.u.string) info.Title = Utf8ToWide(v.u.string);
                    else if (key == "lang" && v.format == MPV_FORMAT_STRING && v.u.string) info.Language = Utf8ToWide(v.u.string);
                    else if (key == "codec" && v.format == MPV_FORMAT_STRING && v.u.string) info.Codec = Utf8ToWide(v.u.string);
                    else if (key == "selected" && v.format == MPV_FORMAT_FLAG) info.IsSelected = (v.u.flag != 0);
                }
                if (info.Id > 0 && !info.Kind.empty())
                {
                    if (info.Kind == L"sub" && info.IsSelected)
                    {
                        selectedSubId = info.Id;
                    }
                    tracks.push_back(std::move(info));
                }
            }
        }
        m_selectedSubTrackId.store(selectedSubId);
        mpv_free_node_contents(&node);

        PlaybackCallbacks cb;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            cb = m_callbacks;
        }
        if (cb.OnTracksChanged)
        {
            cb.OnTracksChanged(tracks);
        }

        // Auto-select preferred secondary subtitle track when Dual Subtitles is enabled
        bool dualOn = false;
        bool manualSec = false;
        std::wstring secLangs;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            dualOn = m_dualSubEnabled;
            manualSec = m_secondarySubManuallyChosen;
            secLangs = m_secondarySubLang;
        }
        if (dualOn && !manualSec)
        {
            int64_t pickedId = -1;
            int64_t fallbackId = -1;
            size_t pos = 0;
            std::vector<std::wstring> prefs;
            while (pos < secLangs.size())
            {
                size_t comma = secLangs.find(L',', pos);
                std::wstring tok = (comma == std::wstring::npos) ? secLangs.substr(pos) : secLangs.substr(pos, comma - pos);
                while (!tok.empty() && (tok.front() == L' ' || tok.front() == L'\t')) tok.erase(tok.begin());
                while (!tok.empty() && (tok.back() == L' ' || tok.back() == L'\t')) tok.pop_back();
                for (auto& ch : tok) ch = static_cast<wchar_t>(towlower(ch));
                if (!tok.empty()) prefs.push_back(std::move(tok));
                if (comma == std::wstring::npos) break;
                pos = comma + 1;
            }
            for (auto const& t : tracks)
            {
                if (t.Kind != L"sub" || t.IsSelected) continue;
                if (fallbackId < 0) fallbackId = t.Id;
                std::wstring lang = t.Language;
                for (auto& ch : lang) ch = static_cast<wchar_t>(towlower(ch));
                for (auto const& p : prefs)
                {
                    if (!lang.empty() && (lang == p || lang.find(p) == 0))
                    {
                        pickedId = t.Id;
                        break;
                    }
                }
                if (pickedId >= 0) break;
            }
            int64_t finalId = (pickedId >= 0) ? pickedId : fallbackId;
            if (finalId > 0)
            {
                mpv_set_property_async(m_mpv, 0, "secondary-sid", MPV_FORMAT_INT64, &finalId);
                mpv_set_property_string(m_mpv, "secondary-sub-visibility", "yes");
            }
        }
    }

    void MpvBackend::EmitChapterList()
    {
        if (!m_mpv) return;
        mpv_node node{};
        if (mpv_get_property(m_mpv, "chapter-list", MPV_FORMAT_NODE, &node) < 0)
        {
            return;
        }

        std::vector<ChapterInfo> chapters;
        if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list)
        {
            for (int i = 0; i < node.u.list->num; ++i)
            {
                auto const& item = node.u.list->values[i];
                if (item.format != MPV_FORMAT_NODE_MAP || !item.u.list) continue;
                ChapterInfo info{};
                info.Index = i;
                for (int j = 0; j < item.u.list->num; ++j)
                {
                    const char* k = item.u.list->keys[j];
                    auto const& v = item.u.list->values[j];
                    if (!k) continue;
                    std::string_view key{ k };
                    if (key == "title" && v.format == MPV_FORMAT_STRING && v.u.string) info.Title = Utf8ToWide(v.u.string);
                    else if (key == "time" && v.format == MPV_FORMAT_DOUBLE) info.TimeSeconds = v.u.double_;
                }
                if (info.Title.empty()) info.Title = ::MpcWin11::Core::L10n("mw_chapter_fallback") + std::to_wstring(i + 1);
                chapters.push_back(std::move(info));
            }
        }
        mpv_free_node_contents(&node);

        PlaybackCallbacks cb;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            cb = m_callbacks;
        }
        if (cb.OnChaptersChanged)
        {
            cb.OnChaptersChanged(chapters);
        }
    }

    void MpvBackend::EmitAudioDeviceList()
    {
        if (!m_mpv) return;
        std::wstring activeDev;
        if (char* cur = mpv_get_property_string(m_mpv, "audio-device"))
        {
            activeDev = Utf8ToWide(cur);
            mpv_free(cur);
        }

        mpv_node node{};
        if (mpv_get_property(m_mpv, "audio-device-list", MPV_FORMAT_NODE, &node) < 0)
        {
            return;
        }

        std::vector<AudioDeviceInfo> devices;
        if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list)
        {
            for (int i = 0; i < node.u.list->num; ++i)
            {
                auto const& item = node.u.list->values[i];
                if (item.format != MPV_FORMAT_NODE_MAP || !item.u.list) continue;
                AudioDeviceInfo info{};
                for (int j = 0; j < item.u.list->num; ++j)
                {
                    const char* k = item.u.list->keys[j];
                    auto const& v = item.u.list->values[j];
                    if (!k) continue;
                    std::string_view key{ k };
                    if (key == "name" && v.format == MPV_FORMAT_STRING && v.u.string) info.Name = Utf8ToWide(v.u.string);
                    else if (key == "description" && v.format == MPV_FORMAT_STRING && v.u.string) info.Description = Utf8ToWide(v.u.string);
                }
                if (!info.Name.empty())
                {
                    info.IsSelected = (info.Name == activeDev);
                    if (info.Description.empty()) info.Description = info.Name;
                    devices.push_back(std::move(info));
                }
            }
        }
        mpv_free_node_contents(&node);

        PlaybackCallbacks cb;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_audioDevices = devices;
            cb = m_callbacks;
        }
        if (cb.OnAudioDevicesChanged)
        {
            cb.OnAudioDevicesChanged(devices);
        }
    }
#endif

    void MpvBackend::Resize(uint32_t pixelWidth, uint32_t pixelHeight, float dpiScale)
    {
        (void)dpiScale;
        if (pixelWidth == 0 || pixelHeight == 0)
        {
            return;
        }
        bool sizeChanged = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_viewWidth = pixelWidth;
            m_viewHeight = pixelHeight;
            if (pixelWidth != m_appliedViewWidth || pixelHeight != m_appliedViewHeight)
            {
                m_appliedViewWidth = pixelWidth;
                m_appliedViewHeight = pixelHeight;
                sizeChanged = true;
            }
        }
#ifdef MPC_HAS_LIBMPV
        if (m_mpv && sizeChanged)
        {
            std::string sizeStr = std::to_string(pixelWidth) + "x" + std::to_string(pixelHeight);
            const char* cstr = sizeStr.c_str();
            mpv_set_property_async(m_mpv, 0, "d3d11-composition-size", MPV_FORMAT_STRING, &cstr);
        }
#endif
    }

    void MpvBackend::Open(const std::wstring& uriOrPath, bool autoPlay)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_secondarySubManuallyChosen = false;
        }
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv)
        {
            return;
        }
        std::string utf8 = WideToUtf8(uriOrPath);
        const char* args[] = { "loadfile", utf8.c_str(), "replace", nullptr };
        mpv_command_async(m_mpv, 0, args);
        int pauseFlag = autoPlay ? 0 : 1;
        mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &pauseFlag);
#else
        (void)uriOrPath;
        (void)autoPlay;
#endif
    }

    void MpvBackend::Play()
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv)
        {
            return;
        }
        int pauseFlag = 0;
        mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &pauseFlag);
#endif
    }

    void MpvBackend::Pause()
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv)
        {
            return;
        }
        int pauseFlag = 1;
        mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &pauseFlag);
#endif
    }

    void MpvBackend::Stop()
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv)
        {
            return;
        }
        const char* args[] = { "stop", nullptr };
        mpv_command_async(m_mpv, 0, args);
#endif
        SetState(PlaybackState::Stopped);
    }

    void MpvBackend::Seek(double seconds, bool exact)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv || !std::isfinite(seconds))
        {
            return;
        }
        if (seconds < 0.0) seconds = 0.0;
        std::ostringstream oss;
        oss.imbue(std::locale::classic());
        oss.precision(3);
        oss << std::fixed << seconds;
        std::string sec = oss.str();
        const char* mode = exact ? "absolute+exact" : "absolute+keyframes";
        const char* args[] = { "seek", sec.c_str(), mode, nullptr };
        mpv_command_async(m_mpv, 0, args);
#else
        (void)seconds;
        (void)exact;
#endif
    }

    void MpvBackend::FrameStep(int delta)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv || delta == 0)
        {
            return;
        }
        const char* cmd = delta > 0 ? "frame-step" : "frame-back-step";
        const char* args[] = { cmd, nullptr };
        mpv_command_async(m_mpv, 0, args);
#else
        (void)delta;
#endif
    }

    void MpvBackend::SetVolume(double percent)
    {
        m_volume = std::clamp(percent, 0.0, 200.0);
#ifdef MPC_HAS_LIBMPV
        if (m_mpv)
        {
            double vol = m_volume;
            mpv_set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &vol);
        }
#endif
    }

    void MpvBackend::SetMuted(bool muted)
    {
        m_muted = muted;
#ifdef MPC_HAS_LIBMPV
        if (m_mpv)
        {
            int flag = muted ? 1 : 0;
            mpv_set_property_async(m_mpv, 0, "mute", MPV_FORMAT_FLAG, &flag);
        }
#endif
    }

    void MpvBackend::SetRate(double rate)
    {
        m_rate = std::clamp(rate, 0.1, 8.0);
#ifdef MPC_HAS_LIBMPV
        if (m_mpv)
        {
            double r = m_rate;
            mpv_set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &r);
        }
#endif
    }

    void MpvBackend::SelectTrack(const std::wstring& kind, int64_t trackId)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv)
        {
            return;
        }
        std::string prop;
        if (kind == L"video")
        {
            prop = "vid";
        }
        else if (kind == L"audio")
        {
            prop = "aid";
        }
        else if (kind == L"sub")
        {
            prop = "sid";
        }
        else
        {
            return;
        }
        if (trackId <= 0)
        {
            mpv_set_property_string(m_mpv, prop.c_str(), "no");
        }
        else
        {
            int64_t id = trackId;
            mpv_set_property_async(m_mpv, 0, prop.c_str(), MPV_FORMAT_INT64, &id);
        }
#else
        (void)kind;
        (void)trackId;
#endif
    }

    void MpvBackend::SelectSecondarySubtitle(int64_t trackId)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_secondarySubManuallyChosen = true;
        }
        if (trackId <= 0)
        {
            mpv_set_property_string(m_mpv, "secondary-sid", "no");
            mpv_set_property_string(m_mpv, "secondary-sub-visibility", "no");
        }
        else
        {
            int64_t id = trackId;
            mpv_set_property_async(m_mpv, 0, "secondary-sid", MPV_FORMAT_INT64, &id);
            mpv_set_property_string(m_mpv, "secondary-sub-visibility", "yes");
        }
#else
        (void)trackId;
#endif
    }

    double MpvBackend::GetVideoFps() const
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return 0.0;
        double fps = 0.0;
        if (mpv_get_property(m_mpv, "container-fps", MPV_FORMAT_DOUBLE, &fps) >= 0 && std::isfinite(fps) && fps > 1.0)
        {
            return fps;
        }
        if (mpv_get_property(m_mpv, "estimated-vf-fps", MPV_FORMAT_DOUBLE, &fps) >= 0 && std::isfinite(fps) && fps > 1.0)
        {
            return fps;
        }
#endif
        return 0.0;
    }

    std::vector<AudioDeviceInfo> MpvBackend::GetAudioDevices() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_audioDevices;
    }

    bool MpvBackend::TakeScreenshot(const std::wstring& path)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv || path.empty()) return false;
        bool includeSubs = true;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            includeSubs = m_screenshotIncludeSubs;
        }
        std::string utf8 = WideToUtf8(path);
        const char* mode = includeSubs ? "subtitles" : "video";
        const char* args[] = { "screenshot-to-file", utf8.c_str(), mode, nullptr };
        return mpv_command(m_mpv, args) >= 0;
#else
        (void)path;
        return false;
#endif
    }

    void MpvBackend::SetAspectRatio(const std::wstring& aspect)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        std::string utf8 = aspect.empty() ? "-1" : WideToUtf8(aspect);
        mpv_set_property_string(m_mpv, "video-aspect-override", utf8.c_str());
#else
        (void)aspect;
#endif
    }

    void MpvBackend::SetVideoRotate(int degrees)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        std::string deg = std::to_string(((degrees % 360) + 360) % 360);
        mpv_set_property_string(m_mpv, "video-rotate", deg.c_str());
#else
        (void)degrees;
#endif
    }

    void MpvBackend::SetVideoZoom(double zoom)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        double clamped = std::clamp(zoom, -1.0, 2.0);
        mpv_set_property_async(m_mpv, 0, "video-zoom", MPV_FORMAT_DOUBLE, &clamped);
#else
        (void)zoom;
#endif
    }

    void MpvBackend::SetAudioDelayMs(int32_t delayMs)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        double sec = static_cast<double>(delayMs) / 1000.0;
        mpv_set_property_async(m_mpv, 0, "audio-delay", MPV_FORMAT_DOUBLE, &sec);
#else
        (void)delayMs;
#endif
    }

    void MpvBackend::SetSubtitleDelayMs(int32_t delayMs)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        double sec = static_cast<double>(delayMs) / 1000.0;
        mpv_set_property_async(m_mpv, 0, "sub-delay", MPV_FORMAT_DOUBLE, &sec);
#else
        (void)delayMs;
#endif
    }

    void MpvBackend::SetAbLoop(double aSeconds, double bSeconds)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        if (aSeconds >= 0.0)
        {
            std::string a = std::to_string(aSeconds);
            mpv_set_property_string(m_mpv, "ab-loop-a", a.c_str());
        }
        if (bSeconds >= 0.0)
        {
            std::string b = std::to_string(bSeconds);
            mpv_set_property_string(m_mpv, "ab-loop-b", b.c_str());
        }
#else
        (void)aSeconds;
        (void)bSeconds;
#endif
    }

    void MpvBackend::ClearAbLoop()
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        mpv_set_property_string(m_mpv, "ab-loop-a", "no");
        mpv_set_property_string(m_mpv, "ab-loop-b", "no");
#endif
    }

    void MpvBackend::CycleTrack(const std::wstring& kind)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        if (kind == L"audio") mpv_command_string(m_mpv, "no-osd cycle audio");
        else if (kind == L"sub") mpv_command_string(m_mpv, "no-osd cycle sub");
        else if (kind == L"video") mpv_command_string(m_mpv, "no-osd cycle video");
#else
        (void)kind;
#endif
    }

    void MpvBackend::ToggleSubtitlesVisibility()
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        mpv_command_string(m_mpv, "no-osd cycle sub-visibility");
#endif
    }

    void MpvBackend::SelectChapter(int32_t chapterIndex)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv || chapterIndex < 0) return;
        int64_t idx = chapterIndex;
        mpv_set_property_async(m_mpv, 0, "chapter", MPV_FORMAT_INT64, &idx);
#else
        (void)chapterIndex;
#endif
    }

    void MpvBackend::SelectAudioDevice(const std::wstring& deviceName)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv || deviceName.empty()) return;
        std::string utf8 = WideToUtf8(deviceName);
        mpv_set_property_string(m_mpv, "audio-device", utf8.c_str());
#else
        (void)deviceName;
#endif
    }

    void MpvBackend::SetVideoColor(int32_t brightness, int32_t contrast, int32_t saturation, int32_t gamma)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        int64_t b = std::clamp(brightness, -100, 100);
        int64_t c = std::clamp(contrast, -100, 100);
        int64_t s = std::clamp(saturation, -100, 100);
        int64_t g = std::clamp(gamma, -100, 100);
        mpv_set_property_async(m_mpv, 0, "brightness", MPV_FORMAT_INT64, &b);
        mpv_set_property_async(m_mpv, 0, "contrast", MPV_FORMAT_INT64, &c);
        mpv_set_property_async(m_mpv, 0, "saturation", MPV_FORMAT_INT64, &s);
        mpv_set_property_async(m_mpv, 0, "gamma", MPV_FORMAT_INT64, &g);
#else
        (void)brightness; (void)contrast; (void)saturation; (void)gamma;
#endif
    }

    void MpvBackend::SetStatsOverlayEnabled(bool enabled, bool compact)
    {
#ifdef MPC_HAS_LIBMPV
        m_statsCompact.store(compact);
        bool was = m_statsEnabled.exchange(enabled);
        if (enabled && !was)
        {
            std::wstring fresh = ComputeDisplayStatsOverlay(compact);
            {
                std::lock_guard<std::mutex> lock(m_statsMutex);
                m_statsCache = std::move(fresh);
            }
            if (!m_statsThread.joinable())
            {
                m_statsThread = std::thread(&MpvBackend::StatsWorkerLoop, this);
            }
        }
        m_statsCv.notify_all();
#else
        (void)enabled;
        (void)compact;
#endif
    }

    void MpvBackend::StatsWorkerLoop()
    {
#ifdef MPC_HAS_LIBMPV
        while (true)
        {
            std::wstring fresh = ComputeDisplayStatsOverlay(m_statsCompact.load());
            {
                std::lock_guard<std::mutex> lock(m_statsMutex);
                m_statsCache = std::move(fresh);
            }
            std::unique_lock<std::mutex> lk(m_statsCvMutex);
            if (m_statsCv.wait_for(lk, std::chrono::milliseconds(500), [this] { return !m_statsEnabled.load(); }))
            {
                break;
            }
        }
#endif
    }

    std::wstring MpvBackend::GetDisplayStatsOverlay(bool compact) const
    {
#ifdef MPC_HAS_LIBMPV
        if (m_statsEnabled.load())
        {
            std::lock_guard<std::mutex> lock(m_statsMutex);
            return m_statsCache;
        }
#endif
        return ComputeDisplayStatsOverlay(compact);
    }

    std::wstring MpvBackend::ComputeDisplayStatsOverlay(bool compact) const
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return ::MpcWin11::Core::L10n("mw_stats_no_playback");

        auto getStr = [&](const char* prop) -> std::wstring
        {
            char* s = mpv_get_property_string(m_mpv, prop);
            if (!s) return L"-";
            std::wstring res = Utf8ToWide(s);
            mpv_free(s);
            return res.empty() ? L"-" : res;
        };
        auto getInt = [&](const char* prop) -> int64_t
        {
            int64_t v = 0;
            mpv_get_property(m_mpv, prop, MPV_FORMAT_INT64, &v);
            return v;
        };
        auto getDbl = [&](const char* prop) -> double
        {
            double v = 0.0;
            mpv_get_property(m_mpv, prop, MPV_FORMAT_DOUBLE, &v);
            return v;
        };

        int64_t inW = getInt("video-params/w");
        int64_t inH = getInt("video-params/h");
        int64_t outW = getInt("video-out-params/w");
        int64_t outH = getInt("video-out-params/h");
        double vFps = getDbl("estimated-vf-fps");
        if (vFps <= 0.0) vFps = getDbl("container-fps");
        double dFps = getDbl("display-fps");
        double avsync = getDbl("avsync") * 1000.0;
        int64_t dropVo = getInt("frame-drop-count");
        int64_t dropDec = getInt("decoder-frame-drop-count");
        int64_t mistimed = getInt("mistimed-frame-count");
        double cacheSec = getDbl("demuxer-cache-duration");
        double vBitrate = getDbl("video-bitrate") / 1000.0;
        if (vBitrate <= 0.0) vBitrate = getDbl("packet-video-bitrate") / 1000.0;
        double aBitrate = getDbl("audio-bitrate") / 1000.0;
        if (aBitrate <= 0.0) aBitrate = getDbl("packet-audio-bitrate") / 1000.0;
        int64_t aRate = getInt("audio-params/samplerate");
        int64_t aCh = getInt("audio-params/channel-count");

        std::wstring vCodec = getStr("video-codec");
        std::wstring aCodec = getStr("audio-codec-name");
        std::wstring hwdec = getStr("hwdec-current");
        std::wstring pixfmt = getStr("video-out-params/hw-pixelformat");
        if (pixfmt == L"-") pixfmt = getStr("video-out-params/pixelformat");

        // Format vf from MPV_FORMAT_NODE so libmpv's internal "%len%value" serialization never leaks into OSD.
        bool vsrActive = false;
        std::wstring vf;
        mpv_node vfNode{};
        if (mpv_get_property(m_mpv, "vf", MPV_FORMAT_NODE, &vfNode) >= 0)
        {
            if (vfNode.format == MPV_FORMAT_NODE_ARRAY && vfNode.u.list)
            {
                for (int i = 0; i < vfNode.u.list->num; ++i)
                {
                    const auto& item = vfNode.u.list->values[i];
                    if (item.format != MPV_FORMAT_NODE_MAP || !item.u.list) continue;
                    std::string fName, fLabel;
                    bool fEnabled = true;
                    std::vector<std::pair<std::string, std::string>> fParams;
                    for (int j = 0; j < item.u.list->num; ++j)
                    {
                        const char* k = item.u.list->keys[j];
                        const auto& v = item.u.list->values[j];
                        if (!k) continue;
                        if (std::strcmp(k, "name") == 0 && v.format == MPV_FORMAT_STRING && v.u.string)
                            fName = v.u.string;
                        else if (std::strcmp(k, "label") == 0 && v.format == MPV_FORMAT_STRING && v.u.string)
                            fLabel = v.u.string;
                        else if (std::strcmp(k, "enabled") == 0 && v.format == MPV_FORMAT_FLAG)
                            fEnabled = (v.u.flag != 0);
                        else if (std::strcmp(k, "params") == 0 && v.format == MPV_FORMAT_NODE_MAP && v.u.list)
                        {
                            for (int p = 0; p < v.u.list->num; ++p)
                            {
                                const char* pk = v.u.list->keys[p];
                                const auto& pv = v.u.list->values[p];
                                if (pk && pv.format == MPV_FORMAT_STRING && pv.u.string)
                                    fParams.emplace_back(pk, pv.u.string);
                            }
                        }
                    }
                    if (!fEnabled) continue;
                    std::string desc;
                    if (!fLabel.empty()) desc += "@" + fLabel + ":";
                    desc += fName;
                    for (size_t p = 0; p < fParams.size(); ++p)
                    {
                        desc += (p == 0 ? "=" : ":");
                        desc += fParams[p].first + "=" + fParams[p].second;
                        if (fName == "d3d11vpp" && fParams[p].first == "scaling-mode" && fParams[p].second == "nvidia")
                            vsrActive = true;
                    }
                    if (!vf.empty()) vf += L", ";
                    vf += Utf8ToWide(desc);
                }
            }
            mpv_free_node_contents(&vfNode);
        }
        if (vf.empty()) vf = L"-";

        std::wstring primaries = getStr("video-params/primaries");
        std::wstring gamma = getStr("video-params/gamma");

        wchar_t buf[2048] = {};
        if (compact)
        {
            _snwprintf_s(buf, _countof(buf), _TRUNCATE,
                ::MpcWin11::Core::L10n("mw_stats_compact_fmt").c_str(),
                inW, inH, outW, outH, pixfmt.c_str(), vFps, dFps,
                hwdec.c_str(), (vsrActive ? ::MpcWin11::Core::L10n("mw_stats_vsr_active").c_str() : ::MpcWin11::Core::L10n("set_opt_off").c_str()),
                dropVo, dropDec, avsync);
            return buf;
        }

        _snwprintf_s(buf, _countof(buf), _TRUNCATE,
            ::MpcWin11::Core::L10n("mw_stats_full_fmt").c_str(),
            vCodec.c_str(), inW, inH, outW, outH, pixfmt.c_str(), vBitrate,
            primaries.c_str(), gamma.c_str(), hwdec.c_str(),
            (vsrActive ? ::MpcWin11::Core::L10n("mw_stats_active").c_str() : ::MpcWin11::Core::L10n("set_opt_off").c_str()), vf.c_str(),
            vFps, dFps, avsync,
            dropVo, dropDec, mistimed, cacheSec,
            aCodec.c_str(), aRate, aCh, aBitrate);
        return buf;
#else
        (void)compact;
        return ::MpcWin11::Core::L10n("mw_stats_require_libmpv");
#endif
    }

    std::wstring MpvBackend::GetVideoStatsSummary() const
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return {};
        int64_t inW = 0, inH = 0, outW = 0, outH = 0;
        mpv_get_property(m_mpv, "video-params/w", MPV_FORMAT_INT64, &inW);
        mpv_get_property(m_mpv, "video-params/h", MPV_FORMAT_INT64, &inH);
        mpv_get_property(m_mpv, "video-out-params/w", MPV_FORMAT_INT64, &outW);
        mpv_get_property(m_mpv, "video-out-params/h", MPV_FORMAT_INT64, &outH);
        char* hwdec = mpv_get_property_string(m_mpv, "hwdec-current");
        std::wstring summary;
        if (inW > 0 && inH > 0)
        {
            summary += ::MpcWin11::Core::L10n("mw_stats_input") + std::to_wstring(inW) + L"x" + std::to_wstring(inH);
        }
        if (outW > 0 && outH > 0)
        {
            summary += ::MpcWin11::Core::L10n("mw_stats_output") + std::to_wstring(outW) + L"x" + std::to_wstring(outH);
        }
        if (hwdec)
        {
            summary += ::MpcWin11::Core::L10n("mw_stats_hw_decoder") + Utf8ToWide(hwdec);
            mpv_free(hwdec);
        }
        mpv_node vfNode{};
        if (mpv_get_property(m_mpv, "vf", MPV_FORMAT_NODE, &vfNode) >= 0)
        {
            std::wstring vfText;
            if (vfNode.format == MPV_FORMAT_NODE_ARRAY && vfNode.u.list)
            {
                for (int i = 0; i < vfNode.u.list->num; ++i)
                {
                    const auto& item = vfNode.u.list->values[i];
                    if (item.format != MPV_FORMAT_NODE_MAP || !item.u.list) continue;
                    std::string fName;
                    bool fEnabled = true;
                    for (int j = 0; j < item.u.list->num; ++j)
                    {
                        const char* k = item.u.list->keys[j];
                        const auto& v = item.u.list->values[j];
                        if (k && std::strcmp(k, "name") == 0 && v.format == MPV_FORMAT_STRING && v.u.string) fName = v.u.string;
                        if (k && std::strcmp(k, "enabled") == 0 && v.format == MPV_FORMAT_FLAG) fEnabled = (v.u.flag != 0);
                    }
                    if (!fEnabled || fName.empty()) continue;
                    if (!vfText.empty()) vfText += L", ";
                    vfText += Utf8ToWide(fName);
                }
            }
            mpv_free_node_contents(&vfNode);
            summary += ::MpcWin11::Core::L10n("mw_stats_video_filter") + (vfText.empty() ? ::MpcWin11::Core::L10n("set_opt_off") : vfText);
        }
        return summary;
#else
        return {};
#endif
    }

    void MpvBackend::LoadExternalSubtitle(const std::wstring& path)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv || path.empty())
        {
            return;
        }
        std::string utf8 = WideToUtf8(path);
        const char* args[] = { "sub-add", utf8.c_str(), "select", nullptr };
        mpv_command_async(m_mpv, 0, args);
#else
        (void)path;
#endif
    }

    int64_t MpvBackend::GetSelectedSubtitleTrackId() const
    {
        return m_selectedSubTrackId.load();
    }

    void MpvBackend::ReloadSubtitles(int64_t trackId)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv) return;
        if (trackId > 0)
        {
            std::string idStr = std::to_string(trackId);
            const char* args[] = { "no-osd", "sub-reload", idStr.c_str(), nullptr };
            mpv_command_async(m_mpv, 0, args);
        }
        else
        {
            const char* args[] = { "no-osd", "sub-reload", nullptr };
            mpv_command_async(m_mpv, 0, args);
        }
#else
        (void)trackId;
#endif
    }

    void MpvBackend::SetGlslShaders(const std::vector<std::wstring>& shaderPaths)
    {
#ifdef MPC_HAS_LIBMPV
        if (!m_mpv)
        {
            return;
        }
        std::ostringstream joined;
        for (size_t i = 0; i < shaderPaths.size(); ++i)
        {
            if (i > 0)
            {
                joined << ';';
            }
            joined << WideToUtf8(shaderPaths[i]);
        }
        std::string value = joined.str();
        mpv_set_property_string(m_mpv, "glsl-shaders", value.c_str());
#else
        (void)shaderPaths;
#endif
    }

    void MpvBackend::Shutdown()
    {
        m_running.store(false);
#ifdef MPC_HAS_LIBMPV
        m_statsEnabled.store(false);
        m_statsCv.notify_all();
        if (m_statsThread.joinable())
        {
            m_statsThread.join();
        }
        if (m_mpv)
        {
            mpv_wakeup(m_mpv);
        }
        if (m_eventThread.joinable())
        {
            m_eventThread.join();
        }
        DetachSwapChain();
        if (m_mpv)
        {
            mpv_terminate_destroy(m_mpv);
            m_mpv = nullptr;
        }
#endif
        m_initialized.store(false);
        SetState(PlaybackState::Idle);
    }
}
