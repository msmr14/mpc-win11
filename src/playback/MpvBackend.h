#pragma once

#include "IPlaybackBackend.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef MPC_HAS_LIBMPV
struct mpv_handle;
#endif

namespace MpcWin11::Playback
{
    // Primary playback engine: libmpv + libplacebo (gpu-next) over D3D11 DXGI composition
    // attached to a WinUI 3 SwapChainPanel via ISwapChainPanelNative.
    // Guarded with MPC_HAS_LIBMPV so the solution compiles cleanly before dropping in
    // third_party/mpv headers and libmpv-2.dll.
    class MpvBackend final : public IPlaybackBackend
    {
    public:
        MpvBackend();
        ~MpvBackend() override;

        MpvBackend(const MpvBackend&) = delete;
        MpvBackend& operator=(const MpvBackend&) = delete;

        std::wstring Name() const override;
        bool IsAvailable() const override;

        bool Initialize(void* swapChainPanelInspectable, const PlaybackCallbacks& callbacks) override;
        void Resize(uint32_t pixelWidth, uint32_t pixelHeight, float dpiScale) override;

        void Open(const std::wstring& uriOrPath, bool autoPlay) override;
        void Play() override;
        void Pause() override;
        void Stop() override;
        void Seek(double seconds, bool exact) override;
        void FrameStep(int delta) override;

        void SetVolume(double percent) override;
        void SetMuted(bool muted) override;
        void SetRate(double rate) override;

        void SelectTrack(const std::wstring& kind, int64_t trackId) override;
        void SelectSecondarySubtitle(int64_t trackId) override;
        void LoadExternalSubtitle(const std::wstring& path) override;
        void ReloadSubtitles(int64_t trackId = -1) override;
        int64_t GetSelectedSubtitleTrackId() const override;
        void SetGlslShaders(const std::vector<std::wstring>& shaderPaths) override;
        void SetNvidiaVsrEnabled(bool enabled) override;
        void SetNvidiaTrueHdrEnabled(bool enabled) override;
        void ApplyAppSettings(const ::MpcWin11::Config::AppSettings& settings) override;
        void SelectChapter(int32_t chapterIndex) override;
        void SelectAudioDevice(const std::wstring& deviceName) override;
        void SetVideoColor(int32_t brightness, int32_t contrast, int32_t saturation, int32_t gamma) override;
        bool TakeScreenshot(const std::wstring& path) override;
        void SetAspectRatio(const std::wstring& aspect) override;
        void SetVideoRotate(int degrees) override;
        void SetVideoZoom(double zoom) override;
        void SetAudioDelayMs(int32_t delayMs) override;
        void SetSubtitleDelayMs(int32_t delayMs) override;
        void SetAbLoop(double aSeconds, double bSeconds) override;
        void ClearAbLoop() override;
        void CycleTrack(const std::wstring& kind) override;
        void ToggleSubtitlesVisibility() override;
        std::wstring GetVideoStatsSummary() const override;
        std::wstring GetDisplayStatsOverlay(bool compact) const override;
        void SetStatsOverlayEnabled(bool enabled, bool compact) override;
        void SetDisplayFps(double fps) override;
        double GetVideoFps() const override;
        std::vector<AudioDeviceInfo> GetAudioDevices() const override;

        void Shutdown() override;

    private:
        void SetState(PlaybackState state);
        void StatsWorkerLoop();
        std::wstring ComputeDisplayStatsOverlay(bool compact) const;
        static std::string WideToUtf8(const std::wstring& wide);
        static std::wstring Utf8ToWide(const std::string& utf8);

#ifdef MPC_HAS_LIBMPV
        void EventLoop();
        void EmitTrackList();
        void EmitChapterList();
        void EmitAudioDeviceList();
        bool AttachSwapChainFromMpv();
        void DetachSwapChain();

        mpv_handle* m_mpv = nullptr;
        std::thread m_eventThread;
#endif
        void* m_swapChainPanelNative = nullptr;
        PlaybackCallbacks m_callbacks{};
        mutable std::mutex m_mutex;
        std::atomic<bool> m_initialized{ false };
        std::atomic<bool> m_running{ false };
        PlaybackState m_state = PlaybackState::Idle;
        double m_volume = 100.0;
        bool m_muted = false;
        double m_rate = 1.0;
        std::atomic<bool> m_vsrEnabled{ true };
        int32_t m_vsrScaleMode = 0; // 0=Auto, 1=1.5x, 2=2.0x
        bool m_trueHdrEnabled = false;
        bool m_hasNvidiaGpu = false;
        std::atomic<int32_t> m_deviceRecoveryAttempts{ 0 };
        std::atomic<uint64_t> m_lastDeviceRecoveryMs{ 0 };
        bool m_screenshotIncludeSubs = true;
        bool m_dualSubEnabled = false;
        bool m_secondarySubManuallyChosen = false;
        std::wstring m_secondarySubLang = L"eng,en";
        std::vector<AudioDeviceInfo> m_audioDevices;
        std::wstring m_userHwdec = L"d3d11va";
        std::wstring m_customVideoFilter;
        std::wstring m_videoRenderer = L"gpu-next";
        std::atomic<int64_t> m_selectedSubTrackId{ -1 };
        uint32_t m_viewWidth = 1280;
        uint32_t m_viewHeight = 720;
        uint32_t m_appliedViewWidth = 0;
        uint32_t m_appliedViewHeight = 0;
        std::atomic<double> m_displayFps{ 0.0 };
        std::atomic<bool> m_statsEnabled{ false };
        std::atomic<bool> m_statsCompact{ false };
        std::thread m_statsThread;
        mutable std::mutex m_statsMutex;
        mutable std::mutex m_statsCvMutex;
        std::condition_variable m_statsCv;
        mutable std::wstring m_statsCache;
    };
}
