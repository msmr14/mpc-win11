#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "../config/SettingsStore.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::MpcWin11::implementation
{
    namespace
    {
        constexpr ULONG_PTR kCopyDataOpenMedia = 0x4D504331;
        HANDLE s_singleInstanceMutex = nullptr;

        BOOL CALLBACK FindExistingMainWindowProc(HWND hwnd, LPARAM lParam)
        {
            if (GetPropW(hwnd, L"MpcWin11_MainHwnd") != nullptr)
            {
                *reinterpret_cast<HWND*>(lParam) = hwnd;
                return FALSE;
            }
            return TRUE;
        }
    }

    App::App()
    {
        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            try
            {
                ::MpcWin11::Config::SettingsStore store;
                std::wstring logPath = store.GetSettingsFilePath() + L".crash.log";
                HANDLE h = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE)
                {
                    std::wstring msg = L"[UnhandledException] " + std::wstring{ e.Message().c_str() } + L"\r\n";
                    int n = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.size()), nullptr, 0, nullptr, nullptr);
                    if (n > 0)
                    {
                        std::string u8(static_cast<size_t>(n), '\0');
                        WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.size()), u8.data(), n, nullptr, nullptr);
                        DWORD written = 0;
                        WriteFile(h, u8.data(), static_cast<DWORD>(u8.size()), &written, nullptr);
                    }
                    CloseHandle(h);
                }
            }
            catch (...) {}
#if defined _DEBUG && !defined DISABLE_XAML_GENERATED_BREAK_ON_UNHANDLED_EXCEPTION
            if (IsDebuggerPresent())
            {
                __debugbreak();
            }
#endif
        });
    }

    void App::OnLaunched(LaunchActivatedEventArgs const&)
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

        ::MpcWin11::Config::SettingsStore settingsStore;
        settingsStore.Load();
        if (settingsStore.Data().SingleInstance)
        {
            s_singleInstanceMutex = CreateMutexW(nullptr, FALSE, L"Local\\MpcWin11_SingleInstance_Mutex");
            if (s_singleInstanceMutex && GetLastError() == ERROR_ALREADY_EXISTS)
            {
                HWND existingHwnd = nullptr;
                for (int attempt = 0; attempt < 20 && !existingHwnd; ++attempt)
                {
                    EnumWindows(FindExistingMainWindowProc, reinterpret_cast<LPARAM>(&existingHwnd));
                    if (!existingHwnd) Sleep(100);
                }
                if (!existingHwnd)
                {
                    // Another instance owns the mutex but never published its window:
                    // exit instead of creating a duplicate instance that would clobber settings.json.
                    if (argv) LocalFree(argv);
                    Exit();
                    return;
                }
                if (existingHwnd)
                {
                    if (argv && argc > 1)
                    {
                        for (int i = 1; i < argc; ++i)
                        {
                            if (argv[i] && argv[i][0] != L'\0')
                            {
                                std::wstring arg{ argv[i] };
                                COPYDATASTRUCT cds{};
                                cds.dwData = kCopyDataOpenMedia;
                                cds.cbData = static_cast<DWORD>((arg.size() + 1) * sizeof(wchar_t));
                                cds.lpData = const_cast<wchar_t*>(arg.c_str());
                                SendMessageW(existingHwnd, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds));
                            }
                        }
                    }
                    else
                    {
                        if (IsIconic(existingHwnd)) ShowWindow(existingHwnd, SW_RESTORE);
                        SetForegroundWindow(existingHwnd);
                    }
                    if (argv) LocalFree(argv);
                    Exit();
                    return;
                }
            }
        }

        auto mainWindow = make_self<MainWindow>();
        m_window = *mainWindow;
        m_window.Activate();

        if (argv)
        {
            bool openedFirst = false;
            for (int i = 1; i < argc; ++i)
            {
                if (argv[i] && argv[i][0] != L'\0')
                {
                    if (!openedFirst)
                    {
                        mainWindow->OpenMediaUri(std::wstring{ argv[i] }, true);
                        openedFirst = true;
                    }
                    else
                    {
                        mainWindow->AddToPlaylist(std::wstring{ argv[i] });
                    }
                }
            }
            LocalFree(argv);
        }
    }
}
