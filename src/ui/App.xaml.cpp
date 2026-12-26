#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "../config/SettingsStore.h"
#include "../core/Logger.h"

#include <cstdio>
#include <exception>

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

        LONG WINAPI CrashUnhandledExceptionFilter(EXCEPTION_POINTERS* info)
        {
            wchar_t buf[256]{};
            DWORD code = (info && info->ExceptionRecord) ? info->ExceptionRecord->ExceptionCode : 0;
            void* addr = (info && info->ExceptionRecord) ? info->ExceptionRecord->ExceptionAddress : nullptr;
            std::swprintf(buf, _countof(buf), L"SEH crash: code=0x%08lX addr=%p", code, addr);
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Fatal, "Crash", buf);
            std::wstring dmp = ::MpcWin11::Core::Logger::WriteCrashMinidump(info);
            if (!dmp.empty())
            {
                ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Fatal, "Crash", L"Minidump written: " + dmp);
            }
            return EXCEPTION_CONTINUE_SEARCH;
        }
    }

    App::App()
    {
        try
        {
            ::MpcWin11::Config::SettingsStore initStore;
            ::MpcWin11::Core::Logger::Initialize(initStore.GetDataDirectory());
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Info, "App", L"Starting Lightgate Player");
        }
        catch (...) {}

        SetUnhandledExceptionFilter(CrashUnhandledExceptionFilter);
        std::set_terminate([]()
        {
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Fatal, "Crash", L"std::terminate invoked (uncaught C++ exception)");
            std::abort();
        });

        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            try
            {
                wchar_t hrBuf[64]{};
                std::swprintf(hrBuf, _countof(hrBuf), L" (HRESULT 0x%08lX)", static_cast<unsigned long>(e.Exception().value));
                ::MpcWin11::Core::Logger::Log(
                    ::MpcWin11::Core::LogLevel::Fatal,
                    "XamlUnhandled",
                    std::wstring{ e.Message().c_str() } + hrBuf);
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
                    ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Warn, "SingleInstance", L"Mutex already held but no main HWND found; exiting");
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
