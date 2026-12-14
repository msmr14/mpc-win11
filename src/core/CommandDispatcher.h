#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace MpcWin11::Core
{
    enum class CommandId : uint32_t
    {
        // File & App
        OpenFile = 800,
        QuickOpenFile = 969,
        OpenUrl = 802,
        ReopenFile = 976,
        SaveImage = 806,
        ShowMediaInfo = 814,
        OpenOptions = 816,
        ExitApp = 8160,

        // Playback
        PlayPause = 889,
        Play = 887,
        Pause = 888,
        Stop = 890,
        FrameStepForward = 891,
        FrameStepBackward = 892,
        JumpForwardMedium = 900,
        JumpBackwardMedium = 901,
        JumpForwardKeyframe = 902,
        JumpBackwardKeyframe = 903,
        IncreaseRate = 895,
        DecreaseRate = 894,
        ResetRate = 896,
        AbRepeatMarkA = 980,
        AbRepeatMarkB = 981,

        // Audio & Volume
        VolumeUp = 907,
        VolumeDown = 908,
        ToggleMute = 909,

        // Subtitles
        LoadSubtitle = 809,
        SubtitleDelayMinus = 24000,
        SubtitleDelayPlus = 24001,

        // View & Window
        ToggleFullscreen = 830,
        MinimalView = 827,
        NormalView = 829,
        ToggleAlwaysOnTop = 884,
        ToggleSeekBar = 817,
        ToggleControls = 818,
        ToggleInfoPanel = 819,
        TogglePlaylist = 824
    };

    struct CommandBinding
    {
        CommandId Id = CommandId::PlayPause;
        std::wstring Hotkey;      // Canonical string, e.g. L"Space", L"Ctrl+Right"
        std::wstring Description;
    };

    // Routes canonical MPC-HC commands and hotkeys to registered handlers.
    class CommandDispatcher
    {
    public:
        using Handler = std::function<void()>;

        CommandDispatcher();

        void RegisterHandler(CommandId id, Handler handler);
        bool Execute(CommandId id) const;
        bool ExecuteByHotkey(const std::wstring& hotkey) const;

        void SetHotkeyOverride(CommandId id, const std::wstring& hotkey);
        std::wstring GetHotkey(CommandId id) const;
        const std::vector<CommandBinding>& GetBindings() const;

    private:
        void LoadDefaultBindings();
        static std::wstring NormalizeHotkey(const std::wstring& hotkey);

        std::vector<CommandBinding> m_bindings;
        std::unordered_map<uint32_t, Handler> m_handlers;
        std::unordered_map<std::wstring, CommandId> m_hotkeyMap;
    };
}
