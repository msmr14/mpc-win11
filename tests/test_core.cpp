#include "../src/core/CommandDispatcher.h"
#include "../src/core/PlaylistManager.h"

#include <cassert>
#include <filesystem>
#include <fstream>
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
        assert(disp.IsDefaultHotkey(L"Space"));
        assert(disp.ExecuteByHotkey(L"Ctrl+P"));
        assert(hit == 12);
        assert(!disp.ExecuteByHotkey(L"F"));
        assert(disp.IsDefaultHotkey(L"F"));
        assert(!disp.IsDefaultHotkey(L"F5"));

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

    // 3. PlaylistManager ApplyPermutation, Shuffle Previous(), .pls & .xspf parsers
    {
        PlaylistManager pm;
        pm.Add(L"C:\\media\\one.mkv");
        pm.Add(L"C:\\media\\two.mkv");
        pm.Add(L"C:\\media\\three.mkv");
        pm.SelectAt(1);
        assert(pm.ApplyPermutation({ 2, 0, 1 }));
        assert(pm.Items()[0].PathOrUri == L"C:\\media\\three.mkv");
        assert(pm.Items()[1].PathOrUri == L"C:\\media\\one.mkv");
        assert(pm.Items()[2].PathOrUri == L"C:\\media\\two.mkv");
        assert(pm.CurrentIndex().has_value() && *pm.CurrentIndex() == 2);

        auto tmpDir = std::filesystem::temp_directory_path() / L"lg_test_pl";
        std::filesystem::create_directories(tmpDir);
        auto plsPath = tmpDir / L"test.pls";
        {
            std::ofstream out(plsPath, std::ios::binary);
            out << "[playlist]\r\nFile1=ep1.mkv\r\nTitle1=Episode One\r\nLength1=120\r\nNumberOfEntries=1\r\n";
        }
        assert(pm.LoadFromFile(plsPath.wstring()));
        assert(pm.Count() == 1);
        assert(pm.Items()[0].DisplayTitle == L"Episode One");
        assert(pm.Items()[0].DurationSeconds == 120.0);
        assert(pm.Items()[0].PathOrUri.find(L"ep1.mkv") != std::wstring::npos);

        auto xspfPath = tmpDir / L"test.xspf";
        {
            std::ofstream out(xspfPath, std::ios::binary);
            out << "<playlist><trackList><track><location>file:///C:/vids/a%20b.mp4</location><title>Alpha &amp; Beta</title></track></trackList></playlist>";
        }
        assert(pm.LoadFromFile(xspfPath.wstring()));
        assert(pm.Count() == 1);
        assert(pm.Items()[0].DisplayTitle == L"Alpha & Beta");
        assert(pm.Items()[0].PathOrUri == L"C:\\vids\\a b.mp4");
        std::filesystem::remove_all(tmpDir);
    }

    std::cout << "ALL_CORE_TESTS_PASSED" << std::endl;
    return 0;
}
