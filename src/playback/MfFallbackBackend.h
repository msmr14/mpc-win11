#pragma once

#include "IPlaybackBackend.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace MpcWin11::Playback
{
    // Zero-dependency baseline/fallback backend backed by Windows Media Foundation
    // (WinUI 3 MediaPlayerElement / Windows.Media.Playback.MediaPlayer).
    class MfFallbackBackend final : public IPlaybackBackend
    {
    public:
        MfFallbackBackend();
        ~MfFallbackBackend() override;

        MfFallbackBackend(const MfFallbackBackend&) = delete;
        MfFallbackBackend& operator=(const MfFallbackBackend&) = delete;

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
        void LoadExternalSubtitle(const std::wstring& path) override;
        void SetGlslShaders(const std::vector<std::wstring>& shaderPaths) override;

        void Shutdown() override;

    private:
        void SetState(PlaybackState state);

        mutable std::mutex m_mutex;
        PlaybackCallbacks m_callbacks{};
        std::atomic<bool> m_initialized{ false };
        PlaybackState m_state = PlaybackState::Idle;
        double m_volume = 100.0;
        bool m_muted = false;
        double m_rate = 1.0;
        double m_position = 0.0;
        double m_duration = 0.0;
        std::wstring m_currentUri;
    };
}
