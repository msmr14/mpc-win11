#include "../src/core/CommandDispatcher.h"
#include "../src/core/PlaylistManager.h"

#include <cassert>
#include <iostream>
#include <string>

int main()
{
    using namespace MpcWin11::Core;

    // 1. CommandDispatcher defaults, execution, overrides, reset
    {
        CommandDispatcher disp;
        int hit = 0;
        disp.RegisterHandler(CommandId::PlayPause, [&]() { hit += 1; });
        disp.RegisterHandler(CommandId::ToggleFullscreen, [&]() { hit += 10; });

        assert(disp.ExecuteByHotkey(L"Space"));
        assert(hit == 1);
        assert(disp.ExecuteByHotkey(L"f")); // case-insensitive
        assert(hit == 11);

        // Apply override: remap PlayPause to Ctrl+P, clear ToggleFullscreen
        disp.ApplyOverrides(L"889=Ctrl+P;830=");
        assert(!disp.ExecuteByHotkey(L"Space"));
        assert(disp.ExecuteByHotkey(L"Ctrl+P"));
        assert(hit == 12);
        assert(!disp.ExecuteByHotkey(L"F"));

        // Reset restores defaults
        disp.ResetBindings();
        assert(disp.ExecuteByHotkey(L"Space"));
        assert(disp.ExecuteByHotkey(L"F"));
        assert(hit == 23);
    }

    // 2. PlaylistManager add, navigation, repeat modes
    {
        PlaylistManager pm;
        pm.Add(L"C:\\media\\a.mkv");
        pm.Add(L"C:\\media\\b.mkv");
        pm.Add(L"C:\\media\\c.mkv");
        assert(pm.Items().size() == 3);

        auto* first = pm.SelectAt(0);
        assert(first && first->PathOrUri == L"C:\\media\\a.mkv");
        auto* second = pm.Next();
        assert(second && second->PathOrUri == L"C:\\media\\b.mkv");
        auto* third = pm.Next();
        assert(third && third->PathOrUri == L"C:\\media\\c.mkv");

        // Repeat None: Next at end returns nullptr
        pm.SetRepeatMode(RepeatMode::None);
        assert(pm.Next() == nullptr);

        // Repeat All: Next wraps to index 0
        pm.SetRepeatMode(RepeatMode::All);
        auto* wrapped = pm.Next();
        assert(wrapped && wrapped->PathOrUri == L"C:\\media\\a.mkv");

        // Repeat One: Next stays on current item
        pm.SetRepeatMode(RepeatMode::One);
        auto* same = pm.Next();
        assert(same && same->PathOrUri == L"C:\\media\\a.mkv");

        pm.Clear();
        assert(pm.Items().empty());
    }

    std::cout << "ALL_CORE_TESTS_PASSED" << std::endl;
    return 0;
}
