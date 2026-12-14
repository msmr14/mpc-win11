#include "MfFallbackBackend.h"

#include <algorithm>

namespace MpcWin11::Playback
{
    MfFallbackBackend::MfFallbackBackend() = default;

    MfFallbackBackend::~MfFallbackBackend()
    {
        Shutdown();
    }

    std::wstring MfFallbackBackend::Name() const
    {
        return L"Windows Media Foundation (Fallback)";
    }

    bool MfFallbackBackend::IsAvailable() const
    {
        return true;
    }

    void MfFallbackBackend::SetState(PlaybackState state)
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

    bool MfFallbackBackend::Initialize(void* swapChainPanelInspectable, const PlaybackCallbacks& callbacks)
    {
        (void)swapChainPanelInspectable;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_callbacks = callbacks;
        }
        m_initialized.store(true);
        SetState(PlaybackState::Idle);
        return true;
    }

    void MfFallbackBackend::Resize(uint32_t pixelWidth, uint32_t pixelHeight, float dpiScale)
    {
        (void)pixelWidth;
        (void)pixelHeight;
        (void)dpiScale;
    }

    void MfFallbackBackend::Open(const std::wstring& uriOrPath, bool autoPlay)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_currentUri = uriOrPath;
            m_position = 0.0;
        }
        SetState(PlaybackState::Loading);
        // Hook point: bind Windows.Media.Core.MediaSource::CreateFromUri (resolved file:/// URI
        // for unpackaged builds) to the UI MediaPlayerElement instance.
        SetState(autoPlay ? PlaybackState::Playing : PlaybackState::Paused);
    }

    void MfFallbackBackend::Play()
    {
        if (m_initialized.load())
        {
            SetState(PlaybackState::Playing);
        }
    }

    void MfFallbackBackend::Pause()
    {
        if (m_initialized.load())
        {
            SetState(PlaybackState::Paused);
        }
    }

    void MfFallbackBackend::Stop()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_position = 0.0;
        }
        SetState(PlaybackState::Stopped);
    }

    void MfFallbackBackend::Seek(double seconds, bool exact)
    {
        (void)exact;
        PlaybackCallbacks cb;
        double dur = 0.0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_position = std::max(0.0, seconds);
            dur = m_duration;
            cb = m_callbacks;
        }
        if (cb.OnPositionChanged)
        {
            cb.OnPositionChanged(m_position, dur);
        }
    }

    void MfFallbackBackend::FrameStep(int delta)
    {
        // Media Foundation fallback approximates frame step as ~1/30s.
        double nextPos = 0.0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            nextPos = std::max(0.0, m_position + (delta * (1.0 / 30.0)));
        }
        Seek(nextPos, true);
    }

    void MfFallbackBackend::SetVolume(double percent)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_volume = std::clamp(percent, 0.0, 100.0);
    }

    void MfFallbackBackend::SetMuted(bool muted)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_muted = muted;
    }

    void MfFallbackBackend::SetRate(double rate)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rate = std::clamp(rate, 0.25, 4.0);
    }

    void MfFallbackBackend::SelectTrack(const std::wstring& kind, int64_t trackId)
    {
        (void)kind;
        (void)trackId;
    }

    void MfFallbackBackend::LoadExternalSubtitle(const std::wstring& path)
    {
        (void)path;
    }

    void MfFallbackBackend::SetGlslShaders(const std::vector<std::wstring>& shaderPaths)
    {
        (void)shaderPaths;
        PlaybackCallbacks cb;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            cb = m_callbacks;
        }
        if (cb.OnError && !shaderPaths.empty())
        {
            cb.OnError(L"GLSL shaders require the libmpv (gpu-next) backend.");
        }
    }

    void MfFallbackBackend::Shutdown()
    {
        m_initialized.store(false);
        SetState(PlaybackState::Idle);
    }
}
