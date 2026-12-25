#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace MpcWin11::Config { struct AppSettings; }

namespace MpcWin11::Playback
{
    enum class PlaybackState
    {
        Idle,
        Loading,
        Playing,
        Paused,
        Stopped,
        Error
    };

    struct TrackInfo
    {
        int64_t Id = 0;
        std::wstring Kind;     // L"video", L"audio", L"sub"
        std::wstring Title;
        std::wstring Language;
        std::wstring Codec;
        bool IsSelected = false;
    };

    struct ChapterInfo
    {
        int32_t Index = 0;
        std::wstring Title;
        double TimeSeconds = 0.0;
        bool IsExternal = false;
    };

    struct AudioDeviceInfo
    {
        std::wstring Name;
        std::wstring Description;
        bool IsSelected = false;
    };

    struct PlaybackCallbacks
    {
        std::function<void(PlaybackState)> OnStateChanged;
        std::function<void(double seconds, double duration)> OnPositionChanged;
        std::function<void(const std::vector<TrackInfo>&)> OnTracksChanged;
        std::function<void(const std::vector<ChapterInfo>&)> OnChaptersChanged;
        std::function<void(const std::vector<AudioDeviceInfo>&)> OnAudioDevicesChanged;
        std::function<void(const std::wstring& message)> OnError;
        std::function<void(void* swapChain)> OnSwapChainReady;
        std::function<void()> OnFileLoaded;
        std::function<void()> OnFileEnded;
        std::function<void(uint32_t width, uint32_t height)> OnVideoSizeChanged;
    };

    struct IPlaybackBackend
    {
        virtual ~IPlaybackBackend() = default;

        virtual std::wstring Name() const = 0;
        virtual bool IsAvailable() const = 0;

        // Must be called on the UI thread when passing a WinUI 3 SwapChainPanel IInspectable*.
        virtual bool Initialize(void* swapChainPanelInspectable, const PlaybackCallbacks& callbacks) = 0;
        virtual void Resize(uint32_t pixelWidth, uint32_t pixelHeight, float dpiScale) = 0;

        virtual void Open(const std::wstring& uriOrPath, bool autoPlay) = 0;
        virtual void Play() = 0;
        virtual void Pause() = 0;
        virtual void Stop() = 0;
        virtual void Seek(double seconds, bool exact) = 0;
        virtual void FrameStep(int delta) = 0; // +1 forward, -1 backward

        virtual void SetVolume(double percent) = 0; // 0.0 to 100.0+
        virtual void SetMuted(bool muted) = 0;
        virtual void SetRate(double rate) = 0;

        virtual void SelectTrack(const std::wstring& kind, int64_t trackId) = 0;
        virtual void SelectSecondarySubtitle(int64_t trackId) { (void)trackId; }
        virtual void LoadExternalSubtitle(const std::wstring& path) = 0;
        virtual void ReloadSubtitles(int64_t trackId = -1) { (void)trackId; }
        virtual int64_t GetSelectedSubtitleTrackId() const { return -1; }
        virtual void SetGlslShaders(const std::vector<std::wstring>& shaderPaths) = 0;
        virtual void SetNvidiaVsrEnabled(bool) {}
        virtual void SetNvidiaTrueHdrEnabled(bool) {}
        virtual void ApplyAppSettings(const ::MpcWin11::Config::AppSettings&) {}
        virtual void SelectChapter(int32_t) {}
        virtual void SelectAudioDevice(const std::wstring&) {}
        virtual void SetVideoColor(int32_t, int32_t, int32_t, int32_t) {}
        virtual bool TakeScreenshot(const std::wstring&) { return false; }
        virtual void SetAspectRatio(const std::wstring&) {}
        virtual void SetVideoRotate(int) {}
        virtual void SetVideoZoom(double) {}
        virtual void SetAudioDelayMs(int32_t) {}
        virtual void SetSubtitleDelayMs(int32_t) {}
        virtual void SetAbLoop(double, double) {}
        virtual void ClearAbLoop() {}
        virtual void CycleTrack(const std::wstring&) {}
        virtual void ToggleSubtitlesVisibility() {}
        virtual std::wstring GetVideoStatsSummary() const { return {}; }
        virtual std::wstring GetDisplayStatsOverlay(bool compact) const { (void)compact; return {}; }
        virtual void SetStatsOverlayEnabled(bool enabled, bool compact) { (void)enabled; (void)compact; }
        virtual void SetDisplayFps(double fps) { (void)fps; }
        virtual double GetVideoFps() const { return 0.0; }
        virtual std::vector<AudioDeviceInfo> GetAudioDevices() const { return {}; }

        virtual void Shutdown() = 0;
    };
}
