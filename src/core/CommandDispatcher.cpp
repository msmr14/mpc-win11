#include "CommandDispatcher.h"

#include <algorithm>
#include <cwctype>

namespace MpcWin11::Core
{
    CommandDispatcher::CommandDispatcher()
    {
        LoadDefaultBindings();
    }

    std::wstring CommandDispatcher::NormalizeHotkey(const std::wstring& hotkey)
    {
        std::wstring out;
        out.reserve(hotkey.size());
        for (wchar_t ch : hotkey)
        {
            if (ch != L' ' && ch != L'\t')
            {
                out.push_back(static_cast<wchar_t>(std::towlower(ch)));
            }
        }
        return out;
    }

    void CommandDispatcher::LoadDefaultBindings()
    {
        m_bindings = {
            { CommandId::OpenFile, L"Ctrl+O", L"Open File" },
            { CommandId::OpenFolder, L"Ctrl+Shift+O", L"Open Folder" },
            { CommandId::OpenUrl, L"Ctrl+Q", L"Open URL" },
            { CommandId::SaveImage, L"Alt+I", L"Save Screenshot" },
            { CommandId::GoToTime, L"Ctrl+G", L"Go to Time" },
            { CommandId::ShowMediaInfo, L"Shift+F10", L"MediaInfo" },
            { CommandId::OpenOptions, L"O", L"Options" },
            { CommandId::AiPipeline, L"Ctrl+Shift+S", L"AI Subtitles & Chapters" },

            { CommandId::PlayPause, L"Space", L"Play / Pause" },
            { CommandId::Stop, L"Ctrl+S", L"Stop" },
            { CommandId::PrevFile, L"PageUp", L"Previous File" },
            { CommandId::NextFile, L"PageDown", L"Next File" },
            { CommandId::FrameStepForward, L"Ctrl+Right", L"Frame Step Forward" },
            { CommandId::FrameStepBackward, L"Ctrl+Left", L"Frame Step Backward" },
            { CommandId::JumpForwardSmall, L"Shift+Right", L"Jump Forward (Small)" },
            { CommandId::JumpBackwardSmall, L"Shift+Left", L"Jump Backward (Small)" },
            { CommandId::JumpForwardMedium, L"Right", L"Jump Forward (Medium)" },
            { CommandId::JumpBackwardMedium, L"Left", L"Jump Backward (Medium)" },
            { CommandId::JumpForwardKeyframe, L"Ctrl+Shift+Right", L"Jump Forward (Large)" },
            { CommandId::JumpBackwardKeyframe, L"Ctrl+Shift+Left", L"Jump Backward (Large)" },
            { CommandId::IncreaseRate, L"Ctrl+Up", L"Increase Speed" },
            { CommandId::DecreaseRate, L"Ctrl+Down", L"Decrease Speed" },
            { CommandId::ResetRate, L"Back", L"Reset Speed (1x)" },
            { CommandId::AbRepeatMarkA, L"[", L"A-B Loop Start" },
            { CommandId::AbRepeatMarkB, L"]", L"A-B Loop End" },
            { CommandId::AbRepeatClear, L"\\", L"A-B Loop Clear" },

            { CommandId::VolumeUp, L"Up", L"Volume Up" },
            { CommandId::VolumeDown, L"Down", L"Volume Down" },
            { CommandId::ToggleMute, L"M", L"Mute" },
            { CommandId::CycleAudio, L"A", L"Cycle Audio Track" },
            { CommandId::AudioDelayMinus, L"-", L"Audio Delay -" },
            { CommandId::AudioDelayPlus, L"=", L"Audio Delay +" },

            { CommandId::LoadSubtitle, L"Ctrl+L", L"Load Subtitle" },
            { CommandId::CycleSub, L"S", L"Cycle Subtitle Track" },
            { CommandId::ToggleSubVisibility, L"W", L"Toggle Subtitles" },
            { CommandId::SubtitleDelayMinus, L"F1", L"Subtitle Delay -" },
            { CommandId::SubtitleDelayPlus, L"F2", L"Subtitle Delay +" },

            { CommandId::ToggleFullscreen, L"F", L"Toggle Fullscreen" },
            { CommandId::ToggleStats, L"Ctrl+J", L"Display Stats" },
            { CommandId::ToggleVsr, L"V", L"Toggle RTX VSR" },
            { CommandId::ZoomIn, L"NumPad9", L"Zoom In" },
            { CommandId::ZoomOut, L"NumPad1", L"Zoom Out" },
            { CommandId::ZoomReset, L"NumPad5", L"Zoom Reset" },
            { CommandId::RotateCw, L"Alt+R", L"Rotate 90 deg" },
            { CommandId::ResetTransforms, L"Ctrl+R", L"Reset Video & Loop" },
            { CommandId::ToggleAlwaysOnTop, L"Ctrl+A", L"Always on Top" },
            { CommandId::ToggleMenuBar, L"Ctrl+0", L"Toggle Menu Bar" },
            { CommandId::ToggleSeekBar, L"Ctrl+1", L"Toggle Seek Bar" },
            { CommandId::ToggleControls, L"Ctrl+2", L"Toggle Controls" },
            { CommandId::TogglePlaylist, L"Ctrl+7", L"Toggle Playlist" }
        };

        m_hotkeyMap.clear();
        m_defaultHotkeys.clear();
        for (const auto& binding : m_bindings)
        {
            if (!binding.Hotkey.empty())
            {
                std::wstring norm = NormalizeHotkey(binding.Hotkey);
                m_hotkeyMap[norm] = binding.Id;
                m_defaultHotkeys.insert(norm);
            }
        }
    }

    void CommandDispatcher::RegisterHandler(CommandId id, Handler handler)
    {
        m_handlers[static_cast<uint32_t>(id)] = std::move(handler);
    }

    bool CommandDispatcher::Execute(CommandId id) const
    {
        auto it = m_handlers.find(static_cast<uint32_t>(id));
        if (it == m_handlers.end() || !it->second)
        {
            return false;
        }
        it->second();
        return true;
    }

    bool CommandDispatcher::ExecuteByHotkey(const std::wstring& hotkey) const
    {
        auto it = m_hotkeyMap.find(NormalizeHotkey(hotkey));
        if (it == m_hotkeyMap.end())
        {
            return false;
        }
        return Execute(it->second);
    }

    bool CommandDispatcher::IsDefaultHotkey(const std::wstring& hotkey) const
    {
        return m_defaultHotkeys.find(NormalizeHotkey(hotkey)) != m_defaultHotkeys.end();
    }

    void CommandDispatcher::SetHotkeyOverride(CommandId id, const std::wstring& hotkey)
    {
        for (auto& binding : m_bindings)
        {
            if (binding.Id == id)
            {
                if (!binding.Hotkey.empty())
                {
                    m_hotkeyMap.erase(NormalizeHotkey(binding.Hotkey));
                }
                binding.Hotkey = hotkey;
                if (!hotkey.empty())
                {
                    m_hotkeyMap[NormalizeHotkey(hotkey)] = id;
                }
                break;
            }
        }
    }

    void CommandDispatcher::ApplyOverrides(const std::wstring& serialized)
    {
        LoadDefaultBindings();
        if (serialized.empty()) return;
        size_t pos = 0;
        while (pos < serialized.size())
        {
            size_t semi = serialized.find(L';', pos);
            std::wstring part = (semi == std::wstring::npos) ? serialized.substr(pos) : serialized.substr(pos, semi - pos);
            size_t eq = part.find(L'=');
            if (eq != std::wstring::npos && eq > 0)
            {
                try
                {
                    uint32_t rawId = static_cast<uint32_t>(std::stoul(part.substr(0, eq)));
                    std::wstring hk = part.substr(eq + 1);
                    SetHotkeyOverride(static_cast<CommandId>(rawId), hk);
                }
                catch (...) {}
            }
            if (semi == std::wstring::npos) break;
            pos = semi + 1;
        }
    }

    void CommandDispatcher::ResetBindings()
    {
        LoadDefaultBindings();
    }

    std::wstring CommandDispatcher::GetHotkey(CommandId id) const
    {
        for (const auto& binding : m_bindings)
        {
            if (binding.Id == id)
            {
                return binding.Hotkey;
            }
        }
        return {};
    }

    const std::vector<CommandBinding>& CommandDispatcher::GetBindings() const
    {
        return m_bindings;
    }
}
