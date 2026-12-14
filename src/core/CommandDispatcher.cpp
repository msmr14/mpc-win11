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
            { CommandId::QuickOpenFile, L"Ctrl+Q", L"Quick Open File" },
            { CommandId::OpenUrl, L"Ctrl+U", L"Open URL" },
            { CommandId::ReopenFile, L"Ctrl+E", L"Reopen File" },
            { CommandId::SaveImage, L"Alt+I", L"Save Image" },
            { CommandId::ShowMediaInfo, L"Shift+F10", L"MediaInfo" },
            { CommandId::OpenOptions, L"O", L"Options" },
            { CommandId::ExitApp, L"Alt+X", L"Exit" },

            { CommandId::PlayPause, L"Space", L"Play / Pause" },
            { CommandId::FrameStepForward, L"Ctrl+Right", L"Frame Step Forward" },
            { CommandId::FrameStepBackward, L"Ctrl+Left", L"Frame Step Backward" },
            { CommandId::JumpForwardMedium, L"Right", L"Jump Forward (Medium)" },
            { CommandId::JumpBackwardMedium, L"Left", L"Jump Backward (Medium)" },
            { CommandId::JumpForwardKeyframe, L"Shift+Right", L"Jump Forward (Keyframe)" },
            { CommandId::JumpBackwardKeyframe, L"Shift+Left", L"Jump Backward (Keyframe)" },
            { CommandId::IncreaseRate, L"Ctrl+Up", L"Increase Playback Rate" },
            { CommandId::DecreaseRate, L"Ctrl+Down", L"Decrease Playback Rate" },
            { CommandId::ResetRate, L"Ctrl+R", L"Reset Playback Rate" },
            { CommandId::AbRepeatMarkA, L"[", L"A-B Repeat Start" },
            { CommandId::AbRepeatMarkB, L"]", L"A-B Repeat End" },

            { CommandId::VolumeUp, L"Up", L"Volume Up" },
            { CommandId::VolumeDown, L"Down", L"Volume Down" },
            { CommandId::ToggleMute, L"Ctrl+M", L"Mute" },

            { CommandId::LoadSubtitle, L"Ctrl+L", L"Load Subtitle" },
            { CommandId::SubtitleDelayMinus, L"F1", L"Subtitle Delay -" },
            { CommandId::SubtitleDelayPlus, L"F2", L"Subtitle Delay +" },

            { CommandId::ToggleFullscreen, L"Alt+Enter", L"Toggle Fullscreen" },
            { CommandId::MinimalView, L"1", L"Minimal View" },
            { CommandId::NormalView, L"3", L"Normal View (100%)" },
            { CommandId::ToggleAlwaysOnTop, L"Ctrl+A", L"Always on Top" },
            { CommandId::ToggleSeekBar, L"Ctrl+1", L"Toggle Seek Bar" },
            { CommandId::ToggleControls, L"Ctrl+2", L"Toggle Controls" },
            { CommandId::ToggleInfoPanel, L"Ctrl+3", L"Toggle Info Panel" },
            { CommandId::TogglePlaylist, L"Ctrl+7", L"Toggle Playlist" }
        };

        m_hotkeyMap.clear();
        for (const auto& binding : m_bindings)
        {
            if (!binding.Hotkey.empty())
            {
                m_hotkeyMap[NormalizeHotkey(binding.Hotkey)] = binding.Id;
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
