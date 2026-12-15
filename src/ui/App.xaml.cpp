#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::MpcWin11::implementation
{
    App::App()
    {
#if defined _DEBUG && !defined DISABLE_XAML_GENERATED_BREAK_ON_UNHANDLED_EXCEPTION
        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            if (IsDebuggerPresent())
            {
                auto errorMessage = e.Message();
                __debugbreak();
            }
        });
#endif
    }

    void App::OnLaunched(LaunchActivatedEventArgs const&)
    {
        auto mainWindow = make_self<MainWindow>();
        m_window = *mainWindow;
        m_window.Activate();

        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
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
