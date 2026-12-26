#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace MpcWin11::Core
{
    enum class CommandId : uint32_t
    {
        // File & App
        OpenFile = 800,
        OpenFolder = 801,
        QuickOpenFile = 969,
        OpenUrl = 802,
        ReopenFile = 976,
        SaveImage = 806,
        GoToTime = 813,
        ShowMediaInfo = 814,
        OpenOptions = 816,
        AiPipeline = 850,
        ExitApp = 8160,

        // Playback
        PlayPause = 889,
        Play = 887,
        Pause = 888,
        Stop = 890,
        PrevFile = 921,
        NextFile = 922,
        FrameStepForward = 891,
        FrameStepBackward = 892,
        JumpForwardSmall = 897,
        JumpBackwardSmall = 898,
        JumpForwardMedium = 900,
        JumpBackwardMedium = 901,
        JumpForwardKeyframe = 902,
        JumpBackwardKeyframe = 903,
        IncreaseRate = 895,
        DecreaseRate = 894,
        ResetRate = 896,
        AbRepeatMarkA = 980,
        AbRepeatMarkB = 981,
        AbRepeatClear = 982,

        // Audio & Volume
        VolumeUp = 907,
        VolumeDown = 908,
        ToggleMute = 909,
        CycleAudio = 952,
        AudioDelayMinus = 905,
        AudioDelayPlus = 906,

        // Subtitles
        LoadSubtitle = 809,
        CycleSub = 954,
        ToggleSubVisibility = 955,
        SubtitleDelayMinus = 24000,
        SubtitleDelayPlus = 24001,

        // Video & View
        ToggleFullscreen = 830,
        ToggleStats = 831,
        ToggleVsr = 832,
        ZoomIn = 833,
        ZoomOut = 834,
        ZoomReset = 835,
        RotateCw = 836,
        ResetTransforms = 837,
        MinimalView = 827,
        NormalView = 829,
        ToggleAlwaysOnTop = 884,
        ToggleMenuBar = 815,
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
        bool IsDefaultHotkey(const std::wstring& hotkey) const;

        void SetHotkeyOverride(CommandId id, const std::wstring& hotkey);
        void ApplyOverrides(const std::wstring& serialized);
        void ResetBindings();
        std::wstring GetHotkey(CommandId id) const;
        const std::vector<CommandBinding>& GetBindings() const;

    private:
        void LoadDefaultBindings();
        static std::wstring NormalizeHotkey(const std::wstring& hotkey);

        std::vector<CommandBinding> m_bindings;
        std::unordered_map<uint32_t, Handler> m_handlers;
        std::unordered_map<std::wstring, CommandId> m_hotkeyMap;
        std::unordered_set<std::wstring> m_defaultHotkeys;
    };
}
