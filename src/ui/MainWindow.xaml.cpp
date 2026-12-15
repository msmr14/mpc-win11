#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include "SettingsWindow.xaml.h"
#include "../core/Localization.h"
#include "../playback/MpvBackend.h"
#include "../playback/MfFallbackBackend.h"
#include "../../resource.h"
#include <winrt/Microsoft.UI.Xaml.Automation.h>

#include <ShlObj.h>
#include <algorithm>
#include <climits>
#include <limits>
#include <cmath>
#include <cstdio>
#include <thread>

using namespace winrt;
using namespace Microsoft::UI;
using namespace Microsoft::UI::Windowing;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Controls::Primitives;
using namespace Microsoft::UI::Xaml::Input;
using namespace Windows::Storage::Pickers;

namespace winrt::MpcWin11::implementation
{
    namespace
    {
        constexpr UINT kThumbBtnPrev = 2001;
        constexpr UINT kThumbBtnStop = 2002;
        constexpr UINT kThumbBtnPlayPause = 2003;
        constexpr UINT kThumbBtnNext = 2004;
        constexpr UINT kThumbBtnFullscreen = 2005;
        constexpr UINT_PTR kThumbSubclassId = 0x4D504331;
        constexpr ULONG_PTR kCopyDataOpenMedia = 0x4D504331;
        constexpr ULONG_PTR kCopyDataAddToPlaylist = 0x4D504332;

        UINT s_taskbarCreatedMsg = 0;

        LRESULT CALLBACK ThumbBarSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR dwRefData)
        {
            auto* owner = reinterpret_cast<MainWindow*>(dwRefData);
            if (owner)
            {
                if (s_taskbarCreatedMsg != 0 && uMsg == s_taskbarCreatedMsg)
                {
                    owner->SetupTaskbarThumbButtons(hWnd);
                }
                else if (uMsg == WM_COPYDATA && lParam != 0)
                {
                    auto* cds = reinterpret_cast<COPYDATASTRUCT const*>(lParam);
                    if ((cds->dwData == kCopyDataOpenMedia || cds->dwData == kCopyDataAddToPlaylist) && cds->lpData &&
                        cds->cbData >= sizeof(wchar_t) && cds->cbData <= 4096 &&
                        (cds->cbData % sizeof(wchar_t)) == 0)
                    {
                        const bool openMedia = cds->dwData == kCopyDataOpenMedia;
                        size_t wcharCount = cds->cbData / sizeof(wchar_t);
                        const wchar_t* raw = static_cast<const wchar_t*>(cds->lpData);
                        size_t safeLen = wcsnlen(raw, wcharCount);
                        std::wstring path(raw, safeLen);
                        if (!path.empty())
                        {
                            auto weak = owner->get_weak();
                            if (auto dispatcher = owner->DispatcherQueue())
                            {
                                dispatcher.TryEnqueue([weak, path = std::move(path), hWnd, openMedia]()
                                {
                                    if (auto strong = weak.get())
                                    {
                                        ActivateExistingWindow(hWnd);
                                        if (openMedia)
                                        {
                                            strong->OpenMediaUri(path, true);
                                        }
                                        else
                                        {
                                            // Forwarded extra file: playlist only, no auto-select/open (cf. App first-launch).
                                            strong->AddToPlaylist(path);
                                        }
                                    }
                                });
                            }
                        }
                        return TRUE;
                    }
                }
                else if (uMsg == WM_COMMAND && HIWORD(wParam) == THBN_CLICKED)
                {
                    auto id = LOWORD(wParam);
                    auto weak = owner->get_weak();
                    if (auto dispatcher = owner->DispatcherQueue())
                    {
                        dispatcher.TryEnqueue([weak, id]()
                        {
                            if (auto strong = weak.get())
                            {
                                switch (id)
                                {
                                case kThumbBtnPrev:       strong->Previous_Click(nullptr, nullptr); break;
                                case kThumbBtnStop:       strong->Stop_Click(nullptr, nullptr); break;
                                case kThumbBtnPlayPause:  strong->PlayPause_Click(nullptr, nullptr); break;
                                case kThumbBtnNext:       strong->Next_Click(nullptr, nullptr); break;
                                case kThumbBtnFullscreen: strong->ToggleFullscreen_Click(nullptr, nullptr); break;
                                default: break;
                                }
                            }
                        });
                    }
                    return 0;
                }
            }
            return DefSubclassProc(hWnd, uMsg, wParam, lParam);
        }
    }

    void ActivateExistingWindow(HWND hwnd)
    {
        if (!hwnd || !IsWindow(hwnd))
        {
            return;
        }
        if (IsIconic(hwnd))
        {
            ShowWindow(hwnd, SW_RESTORE);
        }
        else if (!IsWindowVisible(hwnd))
        {
            ShowWindow(hwnd, SW_SHOW);
        }
        BringWindowToTop(hwnd);
        if (SetForegroundWindow(hwnd))
        {
            return;
        }
        // Foreground lock refused (this process is not the foreground process):
        // flash the taskbar button so the user can activate the window themselves.
        // Deliberately no AttachThreadInput hack — keep this path minimal and safe.
        FLASHWINFO flash{};
        flash.cbSize = sizeof(flash);
        flash.hwnd = hwnd;
        flash.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
        flash.uCount = 5;
        flash.dwTimeout = 0;
        FlashWindowEx(&flash);
    }

    MainWindow::MainWindow()
    {
        InitializeComponent();
        ConfigureWindowChrome();

        m_settingsStore.Load();
        m_settingsStore.LoadPositions();
        // Set language before InitializeBackend so its fallback InfoBar is localized;
        // ApplySettings re-applies the same language.
        ::MpcWin11::Core::Localization::SetLanguage(m_settingsStore.Data().UiLanguage);

        auto dispatcher = DispatcherQueue();
        auto weak = get_weak();
        m_playlistManager.SetOnChanged([weak, dispatcher]()
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak]()
                {
                    if (auto strong = weak.get())
                    {
                        strong->RefreshPlaylistView();
                    }
                });
            }
        });

        RegisterCommandHandlers();
        InitializeBackend();
        ApplySettings(true);

        Closed({ this, &MainWindow::OnWindowClosed });
        Activated({ this, &MainWindow::OnWindowActivated });
        if (auto volumeFlyout = VolumeButton().Flyout())
        {
            volumeFlyout.Opened({ this, &MainWindow::VolumeFlyout_Opened });
        }
    }

    MainWindow::~MainWindow()
    {
        if (m_subclassedHwnd)
        {
            RemovePropW(m_subclassedHwnd, L"MpcWin11_MainHwnd");
            RemoveWindowSubclass(m_subclassedHwnd, ThumbBarSubclassProc, kThumbSubclassId);
            m_subclassedHwnd = nullptr;
        }
        if (m_thumbImageList)
        {
            ImageList_Destroy(m_thumbImageList);
            m_thumbImageList = nullptr;
        }
        SetThreadExecutionState(ES_CONTINUOUS);
        if (m_cursorHidden)
        {
            while (ShowCursor(TRUE) < 0) {}
            m_cursorHidden = false;
        }
        if (m_backend)
        {
            m_backend->Shutdown();
            m_backend.reset();
        }
    }

    void MainWindow::ConfigureWindowChrome()
    {
        ExtendsContentIntoTitleBar(true);
        SetTitleBar(AppTitleBar());

        auto windowNative{ try_as<::IWindowNative>() };
        if (windowNative)
        {
            HWND hwnd{ nullptr };
            if (SUCCEEDED(windowNative->get_WindowHandle(&hwnd)) && hwnd)
            {
                WindowId windowId = GetWindowIdFromWindow(hwnd);
                m_appWindow = AppWindow::GetFromWindowId(windowId);
                if (m_appWindow)
                {
                    auto titleBar = m_appWindow.TitleBar();
                    titleBar.ExtendsContentIntoTitleBar(true);
                    titleBar.ButtonBackgroundColor(Colors::Transparent());
                    titleBar.ButtonInactiveBackgroundColor(Colors::Transparent());

                    HICON hIconBig = static_cast<HICON>(::LoadImageW(
                        GetModuleHandleW(nullptr),
                        MAKEINTRESOURCEW(IDI_APP_ICON),
                        IMAGE_ICON,
                        GetSystemMetrics(SM_CXICON),
                        GetSystemMetrics(SM_CYICON),
                        LR_DEFAULTCOLOR | LR_SHARED));
                    HICON hIconSmall = static_cast<HICON>(::LoadImageW(
                        GetModuleHandleW(nullptr),
                        MAKEINTRESOURCEW(IDI_APP_ICON),
                        IMAGE_ICON,
                        GetSystemMetrics(SM_CXSMICON),
                        GetSystemMetrics(SM_CYSMICON),
                        LR_DEFAULTCOLOR | LR_SHARED));
                    if (hIconBig)
                    {
                        m_appWindow.SetIcon(GetIconIdFromIcon(hIconBig));
                        ::SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIconBig));
                    }
                    if (hIconSmall)
                    {
                        ::SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIconSmall));
                    }

                    // Mark this HWND as the main window before any optional taskbar init,
                    // so a second (single-instance-blocked) process can find and forward to it.
                    SetPropW(hwnd, L"MpcWin11_MainHwnd", reinterpret_cast<HANDLE>(1));

                    // Initialize Windows 11 taskbar progress indicator & thumb buttons (ITaskbarList3)
                    winrt::com_ptr<ITaskbarList3> tb;
                    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(tb.put()))) && tb)
                    {
                        if (SUCCEEDED(tb->HrInit()))
                        {
                            m_taskbarList = std::move(tb);
                            s_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarButtonCreated");
                            if (SetWindowSubclass(hwnd, ThumbBarSubclassProc, kThumbSubclassId, reinterpret_cast<DWORD_PTR>(this)))
                            {
                                m_subclassedHwnd = hwnd;
                            }
                            SetupTaskbarThumbButtons(hwnd);
                            InitializeWindowSmtc(hwnd);
                        }
                    }
                }
            }
        }
    }

    void MainWindow::RegisterCommandHandlers()
    {
        using ::MpcWin11::Core::CommandId;

        m_commandDispatcher.RegisterHandler(CommandId::OpenFile, [this]() { OpenFile_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::OpenUrl, [this]() { OpenUrl_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::SaveImage, [this]() { SaveImage_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ShowMediaInfo, [this]() { MediaInfo_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::OpenOptions, [this]() { OpenSettings_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ExitApp, [this]() { Exit_Click(nullptr, nullptr); });

        m_commandDispatcher.RegisterHandler(CommandId::PlayPause, [this]() { PlayPause_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::Play, [this]()
        {
            if (m_backend) { m_backend->Play(); }
        });
        m_commandDispatcher.RegisterHandler(CommandId::Pause, [this]()
        {
            if (m_backend) { m_backend->Pause(); }
        });
        m_commandDispatcher.RegisterHandler(CommandId::Stop, [this]() { Stop_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::FrameStepForward, [this]() { StepForward_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::FrameStepBackward, [this]() { StepBackward_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleMute, [this]() { Mute_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::LoadSubtitle, [this]() { LoadSubtitle_Click(nullptr, nullptr); });

        m_commandDispatcher.RegisterHandler(CommandId::ToggleFullscreen, [this]() { ToggleFullscreen_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleAlwaysOnTop, [this]()
        {
            ToggleOnTopItem().IsChecked(!ToggleOnTopItem().IsChecked());
            ToggleOnTop_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleSeekBar, [this]()
        {
            ToggleSeekBarItem().IsChecked(!ToggleSeekBarItem().IsChecked());
            ToggleSeekBar_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleControls, [this]()
        {
            ToggleControlsItem().IsChecked(!ToggleControlsItem().IsChecked());
            ToggleControls_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::TogglePlaylist, [this]() { TogglePlaylist_Click(nullptr, nullptr); });
    }

    void MainWindow::InitializeBackend()
    {
        auto const& settings = m_settingsStore.Data();

#ifdef MPC_HAS_LIBMPV
        auto mpv = std::make_unique<::MpcWin11::Playback::MpvBackend>();
        m_useNativeMediaPlayer = (settings.PreferredBackend == L"mf" || !mpv->IsAvailable());
#else
        m_useNativeMediaPlayer = true;
#endif

        if (m_useNativeMediaPlayer)
        {
            NativeMediaPlayerElement().Visibility(Visibility::Visible);
            VideoSwapChainPanel().Visibility(Visibility::Collapsed);
            InitializeNativeMediaPlayer();
            return;
        }

#ifdef MPC_HAS_LIBMPV
        m_backend = std::move(mpv);
        ::MpcWin11::Playback::PlaybackCallbacks callbacks{};
        auto dispatcher = DispatcherQueue();
        auto weak = get_weak();

        callbacks.OnStateChanged = [weak, dispatcher](::MpcWin11::Playback::PlaybackState state)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, state]()
                {
                    if (auto strong = weak.get()) strong->UpdatePlaybackStateUi(state);
                });
            }
        };

        callbacks.OnPositionChanged = [weak, dispatcher](double seconds, double duration)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, seconds, duration]()
                {
                    if (auto strong = weak.get())
                    {
                        strong->CheckPauseWhenMinimized();
                        strong->UpdatePositionUi(seconds, duration);
                        if (strong->m_settingsStore.Data().RememberPosition && !strong->m_currentMediaPath.empty() && ++strong->m_autoSaveTick >= 15)
                        {
                            strong->m_autoSaveTick = 0;
                            strong->m_settingsStore.SetSavedPosition(strong->m_currentMediaPath, seconds, duration);
                            strong->m_settingsStore.SavePositions();
                        }
                    }
                });
            }
        };

        callbacks.OnSwapChainReady = [weak, dispatcher](void* swapChain)
        {
            // Adopt the AddRef'd IDXGISwapChain* from MpvBackend (or nullptr on detach)
            winrt::com_ptr<::IDXGISwapChain> ownedSwapChain;
            if (swapChain)
            {
                ownedSwapChain.attach(static_cast<::IDXGISwapChain*>(swapChain));
            }
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, sc = std::move(ownedSwapChain)]()
                {
                    if (auto strong = weak.get())
                    {
                        if (auto panelNative = strong->VideoSwapChainPanel().try_as<::ISwapChainPanelNative>())
                        {
                            (void)panelNative->SetSwapChain(sc.get());
                        }
                    }
                });
            }
        };

        callbacks.OnFileEnded = [weak, dispatcher]()
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak]()
                {
                    auto strong = weak.get();
                    if (!strong) return;
                    if (strong->m_settingsStore.Data().RememberPosition && !strong->m_currentMediaPath.empty())
                    {
                        strong->m_settingsStore.SetSavedPosition(strong->m_currentMediaPath, strong->m_durationSeconds, strong->m_durationSeconds);
                        strong->m_settingsStore.SavePositions();
                    }
                    if (auto* next = strong->m_playlistManager.Next())
                    {
                        strong->PlayPlaylistItem(next);
                    }
                    else
                    {
                        strong->UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
                        if (strong->m_settingsStore.Data().ExitFullscreenAtEnd && strong->m_isFullscreen)
                        {
                            strong->ToggleFullscreen_Click(nullptr, nullptr);
                        }
                    }
                });
            }
        };

        callbacks.OnTracksChanged = [weak, dispatcher](std::vector<::MpcWin11::Playback::TrackInfo> const& tracks)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, tracks]()
                {
                    if (auto strong = weak.get()) strong->UpdateTracksUi(tracks);
                });
            }
        };

        callbacks.OnChaptersChanged = [weak, dispatcher](std::vector<::MpcWin11::Playback::ChapterInfo> const& chapters)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, chapters]()
                {
                    if (auto strong = weak.get()) strong->UpdateChaptersUi(chapters);
                });
            }
        };

        callbacks.OnAudioDevicesChanged = [weak, dispatcher](std::vector<::MpcWin11::Playback::AudioDeviceInfo> const& devices)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, devices]()
                {
                    if (auto strong = weak.get()) strong->UpdateAudioDevicesUi(devices);
                });
            }
        };

        callbacks.OnError = [weak, dispatcher](std::wstring const& message)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, message]()
                {
                    if (auto strong = weak.get())
                    {
                        strong->HandlePlaybackError(::MpcWin11::Core::L10n("error_title"), message);
                    }
                });
            }
        };

        bool mpvOk = false;
        if (m_backend)
        {
            mpvOk = m_backend->Initialize(winrt::get_abi(VideoSwapChainPanel()), callbacks);
            if (mpvOk)
            {
                m_backend->ApplyAppSettings(settings);
            }
        }

        if (!mpvOk)
        {
            if (m_backend)
            {
                m_backend->Shutdown();
                m_backend.reset();
            }
            m_useNativeMediaPlayer = true;
            InitializeNativeMediaPlayer();
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("main_libmpv_unavailable_title") }, hstring{ ::MpcWin11::Core::L10n("main_libmpv_unavailable_msg") });
            return;
        }

        NativeMediaPlayerElement().Visibility(Visibility::Collapsed);
        VideoSwapChainPanel().Visibility(Visibility::Visible);
        StartAutoHideTimer();
#endif
    }

    void MainWindow::InitializeNativeMediaPlayer()
    {
        if (m_mediaPlayer)
        {
            return;
        }

        m_mediaPlayer = winrt::Windows::Media::Playback::MediaPlayer{};
        m_mediaPlayer.AutoPlay(m_settingsStore.Data().AutoPlayOnOpen);
        m_mediaPlayer.Volume(m_settingsStore.Data().DefaultVolume / 100.0);
        m_mediaPlayer.IsMuted(m_settingsStore.Data().Muted);

        auto dispatcher = DispatcherQueue();
        auto weak = get_weak();

        m_mediaPlayer.MediaOpened([weak, dispatcher](auto const&, auto const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak]()
                {
                    auto strong = weak.get();
                    if (strong && strong->m_mediaPlayer)
                    {
                        auto session = strong->m_mediaPlayer.PlaybackSession();
                        double dur = session.NaturalDuration().count() / 10000000.0;
                        strong->m_durationSeconds = dur > 0.0 ? dur : 0.0;
                        double resumePos = 0.0;
                        if (strong->m_settingsStore.Data().RememberPosition && !strong->m_currentMediaPath.empty())
                        {
                            double saved = strong->m_settingsStore.GetSavedPosition(strong->m_currentMediaPath);
                            if (saved >= 1.0 && (strong->m_durationSeconds <= 0.0 || saved < strong->m_durationSeconds - 3.0))
                            {
                                resumePos = saved;
                                session.Position(winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(saved * 10000000.0) });
                            }
                        }
                        strong->m_lastPositionSeconds = resumePos;
                        // 4.7: native success point for TitleBar/SMTC title.
                        strong->ApplyPendingSuccessTitle();
                        strong->UpdatePositionUi(resumePos, strong->m_durationSeconds);
                        strong->UpdatePlaybackStateUi(strong->m_settingsStore.Data().AutoPlayOnOpen
                            ? ::MpcWin11::Playback::PlaybackState::Playing
                            : ::MpcWin11::Playback::PlaybackState::Paused);
                    }
                });
            }
        });

        m_mediaPlayer.MediaFailed([weak, dispatcher](auto const&, auto const& args)
        {
            if (dispatcher)
            {
                std::wstring errMsg{ args.ErrorMessage().c_str() };
                dispatcher.TryEnqueue([weak, errMsg]()
                {
                    if (auto strong = weak.get())
                    {
                        strong->HandlePlaybackError(::MpcWin11::Core::L10n("error_title"),
                            errMsg.empty() ? ::MpcWin11::Core::L10n("main_unsupported_unreadable") : errMsg);
                    }
                });
            }
        });

        m_mediaPlayer.MediaEnded([weak, dispatcher](auto const&, auto const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak]()
                {
                    auto strong = weak.get();
                    if (!strong) return;
                    if (strong->m_settingsStore.Data().RememberPosition && !strong->m_currentMediaPath.empty())
                    {
                        strong->m_settingsStore.SetSavedPosition(strong->m_currentMediaPath, strong->m_durationSeconds, strong->m_durationSeconds);
                        strong->m_settingsStore.SavePositions();
                    }
                    if (auto* next = strong->m_playlistManager.Next())
                    {
                        strong->PlayPlaylistItem(next);
                    }
                    else
                    {
                        strong->UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
                        if (strong->m_settingsStore.Data().ExitFullscreenAtEnd && strong->m_isFullscreen)
                        {
                            strong->ToggleFullscreen_Click(nullptr, nullptr);
                        }
                    }
                });
            }
        });

        m_mediaPlayer.PlaybackSession().PlaybackStateChanged([weak, dispatcher](auto const& session, auto const&)
        {
            if (!dispatcher) return;
            using MpState = winrt::Windows::Media::Playback::MediaPlaybackState;
            auto st = session.PlaybackState();
            ::MpcWin11::Playback::PlaybackState mapped = ::MpcWin11::Playback::PlaybackState::Idle;
            if (st == MpState::Playing) mapped = ::MpcWin11::Playback::PlaybackState::Playing;
            else if (st == MpState::Paused) mapped = ::MpcWin11::Playback::PlaybackState::Paused;
            else if (st == MpState::Opening || st == MpState::Buffering) mapped = ::MpcWin11::Playback::PlaybackState::Loading;
            else mapped = ::MpcWin11::Playback::PlaybackState::Stopped;

            dispatcher.TryEnqueue([weak, mapped]()
            {
                if (auto strong = weak.get()) strong->UpdatePlaybackStateUi(mapped);
            });
        });

        m_mediaPlayer.SystemMediaTransportControls().IsEnabled(m_settingsStore.Data().EnableSmtc);
        m_mediaPlayer.CommandManager().NextReceived([weak, dispatcher](auto const&, auto const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak]()
                {
                    if (auto strong = weak.get()) strong->Next_Click(nullptr, nullptr);
                });
            }
        });
        m_mediaPlayer.CommandManager().PreviousReceived([weak, dispatcher](auto const&, auto const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak]()
                {
                    if (auto strong = weak.get()) strong->Previous_Click(nullptr, nullptr);
                });
            }
        });

        NativeMediaPlayerElement().SetMediaPlayer(m_mediaPlayer);
        StartPositionTimer();
        StartAutoHideTimer();
    }

    void MainWindow::InitializeWindowSmtc(HWND hwnd)
    {
        if (!hwnd || m_windowSmtc) return;
        try
        {
            auto factory = winrt::get_activation_factory<winrt::Windows::Media::SystemMediaTransportControls>();
            auto interop = factory.try_as<::ISystemMediaTransportControlsInterop>();
            if (!interop) return;

            winrt::Windows::Media::SystemMediaTransportControls smtc{ nullptr };
            if (SUCCEEDED(interop->GetForWindow(
                hwnd,
                winrt::guid_of<winrt::Windows::Media::SystemMediaTransportControls>(),
                winrt::put_abi(smtc))) && smtc)
            {
                m_windowSmtc = smtc;
                m_windowSmtc.IsPlayEnabled(true);
                m_windowSmtc.IsPauseEnabled(true);
                m_windowSmtc.IsStopEnabled(true);
                m_windowSmtc.IsNextEnabled(true);
                m_windowSmtc.IsPreviousEnabled(true);
                m_windowSmtc.IsEnabled(m_settingsStore.Data().EnableSmtc);

                auto weak = get_weak();
                auto dispatcher = DispatcherQueue();
                m_windowSmtc.ButtonPressed([weak, dispatcher](auto const&, auto const& args)
                {
                    if (!dispatcher) return;
                    auto btn = args.Button();
                    dispatcher.TryEnqueue([weak, btn]()
                    {
                        auto strong = weak.get();
                        if (!strong) return;
                        using SmtcBtn = winrt::Windows::Media::SystemMediaTransportControlsButton;
                        if (btn == SmtcBtn::Play || btn == SmtcBtn::Pause) strong->PlayPause_Click(nullptr, nullptr);
                        else if (btn == SmtcBtn::Stop) strong->Stop_Click(nullptr, nullptr);
                        else if (btn == SmtcBtn::Next) strong->Next_Click(nullptr, nullptr);
                        else if (btn == SmtcBtn::Previous) strong->Previous_Click(nullptr, nullptr);
                    });
                });
            }
        }
        catch (...) {}
    }

    void MainWindow::UpdateSmtcMetadata(std::wstring const& title)
    {
        auto updateSmtc = [&](winrt::Windows::Media::SystemMediaTransportControls const& smtc)
        {
            if (!smtc) return;
            smtc.IsEnabled(m_settingsStore.Data().EnableSmtc);
            if (!m_settingsStore.Data().EnableSmtc) return;
            auto updater = smtc.DisplayUpdater();
            updater.Type(winrt::Windows::Media::MediaPlaybackType::Video);
            updater.VideoProperties().Title(hstring{ title });
            updater.Update();
        };
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            updateSmtc(m_mediaPlayer.SystemMediaTransportControls());
        }
        else if (m_windowSmtc)
        {
            updateSmtc(m_windowSmtc);
        }
    }

    void MainWindow::UpdateTaskbarProgress(double seconds, double duration)
    {
        if (!m_taskbarList || !m_appWindow)
        {
            return;
        }
        HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
        if (!hwnd)
        {
            return;
        }
        if (!m_settingsStore.Data().EnableTaskbarProgress || duration <= 0.0)
        {
            m_taskbarList->SetProgressState(hwnd, TBPF_NOPROGRESS);
            return;
        }
        const uint64_t completed = static_cast<uint64_t>(seconds * 100.0);
        const uint64_t total = static_cast<uint64_t>(duration * 100.0);
        m_taskbarList->SetProgressValue(hwnd, completed, total);
    }

    void MainWindow::UpdateTaskbarState(::MpcWin11::Playback::PlaybackState state)
    {
        if (!m_taskbarList || !m_appWindow)
        {
            return;
        }
        HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
        if (!hwnd)
        {
            return;
        }
        if (!m_settingsStore.Data().EnableTaskbarProgress)
        {
            m_taskbarList->SetProgressState(hwnd, TBPF_NOPROGRESS);
            return;
        }
        switch (state)
        {
        case ::MpcWin11::Playback::PlaybackState::Playing:
            m_taskbarList->SetProgressState(hwnd, TBPF_NORMAL);
            UpdateTaskbarThumbPlayPause(true);
            break;
        case ::MpcWin11::Playback::PlaybackState::Paused:
            m_taskbarList->SetProgressState(hwnd, TBPF_PAUSED);
            UpdateTaskbarThumbPlayPause(false);
            break;
        case ::MpcWin11::Playback::PlaybackState::Error:
            m_taskbarList->SetProgressState(hwnd, TBPF_ERROR);
            UpdateTaskbarThumbPlayPause(false);
            break;
        case ::MpcWin11::Playback::PlaybackState::Loading:
            m_taskbarList->SetProgressState(hwnd, TBPF_INDETERMINATE);
            break;
        default:
            m_taskbarList->SetProgressState(hwnd, TBPF_NOPROGRESS);
            UpdateTaskbarThumbPlayPause(false);
            break;
        }
    }

    void MainWindow::SetupTaskbarThumbButtons(HWND hwnd)
    {
        if (!m_taskbarList || !hwnd)
        {
            return;
        }
        // Thumbbar buttons are 20 DIP; pick the nearest physical size available
        // in the multi-size tb_*.ico resources (16/20/24/32/48) for this window's DPI.
        const UINT windowDpi = GetDpiForWindow(hwnd);
        const int desiredPx = static_cast<int>(std::lround(20.0 * (windowDpi ? windowDpi : 96u) / 96.0));
        constexpr int kAvailableIconSizes[] = { 16, 20, 24, 32, 48 };
        int iconSize = kAvailableIconSizes[0];
        int bestDiff = INT_MAX;
        for (int candidate : kAvailableIconSizes)
        {
            const int diff = std::abs(candidate - desiredPx);
            if (diff <= bestDiff)
            {
                bestDiff = diff;
                iconSize = candidate;
            }
        }
        if (m_thumbImageList)
        {
            int existingCx = 0, existingCy = 0;
            if (!ImageList_GetIconSize(m_thumbImageList, &existingCx, &existingCy) || existingCx != iconSize || existingCy != iconSize)
            {
                ImageList_Destroy(m_thumbImageList);
                m_thumbImageList = nullptr;
            }
        }
        if (!m_thumbImageList)
        {
            m_thumbImageList = ImageList_Create(iconSize, iconSize, ILC_COLOR32, 6, 0);
            if (!m_thumbImageList)
            {
                return;
            }
            const UINT ids[6] = { IDI_TB_PREV, IDI_TB_STOP, IDI_TB_PLAY, IDI_TB_PAUSE, IDI_TB_NEXT, IDI_TB_FULL };
            for (UINT resId : ids)
            {
                HICON hIco = static_cast<HICON>(::LoadImageW(
                    GetModuleHandleW(nullptr),
                    MAKEINTRESOURCEW(resId),
                    IMAGE_ICON, iconSize, iconSize, LR_DEFAULTCOLOR));
                if (hIco)
                {
                    ImageList_AddIcon(m_thumbImageList, hIco);
                    DestroyIcon(hIco);
                }
            }
        }
        m_taskbarList->ThumbBarSetImageList(hwnd, m_thumbImageList);

        THUMBBUTTON buttons[5] = {};
        auto initBtn = [](THUMBBUTTON& b, UINT id, UINT bmp, const wchar_t* tip)
        {
            b.dwMask = THB_BITMAP | THB_TOOLTIP | THB_FLAGS;
            b.iId = id;
            b.iBitmap = bmp;
            b.dwFlags = THBF_ENABLED;
            wcscpy_s(b.szTip, tip);
        };
        const std::wstring thumbPrevTip = ::MpcWin11::Core::L10n("previous");
        const std::wstring thumbStopTip = ::MpcWin11::Core::L10n("stop");
        const std::wstring thumbPlayPauseTip = ::MpcWin11::Core::L10n("play_pause");
        const std::wstring thumbNextTip = ::MpcWin11::Core::L10n("next");
        const std::wstring thumbFullscreenTip = ::MpcWin11::Core::L10n("fullscreen");
        initBtn(buttons[0], kThumbBtnPrev,       0, thumbPrevTip.c_str());
        initBtn(buttons[1], kThumbBtnStop,       1, thumbStopTip.c_str());
        initBtn(buttons[2], kThumbBtnPlayPause,  m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing ? 3 : 2, thumbPlayPauseTip.c_str());
        initBtn(buttons[3], kThumbBtnNext,       4, thumbNextTip.c_str());
        initBtn(buttons[4], kThumbBtnFullscreen, 5, thumbFullscreenTip.c_str());

        m_taskbarList->ThumbBarAddButtons(hwnd, 5, buttons);
    }

    void MainWindow::UpdateTaskbarThumbPlayPause(bool isPlaying)
    {
        if (!m_taskbarList || !m_appWindow)
        {
            return;
        }
        HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
        if (!hwnd)
        {
            return;
        }
        THUMBBUTTON btn = {};
        btn.dwMask = THB_BITMAP | THB_TOOLTIP;
        btn.iId = kThumbBtnPlayPause;
        btn.iBitmap = isPlaying ? 3 : 2;
        const std::wstring playPauseTip = ::MpcWin11::Core::L10n(isPlaying ? "pause_label" : "play_label");
        wcscpy_s(btn.szTip, playPauseTip.c_str());
        m_taskbarList->ThumbBarUpdateButtons(hwnd, 1, &btn);
    }

    void MainWindow::StartAutoHideTimer()
    {
        if (m_autoHideTimer)
        {
            return;
        }
        m_autoHideTimer = DispatcherTimer{};
        int32_t delay = m_settingsStore.Data().AutoHideDelaySeconds;
        m_autoHideTimer.Interval(std::chrono::seconds(delay >= 1 && delay <= 30 ? delay : 3));
        m_autoHideTimer.Tick([this](IInspectable const&, IInspectable const&)
        {
            // Do not hide while keyboard focus is inside the dock/title bar or a dock flyout is open.
            bool dockHasFocusOrFlyout = false;
            if (auto xamlRoot = TransportDock().XamlRoot())
            {
                if (auto focused = FocusManager::GetFocusedElement(xamlRoot).try_as<DependencyObject>())
                {
                    for (DependencyObject current = focused; current; current = Media::VisualTreeHelper::GetParent(current))
                    {
                        if (current == TransportDock().as<DependencyObject>() || current == AppTitleBar().as<DependencyObject>())
                        {
                            dockHasFocusOrFlyout = true;
                            break;
                        }
                    }
                }
            }
            if (!dockHasFocusOrFlyout)
            {
                auto checkFlyout = [&dockHasFocusOrFlyout](FlyoutBase const& flyout)
                {
                    if (flyout && flyout.IsOpen())
                    {
                        dockHasFocusOrFlyout = true;
                    }
                };
                checkFlyout(TracksButton().Flyout());
                if (!dockHasFocusOrFlyout) checkFlyout(SpeedButton().Flyout());
                if (!dockHasFocusOrFlyout) checkFlyout(VolumeButton().Flyout());
                if (!dockHasFocusOrFlyout) checkFlyout(OverflowButton().Flyout());
            }
            if (m_settingsStore.Data().AutoHideControls
                && m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing
                && !dockHasFocusOrFlyout
                && !ContentSplitView().IsPaneOpen()
                && !m_isPointerOverDock)
            {
                TransportDock().Visibility(Visibility::Collapsed);
                if (m_isFullscreen && m_settingsStore.Data().HideTitleBarInFullscreen)
                {
                    AppTitleBar().Visibility(Visibility::Collapsed);
                }
                if (!m_cursorHidden)
                {
                    while (ShowCursor(FALSE) >= 0) {}
                    m_cursorHidden = true;
                }
            }
            if (m_autoHideTimer)
            {
                m_autoHideTimer.Stop();
            }
        });
    }

    void MainWindow::ResetAutoHideTimer()
    {
        if (m_settingsStore.Data().ShowControls)
        {
            TransportDock().Visibility(Visibility::Visible);
        }
        AppTitleBar().Visibility(Visibility::Visible);
        SetThreadExecutionState(ES_CONTINUOUS);
        if (m_cursorHidden)
        {
            while (ShowCursor(TRUE) < 0) {}
            m_cursorHidden = false;
        }
        if (m_autoHideTimer)
        {
            m_autoHideTimer.Stop();
            int32_t delay = m_settingsStore.Data().AutoHideDelaySeconds;
            m_autoHideTimer.Interval(std::chrono::seconds(delay >= 1 && delay <= 30 ? delay : 3));
            if (m_settingsStore.Data().AutoHideControls
                && m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing
                && !m_isPointerOverDock)
            {
                m_autoHideTimer.Start();
            }
        }
    }

    void MainWindow::TransportDock_PointerEntered(IInspectable const&, PointerRoutedEventArgs const&)
    {
        m_isPointerOverDock = true;
        if (m_autoHideTimer)
        {
            m_autoHideTimer.Stop();
        }
    }

    void MainWindow::TransportDock_PointerExited(IInspectable const&, PointerRoutedEventArgs const&)
    {
        m_isPointerOverDock = false;
        ResetAutoHideTimer();
    }

    void MainWindow::SetPlaybackRate(double rate)
    {
        if (rate < 0.25) rate = 0.25;
        if (rate > 4.0) rate = 4.0;
        m_playbackRate = rate;

        wchar_t label[32] = {};
        std::swprintf(label, 32, L"%.2gx", rate);
        SpeedButton().Content(box_value(hstring{ label }));
        Automation::AutomationProperties::SetName(SpeedButton(), hstring{ ::MpcWin11::Core::L10n("playback_speed") + L" " + label });
        SyncPlaybackRateUi();

        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.PlaybackSession().PlaybackRate(rate);
        }
        else if (m_backend)
        {
            m_backend->SetRate(rate);
        }
    }

    void MainWindow::SyncPlaybackRateUi()
    {
        struct RateItem { RadioMenuFlyoutItem item; double rate; };
        const RateItem menuItems[] = {
            { PlaybackRate05Item(), 0.5 }, { PlaybackRate075Item(), 0.75 }, { PlaybackRate10Item(), 1.0 },
            { PlaybackRate125Item(), 1.25 }, { PlaybackRate15Item(), 1.5 }, { PlaybackRate20Item(), 2.0 }
        };
        for (auto const& entry : menuItems)
        {
            entry.item.IsChecked(std::abs(m_playbackRate - entry.rate) < 0.001);
        }
        const RateItem dockItems[] = {
            { DockRate025Item(), 0.25 }, { DockRate05Item(), 0.5 }, { DockRate075Item(), 0.75 },
            { DockRate10Item(), 1.0 }, { DockRate125Item(), 1.25 }, { DockRate15Item(), 1.5 },
            { DockRate20Item(), 2.0 }, { DockRate30Item(), 3.0 }
        };
        for (auto const& entry : dockItems)
        {
            entry.item.IsChecked(std::abs(m_playbackRate - entry.rate) < 0.001);
        }
    }

    void MainWindow::SeekByDelta(double deltaSeconds)
    {
        double target = m_lastPositionSeconds + deltaSeconds;
        if (target < 0.0) target = 0.0;
        if (m_durationSeconds > 0.0 && target > m_durationSeconds) target = m_durationSeconds;
        m_lastPositionSeconds = target;

        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.PlaybackSession().Position(
                winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(target * 10000000.0) });
            UpdatePositionUi(target, m_durationSeconds);
        }
        else if (m_backend)
        {
            m_backend->Seek(target, !m_settingsStore.Data().FastSeekKeyframes);
        }
        ResetAutoHideTimer();
    }

    void MainWindow::SeekToPosition(double seconds)
    {
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            auto ticks = static_cast<int64_t>(seconds * 10000000.0);
            m_mediaPlayer.PlaybackSession().Position(winrt::Windows::Foundation::TimeSpan{ ticks });
        }
        else if (m_backend)
        {
            m_backend->Seek(seconds, false);
        }
    }

    void MainWindow::VolumeFlyout_Opened(IInspectable const&, IInspectable const&)
    {
        // Flyout content realizes on first open: push the mirrored state into it.
        SyncVolumeSliderFromState();
    }

    void MainWindow::SyncVolumeSliderFromState()
    {
        const double maxVol = static_cast<double>(std::clamp(m_settingsStore.Data().MaxVolumePercent, 100, 200));
        if (auto slider = VolumeSlider())
        {
            m_isUpdatingVolumeSlider = true;
            slider.Maximum(maxVol);
            slider.Value(std::min(m_volumePercent, maxVol));
            Automation::AutomationProperties::SetName(slider, hstring{ ::MpcWin11::Core::L10n("volume") });
            Automation::AutomationProperties::SetHelpText(slider, hstring{ ::MpcWin11::Core::L10n("volume_help") });
            m_isUpdatingVolumeSlider = false;
        }
        if (auto percent = VolumePercentText())
        {
            wchar_t buf[32] = {};
            std::swprintf(buf, 32, L"%d%%", static_cast<int>(std::lround(m_volumePercent)));
            percent.Text(buf);
        }
    }

    void MainWindow::UpdateVolumeIcon()
    {
        // Only glyphs certain to exist in Segoe Fluent Icons are used:
        // E767 (volume) and E74F (muted / zero volume). Low/medium variants
        // are intentionally not used (availability unconfirmed).
        const bool mutedEffective = m_isMuted || m_volumePercent <= 0.0;
        const wchar_t* glyph = mutedEffective ? L"\uE74F" : L"\uE767";
        if (auto icon = VolumeIcon()) icon.Glyph(glyph);
        if (auto icon = VolumeButtonIcon()) icon.Glyph(glyph);
        if (auto percent = VolumePercentText())
        {
            wchar_t buf[32] = {};
            std::swprintf(buf, 32, L"%d%%", static_cast<int>(std::lround(m_volumePercent)));
            percent.Text(buf);
        }
    }

    void MainWindow::SetMuted(bool muted)
    {
        m_isMuted = muted;
        MenuMuteItem().IsChecked(m_isMuted);
        MuteToggle().IsChecked(m_isMuted);
        m_settingsStore.Data().Muted = m_isMuted;
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.IsMuted(m_isMuted);
        }
        else if (m_backend)
        {
            m_backend->SetMuted(m_isMuted);
        }
        UpdateVolumeIcon();
    }

    void MainWindow::AdjustVolume(double delta)
    {
        double next = m_volumePercent + delta;
        double maxVol = static_cast<double>(std::clamp(m_settingsStore.Data().MaxVolumePercent, 100, 200));
        if (next < 0.0) next = 0.0;
        if (next > maxVol) next = maxVol;
        m_volumePercent = next;
        SyncVolumeSliderFromState();
        m_settingsStore.Data().DefaultVolume = next;
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Volume(next / 100.0);
        }
        else if (m_backend)
        {
            m_backend->SetVolume(next);
        }
        // Raising the volume above zero clears mute (mouse wheel / keyboard feedback).
        if (next > 0.0 && m_isMuted)
        {
            SetMuted(false);
        }
        else
        {
            UpdateVolumeIcon();
        }
        {
            std::wstring format = ::MpcWin11::Core::L10n("volume_percent");
            const std::wstring num = std::to_wstring(static_cast<int>(std::lround(next)));
            const size_t pos = format.find(L"{0}");
            if (pos != std::wstring::npos)
            {
                format.replace(pos, 3, num);
            }
            ShowEphemeralInfoBar(InfoBarSeverity::Informational,
                hstring{ ::MpcWin11::Core::L10n("volume") }, hstring{ format });
        }
        ResetAutoHideTimer();
    }

    void MainWindow::StartPositionTimer()
    {
        if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing && m_settingsStore.Data().PreventDisplaySleep)
        {
            SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
        }
        else
        {
            SetThreadExecutionState(ES_CONTINUOUS);
        }
        if (m_positionTimer)
        {
            return;
        }
        m_positionTimer = DispatcherTimer{};
        m_positionTimer.Interval(std::chrono::milliseconds(250));
        m_positionTimer.Tick([this](IInspectable const&, IInspectable const&)
        {
            CheckPauseWhenMinimized();
            if (!m_mediaPlayer)
            {
                return;
            }
            auto session = m_mediaPlayer.PlaybackSession();
            if (session.PlaybackState() == winrt::Windows::Media::Playback::MediaPlaybackState::Playing)
            {
                double pos = session.Position().count() / 10000000.0;
                double dur = session.NaturalDuration().count() / 10000000.0;
                if (dur > 0.0)
                {
                    m_durationSeconds = dur;
                }
                UpdatePositionUi(pos, m_durationSeconds);
                if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && ++m_autoSaveTick >= 8)
                {
                    m_autoSaveTick = 0;
                    m_settingsStore.SetSavedPosition(m_currentMediaPath, pos, m_durationSeconds);
                    m_settingsStore.SavePositions();
                }
            }
        });
        m_positionTimer.Start();
    }

    void MainWindow::ApplySettings(bool applyWindowGeometry)
    {
        auto const& settings = m_settingsStore.Data();

        if (m_appWindow)
        {
            if (applyWindowGeometry)
            {
                HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
                const double rawScale = hwnd ? static_cast<double>(GetDpiForWindow(hwnd)) / 96.0 : 1.0;
                const double dpiScale = rawScale > 1.0 ? rawScale : 1.0;
                const int32_t logicalW = settings.RememberWindowSize ? std::clamp(settings.WindowWidth, 480, 3840) : 960;
                const int32_t logicalH = settings.RememberWindowSize ? std::clamp(settings.WindowHeight, 300, 2160) : 540;
                int32_t physW = static_cast<int32_t>(logicalW * dpiScale);
                int32_t physH = static_cast<int32_t>(logicalH * dpiScale);

                // Restore the saved logical position when the resulting rect still
                // intersects the work area of any attached display; otherwise
                // fall back to centering on the primary display (previous behavior).
                bool restoredPosition = false;
                if (settings.RememberWindowSize
                    && settings.WindowX != std::numeric_limits<int32_t>::min()
                    && settings.WindowY != std::numeric_limits<int32_t>::min())
                {
                    try
                    {
                        const int32_t savedPhysX = static_cast<int32_t>(std::lround(settings.WindowX * dpiScale));
                        const int32_t savedPhysY = static_cast<int32_t>(std::lround(settings.WindowY * dpiScale));
                        for (auto const& area : DisplayArea::FindAll())
                        {
                            if (!area)
                            {
                                continue;
                            }
                            auto work = area.WorkArea();
                            int32_t candW = physW;
                            int32_t candH = physH;
                            if (work.Width > 40 && candW > work.Width - 40) candW = work.Width - 40;
                            if (work.Height > 40 && candH > work.Height - 40) candH = work.Height - 40;
                            const bool intersects = savedPhysX < work.X + work.Width && savedPhysX + candW > work.X
                                && savedPhysY < work.Y + work.Height && savedPhysY + candH > work.Y;
                            if (intersects)
                            {
                                m_appWindow.MoveAndResize({ savedPhysX, savedPhysY, candW, candH });
                                restoredPosition = true;
                                break;
                            }
                        }
                    }
                    catch (...)
                    {
                        restoredPosition = false;
                    }
                }

                if (!restoredPosition)
                {
                    auto displayArea = DisplayArea::GetFromWindowId(m_appWindow.Id(), DisplayAreaFallback::Primary);
                    if (displayArea)
                    {
                        auto work = displayArea.WorkArea();
                        if (physW > work.Width - 40) physW = work.Width - 40;
                        if (physH > work.Height - 40) physH = work.Height - 40;
                        const int32_t posX = work.X + (work.Width - physW) / 2;
                        const int32_t posY = work.Y + (work.Height - physH) / 2;
                        m_appWindow.MoveAndResize({ posX, posY, physW, physH });
                    }
                    else
                    {
                        m_appWindow.Resize({ physW, physH });
                    }
                }
            }

            if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
            {
                presenter.IsAlwaysOnTop(settings.AlwaysOnTop);
                presenter.PreferredMinimumWidth(480);
                presenter.PreferredMinimumHeight(300);
            }
        }

        ToggleCaptionMenuItem().IsChecked(settings.ShowLegacyMenuBar);
        CtxMenuBarItem().IsChecked(settings.ShowLegacyMenuBar);
        MainMenuBar().Visibility(settings.ShowLegacyMenuBar ? Visibility::Visible : Visibility::Collapsed);

        // Apply native Windows 11 system / user localization
        ::MpcWin11::Core::Localization::SetLanguage(settings.UiLanguage);
        ApplyLocalization();

        // Process priority
        SetPriorityClass(GetCurrentProcess(), settings.HighProcessPriority ? ABOVE_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);

        // Native Windows 11 SystemBackdrop (0=MicaAlt, 1=MicaBase, 2=DesktopAcrylic)
        if (settings.BackdropMode == 1)
        {
            Media::MicaBackdrop mb;
            mb.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::Base);
            SystemBackdrop(mb);
        }
        else if (settings.BackdropMode == 2)
        {
            SystemBackdrop(Media::DesktopAcrylicBackdrop{});
        }
        else
        {
            Media::MicaBackdrop mb;
            mb.Kind(Microsoft::UI::Composition::SystemBackdrops::MicaKind::BaseAlt);
            SystemBackdrop(mb);
        }

        // Toolbar buttons & floating dock geometry
        TracksButton().Visibility(settings.ShowTracksButton ? Visibility::Visible : Visibility::Collapsed);
        SpeedButton().Visibility(settings.ShowSpeedButton ? Visibility::Visible : Visibility::Collapsed);
        VolumeButton().Visibility(settings.ShowVolumeSlider ? Visibility::Visible : Visibility::Collapsed);
        m_volumePercent = settings.DefaultVolume;
        SyncVolumeSliderFromState();
        PlaylistToggle().Visibility(settings.ShowPlaylistButton ? Visibility::Visible : Visibility::Collapsed);
        FullscreenToggle().Visibility(settings.ShowFullscreenButton ? Visibility::Visible : Visibility::Collapsed);

        double hMargin = static_cast<double>(std::clamp(settings.DockHorizontalMargin, 0, 80));
        double bMargin = static_cast<double>(std::clamp(settings.DockBottomMargin, 0, 48));
        TransportDock().Margin(Thickness{ hMargin, 0.0, hMargin, bMargin });
        TransportDock().MaxWidth(settings.DockFullWidth ? std::numeric_limits<double>::infinity() : 1160.0);

        // Apply native ThemeMode (0=System, 1=Dark, 2=Light) per-root only.
        // Do NOT set Application::Current().RequestedTheme: in this unpackaged app that
        // setter is gated by Windows.ApplicationModel.LimitedAccessFeatures and throws
        // ("Windows.ApplicationModel.LimitedAccessFeatures" unhandled -> XAML FailFast
        // 0xC000027B at startup, window never appears). Per-root RequestedTheme is the
        // pre-existing, working mechanism.
        if (settings.ThemeMode == 1) RootGrid().RequestedTheme(ElementTheme::Dark);
        else if (settings.ThemeMode == 2) RootGrid().RequestedTheme(ElementTheme::Light);
        else RootGrid().RequestedTheme(ElementTheme::Default);

        // Caption buttons: transparent background (ConfigureWindowChrome) needs a foreground
        // matching the effective (ActualTheme) luminance, otherwise glyphs vanish on Mica.
        if (m_appWindow)
        {
            const bool darkCaption = settings.ThemeMode == 1
                || (settings.ThemeMode != 2 && RootGrid().ActualTheme() == ElementTheme::Dark);
            const auto captionForeground = darkCaption ? Colors::White() : Colors::Black();
            auto captionBar = m_appWindow.TitleBar();
            captionBar.ButtonForegroundColor(captionForeground);
            captionBar.ButtonHoverForegroundColor(captionForeground);
            captionBar.ButtonPressedForegroundColor(captionForeground);
            captionBar.ButtonInactiveForegroundColor(captionForeground);
        }

        // Apply native video scaling mode (0=Uniform, 1=UniformToFill, 2=Fill)
        if (settings.StretchMode == 1) NativeMediaPlayerElement().Stretch(Media::Stretch::UniformToFill);
        else if (settings.StretchMode == 2) NativeMediaPlayerElement().Stretch(Media::Stretch::Fill);
        else NativeMediaPlayerElement().Stretch(Media::Stretch::Uniform);

        // Apply default repeat mode
        using ::MpcWin11::Core::RepeatMode;
        RepeatMode rm = RepeatMode::None;
        if (settings.RepeatModeIndex == 1) rm = RepeatMode::One;
        else if (settings.RepeatModeIndex == 2) rm = RepeatMode::All;
        m_playlistManager.SetRepeatMode(rm);
        SyncRepeatUi();

        // Sync SMTC and AutoPlay
        if (m_mediaPlayer)
        {
            m_mediaPlayer.AutoPlay(settings.AutoPlayOnOpen);
            m_mediaPlayer.SystemMediaTransportControls().IsEnabled(settings.EnableSmtc);
        }
        if (m_windowSmtc)
        {
            m_windowSmtc.IsEnabled(settings.EnableSmtc);
        }

        UpdateTaskbarState(m_playbackState);

        ToggleOnTopItem().IsChecked(settings.AlwaysOnTop);
        ToggleSeekBarItem().IsChecked(settings.ShowSeekBar);
        SeekBarContainer().Visibility(settings.ShowSeekBar ? Visibility::Visible : Visibility::Collapsed);

        ToggleControlsItem().IsChecked(settings.ShowControls);
        TransportDock().Visibility(settings.ShowControls ? Visibility::Visible : Visibility::Collapsed);

        ContentSplitView().IsPaneOpen(settings.ShowPlaylistPanel);
        TogglePlaylistItem().IsChecked(settings.ShowPlaylistPanel);
        PlaylistToggle().IsChecked(settings.ShowPlaylistPanel);
        CtxPlaylistItem().IsChecked(settings.ShowPlaylistPanel);

        m_isMuted = settings.Muted;
        MenuMuteItem().IsChecked(m_isMuted);
        MuteToggle().IsChecked(m_isMuted);

        UpdateVolumeIcon();

        if (applyWindowGeometry)
        {
            SetPlaybackRate(std::clamp(settings.DefaultPlaybackRate, 0.25, 4.0));
        }
        else
        {
            // Sync in-memory position history with disk (e.g. after Clear History in SettingsWindow)
            m_settingsStore.LoadPositions();
        }

        if (m_backend)
        {
            m_backend->SetVolume(settings.DefaultVolume);
            m_backend->SetMuted(m_isMuted);
            m_backend->ApplyAppSettings(settings);
        }
        CtxFullscreenItem().IsChecked(m_isFullscreen);
        VsrToggleItem().IsChecked(settings.EnableNvidiaVsr);
        SyncDisplayStatsUi();
        {
            const bool nativePlayer = m_useNativeMediaPlayer;
            AspectRatioSubItem().IsEnabled(!nativePlayer);
            VideoRotateSubItem().IsEnabled(!nativePlayer);
            OverflowZoomInItem().IsEnabled(!nativePlayer);
            OverflowZoomOutItem().IsEnabled(!nativePlayer);
            OverflowZoomResetItem().IsEnabled(!nativePlayer);
        }
        UpdateDockForWidth(RootGrid().ActualWidth());

        m_colorBrightness = settings.ColorBrightness;
        m_colorContrast = settings.ColorContrast;
        m_colorSaturation = settings.ColorSaturation;
        m_colorGamma = settings.ColorGamma;

        // Rebuild recent-media surfaces (empty state + File > Open Recent) from the store.
        RefreshRecentUi();
        UpdateEmptyState();
    }

    void MainWindow::SaveCurrentSettings()
    {
        auto& settings = m_settingsStore.Data();
        settings.DefaultVolume = m_volumePercent;
        settings.Muted = m_isMuted;
        settings.AlwaysOnTop = ToggleOnTopItem().IsChecked();
        settings.ShowSeekBar = ToggleSeekBarItem().IsChecked();
        settings.ShowControls = ToggleControlsItem().IsChecked();
        settings.ShowPlaylistPanel = ContentSplitView().IsPaneOpen();
        settings.ShowLegacyMenuBar = (MainMenuBar().Visibility() == Visibility::Visible);

        if (m_appWindow && !m_isFullscreen && !m_isMiniPlayer)
        {
            HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
            bool isMinimized = hwnd && IsIconic(hwnd);
            if (!isMinimized)
            {
                if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
                {
                    isMinimized = presenter.State() == OverlappedPresenterState::Minimized;
                }
            }
            if (!isMinimized)
            {
                const double rawScale = hwnd ? static_cast<double>(GetDpiForWindow(hwnd)) / 96.0 : 1.0;
                const double dpiScale = rawScale > 1.0 ? rawScale : 1.0;
                auto size = m_appWindow.Size();
                const int32_t logicalW = static_cast<int32_t>(std::lround(size.Width / dpiScale));
                const int32_t logicalH = static_cast<int32_t>(std::lround(size.Height / dpiScale));
                if (logicalW >= 480 && logicalH >= 300)
                {
                    settings.WindowWidth = logicalW;
                    settings.WindowHeight = logicalH;
                }
                auto position = m_appWindow.Position();
                settings.WindowX = static_cast<int32_t>(std::lround(position.X / dpiScale));
                settings.WindowY = static_cast<int32_t>(std::lround(position.Y / dpiScale));
            }
        }

        if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty())
        {
            m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
            m_settingsStore.SavePositions();
        }
        m_settingsStore.Save();
    }

    void MainWindow::OnWindowClosed(IInspectable const&, WindowEventArgs const&)
    {
        // Always release display/system sleep inhibition on exit
        SetThreadExecutionState(ES_CONTINUOUS);
        if (m_cursorHidden)
        {
            while (ShowCursor(TRUE) < 0) {}
            m_cursorHidden = false;
        }
        if (m_positionTimer)
        {
            m_positionTimer.Stop();
        }
        if (m_autoHideTimer)
        {
            m_autoHideTimer.Stop();
        }
        if (m_singleTapTimer)
        {
            m_singleTapTimer.Stop();
        }
        if (m_statsTimer)
        {
            m_statsTimer.Stop();
        }
        if (m_infoBarTimer)
        {
            m_infoBarTimer.Stop();
        }
        // Terminate any active AI pipeline child tree (python + ffmpeg + llama-server)
        uint32_t aiPid = m_aiChildPid.exchange(0);
        if (aiPid != 0)
        {
            std::wstring killCmd = L"taskkill /F /T /PID " + std::to_wstring(aiPid);
            STARTUPINFOW ksi{};
            ksi.cb = sizeof(ksi);
            ksi.dwFlags = STARTF_USESHOWWINDOW;
            ksi.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION kpi{};
            if (CreateProcessW(nullptr, killCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &ksi, &kpi))
            {
                WaitForSingleObject(kpi.hProcess, 1500);
                CloseHandle(kpi.hThread);
                CloseHandle(kpi.hProcess);
            }
        }
        // Close SettingsWindow before saving MainWindow state so uncommitted settings cannot overwrite it
        if (m_settingsWindow)
        {
            m_settingsWindow.Close();
            m_settingsWindow = nullptr;
        }
        SaveCurrentSettings();
        if (m_backend)
        {
            m_backend->Shutdown();
            m_backend.reset();
        }
    }

    bool MainWindow::IsMediaFilePath(std::wstring const& pathOrUri)
    {
        std::wstring ext = std::filesystem::path(pathOrUri).extension().wstring();
        for (auto& ch : ext)
        {
            ch = static_cast<wchar_t>(std::towlower(ch));
        }
        static const wchar_t* kExts[] = {
            L".mkv", L".mp4", L".avi", L".webm", L".mov", L".wmv", L".flv", L".mpg",
            L".mpeg", L".m4v", L".3gp", L".ts", L".m2ts", L".mp3", L".flac", L".wav",
            L".ogg", L".m4a", L".aac", L".opus", L".wma"
        };
        for (const wchar_t* candidate : kExts)
        {
            if (ext == candidate)
            {
                return true;
            }
        }
        return false;
    }

    std::vector<std::wstring> MainWindow::CollectMediaFilesInFolder(std::wstring const& folderPath)
    {
        std::vector<std::wstring> files;
        std::error_code ec;
        for (auto const& entry : std::filesystem::directory_iterator(folderPath, ec))
        {
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc))
            {
                continue;
            }
            std::wstring full = entry.path().wstring();
            if (IsMediaFilePath(full))
            {
                files.push_back(std::move(full));
            }
        }
        auto lowered = [](std::wstring value) {
            for (auto& ch : value)
            {
                ch = static_cast<wchar_t>(std::towlower(ch));
            }
            return value;
        };
        std::sort(files.begin(), files.end(), [&](const std::wstring& a, const std::wstring& b) {
            const std::wstring nameA = lowered(std::filesystem::path(a).filename().wstring());
            const std::wstring nameB = lowered(std::filesystem::path(b).filename().wstring());
            if (nameA != nameB)
            {
                return nameA < nameB;
            }
            return lowered(a) < lowered(b);
        });
        return files;
    }

    void MainWindow::RefreshPlaylistView(bool followCurrent)
    {
        // During a drag-reorder sync, entry refreshes are deferred: rebuilding the
        // Items collection mid-drag would fight the ListView drag visuals.
        if (m_playlistReorderSync)
        {
            m_playlistRefreshPending = true;
            return;
        }

        auto items = PlaylistListView().Items();
        const int32_t selectedBefore = PlaylistListView().SelectedIndex();
        const int32_t previousCurrent = m_lastPlaylistCurrentIndex;

        auto current = m_playlistManager.CurrentIndex();
        items.Clear();
        size_t index = 0;
        for (auto const& entry : m_playlistManager.Items())
        {
            // Current-track marker: the template binds plain strings, so the
            // "play" prefix is baked into the row text at refresh time.
            const bool isCurrent = current.has_value() && *current == index;
            items.Append(box_value(hstring{ isCurrent ? (L"\u25B6 " + entry.DisplayTitle) : entry.DisplayTitle }));
            ++index;
        }

        // Selection policy: follow CurrentIndex only on an explicit track change
        // (followCurrent) or when the user has not manually selected another row
        // since the last refresh (selection still sits on the previous current).
        // Otherwise preserve the user's selection across Add/refresh churn.
        const int32_t currentIndex = current.has_value() ? static_cast<int32_t>(*current) : -1;
        const bool userHasOtherSelection = selectedBefore >= 0
            && selectedBefore != previousCurrent
            && selectedBefore < static_cast<int32_t>(items.Size());
        if (followCurrent || !userHasOtherSelection)
        {
            if (currentIndex >= 0 && currentIndex < static_cast<int32_t>(items.Size()))
            {
                PlaylistListView().SelectedIndex(currentIndex);
            }
        }
        else
        {
            PlaylistListView().SelectedIndex(selectedBefore);
        }
        m_lastPlaylistCurrentIndex = currentIndex;
    }

    void MainWindow::AddToPlaylist(std::wstring const& uriOrPath)
    {
        if (!uriOrPath.empty())
        {
            m_playlistManager.Add(uriOrPath);
        }
    }

    void MainWindow::AttachExternalSubtitleToNativePlayer(std::wstring const& subPath)
    {
        if (!m_mediaPlayer || !m_currentMediaSource || subPath.empty())
        {
            return;
        }
        try
        {
            std::wstring full = std::filesystem::absolute(subPath).wstring();
            std::replace(full.begin(), full.end(), L'\\', L'/');
            winrt::Windows::Foundation::Uri subUri{ hstring{ L"file:///" + full } };
            auto timedText = winrt::Windows::Media::Core::TimedTextSource::CreateFromUri(subUri);
            m_currentMediaSource.ExternalTimedTextSources().Append(timedText);
            auto playbackItem = winrt::Windows::Media::Playback::MediaPlaybackItem(m_currentMediaSource);
            double savedPos = m_lastPositionSeconds;
            bool wasPlaying = (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing);
            m_mediaPlayer.Source(playbackItem);
            if (savedPos > 0.5)
            {
                m_mediaPlayer.PlaybackSession().Position(
                    winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(savedPos * 10000000.0) });
            }
            if (wasPlaying)
            {
                m_mediaPlayer.Play();
            }
            ShowInfoBar(InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("main_subtitle_loaded") },
                hstring{ std::filesystem::path(subPath).filename().wstring() });
        }
        catch (winrt::hresult_error const& ex)
        {
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("main_subtitle_not_supported") }, ex.message());
        }
    }

    void MainWindow::OpenMediaUri(std::wstring const& uriOrPath, bool addToPlaylist)
    {
        if (uriOrPath.empty())
        {
            return;
        }

        if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && m_currentMediaPath != uriOrPath)
        {
            m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
            m_settingsStore.SavePositions();
        }

        m_currentMediaPath = uriOrPath;
        m_lastPositionSeconds = 0.0;

        if (addToPlaylist)
        {
            m_playlistManager.Add(uriOrPath);
            if (m_playlistManager.Count() > 0)
            {
                m_playlistManager.SelectAt(m_playlistManager.Count() - 1);
            }
        }

        std::filesystem::path p(uriOrPath);
        // 4.7: do not touch TitleBar/SMTC yet. The previous successful title stays
        // visible (no flicker) until this attempt succeeds: native MediaOpened
        // applies it, mpv applies it on the first Playing transition for this path.
        m_pendingSuccessTitle = true;
        m_pendingTitlePath = uriOrPath;
        NotificationInfoBar().IsOpen(false);
        if (m_settingsStore.Data().LaunchInFullscreen && !m_isFullscreen)
        {
            ToggleFullscreen_Click(nullptr, nullptr);
        }

        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            try
            {
                winrt::Windows::Foundation::Uri uri{ nullptr };
                bool isLocal = (uriOrPath.find(L"://") == std::wstring::npos);
                if (!isLocal)
                {
                    uri = winrt::Windows::Foundation::Uri{ hstring{ uriOrPath } };
                }
                else
                {
                    std::wstring full = std::filesystem::absolute(uriOrPath).wstring();
                    std::replace(full.begin(), full.end(), L'\\', L'/');
                    uri = winrt::Windows::Foundation::Uri{ hstring{ L"file:///" + full } };
                }
                m_currentMediaSource = winrt::Windows::Media::Core::MediaSource::CreateFromUri(uri);
                if (isLocal && m_settingsStore.Data().AutoLoadSubtitles)
                {
                    std::error_code ec;
                    for (const wchar_t* ext : { L".srt", L".vtt" })
                    {
                        auto subCandidate = p;
                        subCandidate.replace_extension(ext);
                        if (std::filesystem::exists(subCandidate, ec))
                        {
                            std::wstring subFull = std::filesystem::absolute(subCandidate, ec).wstring();
                            std::replace(subFull.begin(), subFull.end(), L'\\', L'/');
                            auto tts = winrt::Windows::Media::Core::TimedTextSource::CreateFromUri(
                                winrt::Windows::Foundation::Uri{ hstring{ L"file:///" + subFull } });
                            m_currentMediaSource.ExternalTimedTextSources().Append(tts);
                            break;
                        }
                    }
                }
                auto playbackItem = winrt::Windows::Media::Playback::MediaPlaybackItem(m_currentMediaSource);
                m_mediaPlayer.Source(playbackItem);
                if (m_settingsStore.Data().AutoPlayOnOpen)
                {
                    m_mediaPlayer.Play();
                }
                NotificationInfoBar().IsOpen(false);
            }
            catch (winrt::hresult_error const& ex)
            {
                HandlePlaybackError(::MpcWin11::Core::L10n("error_title"), ex.message().c_str());
            }
        }
        else if (m_backend)
        {
            m_pendingMpvResume = m_settingsStore.Data().RememberPosition;
            m_backend->Open(uriOrPath, m_settingsStore.Data().AutoPlayOnOpen);
        }
    }

    void MainWindow::PlayPlaylistItem(::MpcWin11::Core::PlaylistItem const* item)
    {
        if (!item)
        {
            return;
        }
        OpenMediaUri(item->PathOrUri, false);
        RefreshPlaylistView(true);
    }

    void MainWindow::ShowInfoBar(InfoBarSeverity severity, hstring const& title, hstring const& message)
    {
        // A persistent message must not be closed by an earlier ephemeral timer.
        if (m_infoBarTimer)
        {
            m_infoBarTimer.Stop();
        }
        NotificationInfoBar().Severity(severity);
        NotificationInfoBar().Title(title);
        NotificationInfoBar().Message(message);
        // Default: no stale action button from a previous error message.
        NotificationInfoBar().ActionButton(nullptr);
        NotificationInfoBar().IsOpen(true);
    }

    void MainWindow::ShowEphemeralInfoBar(InfoBarSeverity severity, hstring const& title, hstring const& message)
    {
        ShowInfoBar(severity, title, message);
        if (!m_infoBarTimer)
        {
            m_infoBarTimer = DispatcherTimer{};
            m_infoBarTimer.Interval(std::chrono::seconds(3));
            m_infoBarTimer.Tick([this](IInspectable const&, IInspectable const&)
            {
                NotificationInfoBar().IsOpen(false);
                if (m_infoBarTimer)
                {
                    m_infoBarTimer.Stop();
                }
            });
        }
        m_infoBarTimer.Stop();
        m_infoBarTimer.Start();
    }

    bool MainWindow::HasNextPlaylistItem() const
    {
        if (m_playlistManager.Count() == 0)
        {
            return false;
        }
        using ::MpcWin11::Core::RepeatMode;
        if (m_playlistManager.GetRepeatMode() == RepeatMode::One)
        {
            return false;
        }
        if (m_playlistManager.IsShuffleEnabled() && m_playlistManager.Count() > 1)
        {
            return true;
        }
        auto current = m_playlistManager.CurrentIndex();
        if (!current.has_value())
        {
            return true;
        }
        return (*current + 1 < m_playlistManager.Count()) || m_playlistManager.GetRepeatMode() == RepeatMode::All;
    }

    void MainWindow::ApplyPendingSuccessTitle()
    {
        if (!m_pendingSuccessTitle || m_pendingTitlePath != m_currentMediaPath)
        {
            return;
        }
        m_pendingSuccessTitle = false;
        std::filesystem::path p(m_pendingTitlePath);
        std::wstring title = p.has_filename() ? p.filename().wstring() : m_pendingTitlePath;
        const int32_t mode = m_settingsStore.Data().TitleBarDisplayMode;
        if (mode == 1)
        {
            AppTitleBar().Title(hstring{ m_pendingTitlePath });
        }
        else if (mode == 2)
        {
            AppTitleBar().Title(L"MPC-HC");
        }
        else
        {
            AppTitleBar().Title(hstring{ title });
        }
        UpdateSmtcMetadata(title);
        m_hasSuccessfulTitle = true;
    }

    void MainWindow::HandlePlaybackError(std::wstring const& title, std::wstring const& rawDetail)
    {
        using ::MpcWin11::Core::L10n;
        using ::MpcWin11::Core::RepeatMode;

        // The failed attempt never earns the TitleBar/SMTC title (4.7).
        m_pendingSuccessTitle = false;
        m_pendingTitlePath.clear();
        if (!m_hasSuccessfulTitle)
        {
            AppTitleBar().Title(L"MPC-HC");
        }

        // Confirmed open failure: drop the dead path from Recent (4.5).
        if (!m_currentMediaPath.empty() && m_settingsStore.RemoveRecentMedia(m_currentMediaPath))
        {
            if (m_recentRecordedPath == m_currentMediaPath)
            {
                m_recentRecordedPath.clear();
            }
            RefreshRecentUi();
        }

        // Consecutive-error accounting over distinct paths (repeated error events
        // for the same failed load must not trip the terminal state spuriously).
        if (m_currentMediaPath != m_lastCountedErrorPath)
        {
            m_lastCountedErrorPath = m_currentMediaPath;
            ++m_consecutiveErrorCount;
        }
        const int32_t playlistCount = static_cast<int32_t>(m_playlistManager.Count());
        const bool terminal = playlistCount > 0 && m_consecutiveErrorCount >= playlistCount;

        // Minimal friendly classification from the raw detail/path.
        std::wstring hay = title + L" " + rawDetail;
        for (auto& ch : hay)
        {
            ch = static_cast<wchar_t>(std::towlower(ch));
        }
        auto contains = [&hay](const wchar_t* needle) { return hay.find(needle) != std::wstring::npos; };

        const bool isUrl = m_currentMediaPath.find(L"://") != std::wstring::npos;
        bool localMissing = false;
        if (!isUrl && !m_currentMediaPath.empty())
        {
            std::error_code ec;
            localMissing = !std::filesystem::exists(std::filesystem::path(m_currentMediaPath), ec);
        }

        std::wstring summary;
        bool unsupported = false;
        if (localMissing || contains(L"no such file") || contains(L"file not found")
            || contains(L"does not exist") || contains(L"cannot find"))
        {
            summary = L10n("err_not_found");
        }
        else if ((isUrl && (contains(L"404") || contains(L"403") || contains(L"status code")
            || contains(L"failed to open") || contains(L"could not open")))
            || contains(L"network") || contains(L"timed out") || contains(L"timeout")
            || contains(L"connection") || contains(L"dns"))
        {
            summary = L10n("err_network");
        }
        else if (contains(L"unsupported") || contains(L"unknown format") || contains(L"codec")
            || contains(L"decode") || contains(L"invalid data") || contains(L"format"))
        {
            summary = L10n("err_unsupported");
            unsupported = true;
        }
        else
        {
            summary = L10n("err_generic");
        }
        if (terminal)
        {
            summary = L10n("err_all_failed");
        }

        std::wstring message = summary;
        if (!rawDetail.empty())
        {
            message += L"\n" + rawDetail;
        }
        if (unsupported && !terminal)
        {
            // Textual hint only; no backend-switch button (4.6).
            message += L"\n" + L10n("err_backend_hint");
        }

        if (terminal)
        {
            // Whole playlist failed back-to-back: stop instead of looping forever.
            if (m_useNativeMediaPlayer && m_mediaPlayer)
            {
                m_mediaPlayer.Pause();
            }
            else if (m_backend)
            {
                m_backend->Stop();
            }
            UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
        }
        else
        {
            UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Error);
        }

        ShowInfoBar(InfoBarSeverity::Error, hstring{ title }, hstring{ message });

        const bool canPlayNext = !terminal
            && HasNextPlaylistItem()
            && m_playlistManager.GetRepeatMode() != RepeatMode::One;
        if (canPlayNext)
        {
            Button playNextButton;
            playNextButton.Content(box_value(hstring{ L10n("play_next") }));
            auto weak = get_weak();
            playNextButton.Click([weak](IInspectable const&, RoutedEventArgs const&)
            {
                if (auto strong = weak.get())
                {
                    if (strong->m_playlistManager.GetRepeatMode() != ::MpcWin11::Core::RepeatMode::One)
                    {
                        if (auto* next = strong->m_playlistManager.Next())
                        {
                            strong->PlayPlaylistItem(next);
                        }
                    }
                }
            });
            NotificationInfoBar().ActionButton(playNextButton);
        }
    }

    void MainWindow::RecordRecentForCurrentPath()
    {
        if (m_currentMediaPath.empty() || m_currentMediaPath == m_recentRecordedPath)
        {
            return;
        }
        m_recentRecordedPath = m_currentMediaPath;
        m_settingsStore.AddRecentMedia(m_currentMediaPath);
        RefreshRecentUi();
    }

    void MainWindow::UpdateEmptyState()
    {
        // Empty path is the dominant condition. Playing is included because the
        // mpv backend reports Playing for its idle player (pause=false property
        // event) before anything is loaded; Loading stays hidden per spec.
        const bool show = m_currentMediaPath.empty()
            && (m_playbackState == ::MpcWin11::Playback::PlaybackState::Idle
                || m_playbackState == ::MpcWin11::Playback::PlaybackState::Stopped
                || m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing);
        EmptyStateCard().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::RefreshRecentUi()
    {
        using ::MpcWin11::Core::L10n;
        auto& recents = m_settingsStore.Data().RecentMediaPaths;

        auto displayName = [](std::wstring const& path) {
            std::filesystem::path p(path);
            return p.has_filename() ? p.filename().wstring() : path;
        };

        // Empty-state card buttons.
        EmptyRecentPanel().Children().Clear();
        for (auto const& path : recents)
        {
            Button button;
            const std::wstring name = displayName(path);
            button.Content(box_value(hstring{ name }));
            button.Tag(box_value(hstring{ path }));
            button.HorizontalAlignment(HorizontalAlignment::Stretch);
            Automation::AutomationProperties::SetName(button, hstring{ L10n("open_recent") + L": " + name });
            auto weak = get_weak();
            button.Click([weak](IInspectable const& sender, RoutedEventArgs const& e)
            {
                if (auto strong = weak.get())
                {
                    strong->RecentItem_Click(sender, e);
                }
            });
            EmptyRecentPanel().Children().Append(button);
        }

        // File > Open Recent submenu.
        auto subItem = OpenRecentSubItem();
        subItem.Items().Clear();
        if (recents.empty())
        {
            MenuFlyoutItem emptyItem;
            emptyItem.Text(hstring{ L10n("no_recent_files") });
            emptyItem.IsEnabled(false);
            subItem.Items().Append(emptyItem);
        }
        else
        {
            for (auto const& path : recents)
            {
                MenuFlyoutItem item;
                item.Text(hstring{ displayName(path) });
                item.Tag(box_value(hstring{ path }));
                auto weak = get_weak();
                item.Click([weak](IInspectable const& sender, RoutedEventArgs const& e)
                {
                    if (auto strong = weak.get())
                    {
                        strong->RecentItem_Click(sender, e);
                    }
                });
                subItem.Items().Append(item);
            }
        }
        subItem.Items().Append(MenuFlyoutSeparator{});
        MenuFlyoutItem clearItem;
        clearItem.Text(hstring{ L10n("clear_recent") });
        clearItem.IsEnabled(!recents.empty());
        auto weak = get_weak();
        clearItem.Click([weak](IInspectable const& sender, RoutedEventArgs const& e)
        {
            if (auto strong = weak.get())
            {
                strong->ClearRecent_Click(sender, e);
            }
        });
        subItem.Items().Append(clearItem);
    }

    void MainWindow::RecentItem_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto element = sender.try_as<FrameworkElement>())
        {
            if (auto tag = element.Tag().try_as<hstring>())
            {
                OpenMediaUri(tag->c_str(), true);
            }
        }
    }

    void MainWindow::ClearRecent_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_settingsStore.ClearRecentMedia();
        m_recentRecordedPath.clear();
        RefreshRecentUi();
    }

    void MainWindow::UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState state)
    {
        const bool playbackStateChanged = (state != m_playbackState);
        m_playbackState = state;
        if (playbackStateChanged)
        {
            using ::MpcWin11::Core::L10n;
            switch (state)
            {
            case ::MpcWin11::Playback::PlaybackState::Loading:
                PlaybackStateLiveText().Text(hstring{ L10n("state_loading") });
                break;
            case ::MpcWin11::Playback::PlaybackState::Playing:
                PlaybackStateLiveText().Text(hstring{ L10n("state_playing") });
                break;
            case ::MpcWin11::Playback::PlaybackState::Paused:
                PlaybackStateLiveText().Text(hstring{ L10n("state_paused") });
                break;
            case ::MpcWin11::Playback::PlaybackState::Error:
                PlaybackStateLiveText().Text(hstring{ L10n("state_error") });
                break;
            case ::MpcWin11::Playback::PlaybackState::Idle:
            case ::MpcWin11::Playback::PlaybackState::Stopped:
            default:
                PlaybackStateLiveText().Text(hstring{ L10n("state_stopped") });
                break;
            }
        }
        if (state == ::MpcWin11::Playback::PlaybackState::Playing)
        {
            // A fresh Playing transition re-arms PauseWhenMinimized (the positional
            // timer stops while paused, so it cannot observe the restore itself).
            m_pausedWhenMinimized = false;
            // Successful playback breaks any run of consecutive open errors (4.6).
            m_consecutiveErrorCount = 0;
            m_lastCountedErrorPath.clear();
        }
        UpdateTaskbarState(state);
        if (!m_useNativeMediaPlayer && m_windowSmtc && m_settingsStore.Data().EnableSmtc)
        {
            using SmtcStatus = winrt::Windows::Media::MediaPlaybackStatus;
            if (state == ::MpcWin11::Playback::PlaybackState::Playing) m_windowSmtc.PlaybackStatus(SmtcStatus::Playing);
            else if (state == ::MpcWin11::Playback::PlaybackState::Paused) m_windowSmtc.PlaybackStatus(SmtcStatus::Paused);
            else if (state == ::MpcWin11::Playback::PlaybackState::Loading) m_windowSmtc.PlaybackStatus(SmtcStatus::Changing);
            else m_windowSmtc.PlaybackStatus(SmtcStatus::Stopped);
        }
        if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing && m_settingsStore.Data().PreventDisplaySleep)
        {
            SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);
        }
        else
        {
            SetThreadExecutionState(ES_CONTINUOUS);
        }
        if (m_positionTimer)
        {
            if (state == ::MpcWin11::Playback::PlaybackState::Playing)
            {
                m_positionTimer.Start();
            }
            else
            {
                m_positionTimer.Stop();
            }
        }
        if (state != ::MpcWin11::Playback::PlaybackState::Playing)
        {
            ResetAutoHideTimer();
        }
        else if (m_autoHideTimer && m_settingsStore.Data().AutoHideControls)
        {
            m_autoHideTimer.Stop();
            m_autoHideTimer.Start();
        }
        switch (state)
        {
        case ::MpcWin11::Playback::PlaybackState::Loading:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("loading") });
            AppTitleBar().Subtitle(L"");
            EmptyStateCard().Visibility(Visibility::Collapsed);
            StatusBarGrid().Visibility(Visibility::Visible);
            Automation::AutomationProperties::SetName(BufferingProgressBar(), hstring{ ::MpcWin11::Core::L10n("buffering") });
            BufferingProgressBar().Visibility(Visibility::Visible);
            break;
        case ::MpcWin11::Playback::PlaybackState::Playing:
            // 4.7 (mpv): first Playing transition for the pending path earns the
            // TitleBar/SMTC title, once. Native applies it in MediaOpened instead.
            ApplyPendingSuccessTitle();
            // 4.5: record Recent on the first Playing transition for this path
            // (guarded by m_recentRecordedPath, so pause/resume does not rewrite).
            if (playbackStateChanged)
            {
                RecordRecentForCurrentPath();
            }
            if (!m_useNativeMediaPlayer && m_pendingMpvResume && m_backend && !m_currentMediaPath.empty())
            {
                m_pendingMpvResume = false;
                double saved = m_settingsStore.GetSavedPosition(m_currentMediaPath);
                if (saved >= 1.0 && (m_durationSeconds <= 0.0 || saved < m_durationSeconds - 3.0))
                {
                    m_backend->Seek(saved, false);
                }
            }
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("state_playing") });
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE769");
            Automation::AutomationProperties::SetName(PlayPauseButton(), hstring{ ::MpcWin11::Core::L10n("pause_label") });
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Paused:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("state_paused") });
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE768");
            Automation::AutomationProperties::SetName(PlayPauseButton(), hstring{ ::MpcWin11::Core::L10n("play_label") });
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Error:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("state_error") });
            AppTitleBar().Subtitle(hstring{ ::MpcWin11::Core::L10n("state_error") });
            PlayPauseIcon().Glyph(L"\uE768");
            Automation::AutomationProperties::SetName(PlayPauseButton(), hstring{ ::MpcWin11::Core::L10n("play_label") });
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Idle:
        case ::MpcWin11::Playback::PlaybackState::Stopped:
        default:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("state_stopped") });
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE768");
            Automation::AutomationProperties::SetName(PlayPauseButton(), hstring{ ::MpcWin11::Core::L10n("play_label") });
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        }
        UpdateEmptyState();
    }

    void MainWindow::UpdatePositionUi(double seconds, double duration)
    {
        // 4.9: while the user is pointer-scrubbing, never overwrite the slider
        // thumb or the time label from engine ticks (duration may still update).
        if (m_isScrubbing)
        {
            m_durationSeconds = duration;
            return;
        }
        m_lastPositionSeconds = seconds;
        m_durationSeconds = duration;
        if (duration > 0.0 && std::abs(duration - m_chapterTickDuration) > 1.0)
        {
            m_chapterTickDuration = duration;
            RebuildChapterTicks();
        }
        m_isUpdatingSeekSlider = true;
        if (duration > 0.0)
        {
            SeekSlider().Maximum(duration);
            SeekSlider().IsEnabled(true);
            SeekSlider().Value(seconds);
        }
        else
        {
            // No media / unknown duration: no fictitious 0..100 range for the user to scrub.
            SeekSlider().Maximum(0.0);
            SeekSlider().Value(0.0);
            SeekSlider().IsEnabled(false);
        }
        m_isUpdatingSeekSlider = false;

        const bool forceHours = m_settingsStore.Data().TimeAlwaysShowHours || (duration >= 3600.0);
        std::wstring rightTime = m_settingsStore.Data().TimeShowRemaining && duration > 0.0
            ? (L"-" + FormatTime((duration - seconds) > 0.0 ? (duration - seconds) : 0.0, forceHours))
            : FormatTime(duration, forceHours);
        std::wstring timeText = FormatTime(seconds, forceHours) + L" / " + rightTime;
        TimeTextBlock().Text(hstring{ timeText });
        UpdateTaskbarProgress(seconds, duration);
    }

    void MainWindow::UpdateTracksUi(std::vector<::MpcWin11::Playback::TrackInfo> const& tracks)
    {
        auto populate = [this, &tracks](MenuFlyoutSubItem const& menu, std::wstring const& targetKind, std::wstring const& groupName, bool addOffOption)
        {
            menu.Items().Clear();
            bool anySelected = false;
            int count = 0;

            for (auto const& track : tracks)
            {
                if (track.Kind != targetKind) continue;
                ++count;
                if (track.IsSelected) anySelected = true;

                RadioMenuFlyoutItem item;
                std::wstring label = L"#" + std::to_wstring(track.Id);
                if (!track.Title.empty()) label += L" " + track.Title;
                if (!track.Language.empty()) label += L" [" + track.Language + L"]";
                if (!track.Codec.empty()) label += L" (" + track.Codec + L")";
                item.Text(hstring{ label });
                item.GroupName(hstring{ groupName });
                item.IsChecked(track.IsSelected);

                int64_t id = track.Id;
                auto weak = get_weak();
                item.Click([weak, targetKind, id](IInspectable const&, RoutedEventArgs const&)
                {
                    if (auto strong = weak.get())
                    {
                        if (strong->m_backend)
                        {
                            strong->m_backend->SelectTrack(targetKind, id);
                        }
                    }
                });
                menu.Items().Append(item);
            }

            if (addOffOption && count > 0)
            {
                menu.Items().Append(MenuFlyoutSeparator{});
                RadioMenuFlyoutItem offItem;
                offItem.Text(hstring{ ::MpcWin11::Core::L10n("stats_off") });
                offItem.GroupName(hstring{ groupName });
                offItem.IsChecked(!anySelected);
                auto weak = get_weak();
                offItem.Click([weak, targetKind](IInspectable const&, RoutedEventArgs const&)
                {
                    if (auto strong = weak.get())
                    {
                        if (strong->m_backend)
                        {
                            strong->m_backend->SelectTrack(targetKind, 0);
                        }
                    }
                });
                menu.Items().Append(offItem);
            }

            if (count == 0)
            {
                MenuFlyoutItem emptyItem;
                emptyItem.Text(hstring{ ::MpcWin11::Core::L10n("main_none") });
                emptyItem.IsEnabled(false);
                menu.Items().Append(emptyItem);
            }
        };

        populate(VideoTrackSubMenu(), L"video", L"MenuVideoTracks", false);
        populate(AudioTrackSubMenu(), L"audio", L"MenuAudioTracks", true);
        populate(SubtitleTrackSubMenu(), L"sub", L"MenuSubtitleTracks", true);

        populate(DockVideoTrackSubMenu(), L"video", L"DockVideoTracks", false);
        populate(DockAudioTrackSubMenu(), L"audio", L"DockAudioTracks", true);
        populate(DockSubtitleTrackSubMenu(), L"sub", L"DockSubtitleTracks", true);
    }

    void MainWindow::UpdateChaptersUi(std::vector<::MpcWin11::Playback::ChapterInfo> const& chapters)
    {
        m_chapters = chapters;
        auto populate = [this, &chapters](MenuFlyoutSubItem const& menu, std::wstring const& groupName)
        {
            menu.Items().Clear();
            int32_t currentIndex = -1;
            for (auto const& ch : chapters)
            {
                if (m_lastPositionSeconds >= ch.TimeSeconds)
                {
                    currentIndex = ch.Index;
                }
                else
                {
                    break;
                }
            }
            if (chapters.empty())
            {
                MenuFlyoutItem emptyItem;
                emptyItem.Text(hstring{ ::MpcWin11::Core::L10n("main_no_chapters") });
                emptyItem.IsEnabled(false);
                menu.Items().Append(emptyItem);
                return;
            }
            for (auto const& ch : chapters)
            {
                RadioMenuFlyoutItem item;
                std::wstring label = FormatTime(ch.TimeSeconds, m_durationSeconds >= 3600.0) + L"  " + ch.Title;
                item.Text(hstring{ label });
                item.GroupName(hstring{ groupName });
                item.IsChecked(ch.Index == currentIndex);
                int32_t idx = ch.Index;
                auto weak = get_weak();
                item.Click([weak, idx](IInspectable const&, RoutedEventArgs const&)
                {
                    if (auto strong = weak.get())
                    {
                        if (strong->m_backend) strong->m_backend->SelectChapter(idx);
                    }
                });
                menu.Items().Append(item);
            }
        };
        populate(ChaptersSubMenu(), L"MenuChapters");
        populate(DockChaptersSubMenu(), L"DockChapters");
        RebuildChapterTicks();
    }

    void MainWindow::RebuildChapterTicks()
    {
        auto canvas = ChapterTickCanvas();
        canvas.Children().Clear();
        const double width = canvas.ActualWidth();
        if (width <= 1.0 || m_durationSeconds <= 0.0 || m_chapters.empty())
        {
            return;
        }
        const bool dark = RootGrid().ActualTheme() == ElementTheme::Dark;
        auto brush = Media::SolidColorBrush(dark ? Colors::LightGray() : Colors::DimGray());
        for (auto const& chapter : m_chapters)
        {
            if (chapter.TimeSeconds <= 0.0 || chapter.TimeSeconds >= m_durationSeconds)
            {
                continue;
            }
            winrt::Microsoft::UI::Xaml::Shapes::Rectangle tick;
            tick.Width(2.0);
            tick.Height(10.0);
            tick.Fill(brush);
            const double ratio = chapter.TimeSeconds / m_durationSeconds;
            Canvas::SetLeft(tick, ratio * width - 1.0);
            Canvas::SetTop(tick, 3.0);
            canvas.Children().Append(tick);
        }
    }

    void MainWindow::SeekBarContainer_SizeChanged(IInspectable const&, SizeChangedEventArgs const&)
    {
        // Tick positions are proportional; re-place them at the new width.
        RebuildChapterTicks();
    }

    void MainWindow::UpdateAudioDevicesUi(std::vector<::MpcWin11::Playback::AudioDeviceInfo> const& devices)
    {
        auto menu = DockAudioDeviceSubMenu();
        menu.Items().Clear();
        if (devices.empty())
        {
            MenuFlyoutItem emptyItem;
            emptyItem.Text(hstring{ ::MpcWin11::Core::L10n("main_default_only") });
            emptyItem.IsEnabled(false);
            menu.Items().Append(emptyItem);
            return;
        }
        for (auto const& dev : devices)
        {
            RadioMenuFlyoutItem item;
            item.Text(hstring{ dev.Description });
            item.GroupName(L"AudioOutputDevices");
            item.IsChecked(dev.IsSelected);
            std::wstring devName = dev.Name;
            auto weak = get_weak();
            item.Click([weak, devName](IInspectable const&, RoutedEventArgs const&)
            {
                if (auto strong = weak.get())
                {
                    if (strong->m_backend) strong->m_backend->SelectAudioDevice(devName);
                }
            });
            menu.Items().Append(item);
        }
    }

    void MainWindow::SeekBarContainer_PointerMoved(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        if (!m_settingsStore.Data().ShowSeekHoverPreview || m_durationSeconds <= 0.0)
        {
            SeekHoverCard().Visibility(Visibility::Collapsed);
            return;
        }
        double width = SeekBarContainer().ActualWidth();
        if (width <= 1.0) return;

        auto ptInBar = e.GetCurrentPoint(SeekBarContainer()).Position();
        double ratio = std::clamp(static_cast<double>(ptInBar.X) / width, 0.0, 1.0);
        double hoverSec = ratio * m_durationSeconds;

        std::wstring label = FormatTime(hoverSec, m_durationSeconds >= 3600.0);
        for (auto it = m_chapters.rbegin(); it != m_chapters.rend(); ++it)
        {
            if (hoverSec >= it->TimeSeconds)
            {
                label += L"  " + it->Title;
                break;
            }
        }
        SeekHoverText().Text(hstring{ label });

        auto ptInRoot = e.GetCurrentPoint(RootGrid()).Position();
        double rootW = RootGrid().ActualWidth();
        double left = static_cast<double>(ptInRoot.X) - 36.0;
        if (left < 16.0) left = 16.0;
        if (rootW > 180.0 && left > rootW - 180.0) left = rootW - 180.0;
        SeekHoverCard().Margin(Thickness{ left, 0.0, 0.0, 66.0 });
        SeekHoverCard().Visibility(Visibility::Visible);
    }

    void MainWindow::SeekBarContainer_PointerExited(IInspectable const&, PointerRoutedEventArgs const&)
    {
        SeekHoverCard().Visibility(Visibility::Collapsed);
    }

    std::wstring MainWindow::FormatTime(double seconds, bool forceHours)
    {
        if (seconds < 0.0 || !std::isfinite(seconds))
        {
            seconds = 0.0;
        }
        int64_t total = static_cast<int64_t>(seconds);
        int64_t h = total / 3600;
        int64_t m = (total % 3600) / 60;
        int64_t s = total % 60;
        wchar_t buf[32]{};
        if (forceHours || h > 0)
        {
            swprintf_s(buf, L"%lld:%02lld:%02lld", h, m, s);
        }
        else
        {
            swprintf_s(buf, L"%02lld:%02lld", m, s);
        }
        return buf;
    }

    void MainWindow::UpdateDockForWidth(double width)
    {
        if (width < 1.0)
        {
            return;
        }
        auto const& settings = m_settingsStore.Data();
        // Volume is now a 40px flyout button (4.8b) instead of the 68px inline
        // slider: it only needs to yield below 640px (same threshold as the time
        // label) so the dock does not clip at the 480px minimum window width.
        VolumeButton().Visibility(settings.ShowVolumeSlider && width >= 640.0 && !m_isMiniPlayer ? Visibility::Visible : Visibility::Collapsed);
        TimeTextBlock().Visibility(width >= 640.0 && !m_isMiniPlayer ? Visibility::Visible : Visibility::Collapsed);
        SpeedButton().Visibility(settings.ShowSpeedButton && width >= 540.0 && !m_isMiniPlayer ? Visibility::Visible : Visibility::Collapsed);
        if (m_isMiniPlayer)
        {
            // Compact overlay: keep only Play/Seek (+ overflow for the exit item);
            // the rest of the right dock stack is hidden.
            TracksButton().Visibility(Visibility::Collapsed);
            RepeatButton().Visibility(Visibility::Collapsed);
            MuteToggle().Visibility(Visibility::Collapsed);
            PlaylistToggle().Visibility(Visibility::Collapsed);
            FullscreenToggle().Visibility(Visibility::Collapsed);
        }
        else
        {
            TracksButton().Visibility(settings.ShowTracksButton ? Visibility::Visible : Visibility::Collapsed);
            RepeatButton().Visibility(Visibility::Visible);
            MuteToggle().Visibility(Visibility::Visible);
            PlaylistToggle().Visibility(settings.ShowPlaylistButton ? Visibility::Visible : Visibility::Collapsed);
            FullscreenToggle().Visibility(settings.ShowFullscreenButton ? Visibility::Visible : Visibility::Collapsed);
        }
        double hMargin = static_cast<double>(std::clamp(settings.DockHorizontalMargin, 0, 80));
        if (width < 640.0 && hMargin > 8.0)
        {
            hMargin = 8.0;
        }
        const double bMargin = static_cast<double>(std::clamp(settings.DockBottomMargin, 0, 48));
        TransportDock().Margin(Thickness{ hMargin, 0.0, hMargin, bMargin });
    }

    void MainWindow::RootGrid_SizeChanged(IInspectable const&, SizeChangedEventArgs const& e)
    {
        // Keep Overlay mode consistently for borderless floating-dock layout
        ContentSplitView().DisplayMode(SplitViewDisplayMode::Overlay);
        UpdateDockForWidth(e.NewSize().Width);
    }

    void MainWindow::RootGrid_DragOver(IInspectable const&, DragEventArgs const& e)
    {
        if (e.DataView().Contains(winrt::Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            e.AcceptedOperation(winrt::Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
        }
    }

    void MainWindow::RootGrid_Drop(IInspectable const&, DragEventArgs const& e)
    {
        if (!e.DataView().Contains(winrt::Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))
        {
            return;
        }
        auto op = e.DataView().GetStorageItemsAsync();
        auto weak = get_weak();
        op.Completed([weak, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status != winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                return;
            }
            auto items = asyncOp.GetResults();
            std::vector<std::wstring> paths;
            for (auto const& item : items)
            {
                // Dropped folders expand through the same name-sorted media
                // helper as Open Folder; dropped files keep their drop order.
                if (auto folder = item.try_as<winrt::Windows::Storage::StorageFolder>())
                {
                    auto folderFiles = MainWindow::CollectMediaFilesInFolder(folder.Path().c_str());
                    paths.insert(paths.end(), std::make_move_iterator(folderFiles.begin()), std::make_move_iterator(folderFiles.end()));
                }
                else if (auto file = item.try_as<winrt::Windows::Storage::StorageFile>())
                {
                    paths.emplace_back(file.Path().c_str());
                }
            }
            if (!paths.empty() && dispatcher)
            {
                dispatcher.TryEnqueue([weak, paths = std::move(paths)]()
                {
                    auto strong = weak.get();
                    if (!strong) return;
                    using State = ::MpcWin11::Playback::PlaybackState;
                    const bool playingLike = strong->m_playbackState == State::Playing
                        || strong->m_playbackState == State::Paused
                        || strong->m_playbackState == State::Loading;
                    if (!playingLike)
                    {
                        // Simple/idle player: autoplay the first dropped item.
                        strong->OpenMediaUri(paths[0], true);
                        for (size_t i = 1; i < paths.size(); ++i)
                        {
                            strong->AddToPlaylist(paths[i]);
                        }
                    }
                    else
                    {
                        // During playback: playlist only, never interrupt the item.
                        for (auto const& path : paths)
                        {
                            strong->AddToPlaylist(path);
                        }
                        std::wstring format = ::MpcWin11::Core::L10n("added_files");
                        const std::wstring num = std::to_wstring(paths.size());
                        const size_t pos = format.find(L"{0}");
                        if (pos != std::wstring::npos)
                        {
                            format.replace(pos, 3, num);
                        }
                        strong->ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ format }, L"");
                    }
                });
            }
        });
    }

    void MainWindow::RootGrid_PointerMoved(IInspectable const&, PointerRoutedEventArgs const&)
    {
        ResetAutoHideTimer();
    }

    bool MainWindow::SourceChainContainsTextBox(IInspectable const& source)
    {
        if (auto obj = source.try_as<DependencyObject>())
        {
            for (DependencyObject current = obj; current; current = Media::VisualTreeHelper::GetParent(current))
            {
                if (current.try_as<TextBox>())
                {
                    return true;
                }
            }
        }
        return false;
    }

    bool MainWindow::SourceChainIsInteractive(IInspectable const& source)
    {
        if (auto obj = source.try_as<DependencyObject>())
        {
            for (DependencyObject current = obj; current; current = Media::VisualTreeHelper::GetParent(current))
            {
                if (current.try_as<ButtonBase>() || current.try_as<RangeBase>() || current.try_as<ListView>()
                    || current.try_as<ListViewItem>() || current.try_as<ComboBox>() || current.try_as<MenuFlyoutItem>())
                {
                    return true;
                }
            }
        }
        return false;
    }

    void MainWindow::RootGridAccelerator_Invoked(IInspectable const& sender, KeyboardAcceleratorInvokedEventArgs const& args)
    {
        auto accelerator = sender.try_as<KeyboardAccelerator>();
        if (!accelerator)
        {
            return;
        }
        using winrt::Windows::System::VirtualKey;
        using winrt::Windows::System::VirtualKeyModifiers;
        const VirtualKey key = accelerator.Key();
        const VirtualKeyModifiers modifiers = accelerator.Modifiers();
        const bool ctrl = (modifiers & VirtualKeyModifiers::Control) == VirtualKeyModifiers::Control;
        const bool shift = (modifiers & VirtualKeyModifiers::Shift) == VirtualKeyModifiers::Shift;
        const bool alt = (modifiers & VirtualKeyModifiers::Menu) == VirtualKeyModifiers::Menu;

        IInspectable focused{ nullptr };
        if (auto xamlRoot = RootGrid().XamlRoot())
        {
            focused = FocusManager::GetFocusedElement(xamlRoot);
        }
        if (focused && SourceChainContainsTextBox(focused) && !ctrl && !alt)
        {
            return;
        }
        if (focused && SourceChainIsInteractive(focused))
        {
            if (key == VirtualKey::Space && !ctrl && !alt)
            {
                return;
            }
            if (key == VirtualKey::PageUp || key == VirtualKey::PageDown)
            {
                return;
            }
        }

        bool handled = true;
        if (key == VirtualKey::Space && !ctrl && !alt && !shift)
        {
            PlayPause_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::PageUp)
        {
            Previous_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::PageDown)
        {
            Next_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::O && ctrl && shift)
        {
            OpenFolder_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::O && ctrl)
        {
            OpenFile_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::Q && ctrl)
        {
            OpenUrl_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::S && ctrl && shift)
        {
            AiPipeline_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::S && ctrl)
        {
            Stop_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::L && ctrl)
        {
            LoadSubtitle_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::G && ctrl)
        {
            GoToTime_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::J && ctrl)
        {
            ToggleDisplayStats_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::A && ctrl)
        {
            ToggleOnTopItem().IsChecked(!ToggleOnTopItem().IsChecked());
            ToggleOnTop_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::Number0 && ctrl)
        {
            ToggleMenuBar_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::Number7 && ctrl)
        {
            TogglePlaylist_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::Enter && alt)
        {
            ToggleFullscreen_Click(nullptr, nullptr);
        }
        else if (key == VirtualKey::P && ctrl && shift)
        {
            ToggleMiniPlayer();
        }
        else
        {
            handled = false;
        }
        if (handled)
        {
            ResetAutoHideTimer();
            args.Handled(true);
        }
    }

    void MainWindow::RootGrid_KeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        using winrt::Windows::System::VirtualKey;
        const bool ctrl = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Control) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        const bool shift = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Shift) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        const bool alt = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Menu) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;

        if (SourceChainContainsTextBox(e.OriginalSource()))
        {
            return;
        }
        if (SourceChainIsInteractive(e.OriginalSource()))
        {
            const VirtualKey key = e.Key();
            if (key == VirtualKey::Space && !ctrl && !alt)
            {
                ResetAutoHideTimer();
                return;
            }
            if (key == VirtualKey::Enter && !alt)
            {
                ResetAutoHideTimer();
                return;
            }
            if (!ctrl && (key == VirtualKey::Left || key == VirtualKey::Right || key == VirtualKey::Up || key == VirtualKey::Down
                || key == VirtualKey::PageUp || key == VirtualKey::PageDown))
            {
                ResetAutoHideTimer();
                return;
            }
        }
        // Wake floating dock and cursor on keyboard navigation (Tab/arrows/shortcuts) for accessibility
        ResetAutoHideTimer();

        const double seekStep = static_cast<double>(m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5);
        const double volStep = static_cast<double>(m_settingsStore.Data().VolumeStep > 0 ? m_settingsStore.Data().VolumeStep : 5);

        const double seekStepSmall = static_cast<double>(m_settingsStore.Data().SeekStepSmallSeconds > 0 ? m_settingsStore.Data().SeekStepSmallSeconds : 1);
        const double speedStep = (m_settingsStore.Data().SpeedStep >= 0.05 && m_settingsStore.Data().SpeedStep <= 1.0) ? m_settingsStore.Data().SpeedStep : 0.25;
        switch (e.Key())
        {
        case VirtualKey::Space:
            // Handled by RootGrid KeyboardAccelerator (with interactive-focus guard).
            break;
        case VirtualKey::Enter:
            // Alt+Enter handled by RootGrid KeyboardAccelerator.
            break;
        case VirtualKey::F:
            if (!ctrl && !alt)
            {
                ToggleFullscreen_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::Escape:
            if (m_isMiniPlayer)
            {
                ToggleMiniPlayer();
                e.Handled(true);
            }
            else if (m_isFullscreen)
            {
                ToggleFullscreen_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::M:
            if (!alt)
            {
                Mute_Click(nullptr, nullptr);
                ResetAutoHideTimer();
                e.Handled(true);
            }
            break;
        case VirtualKey::O:
            // Ctrl+O / Ctrl+Shift+O handled by RootGrid KeyboardAccelerators.
            if (!ctrl && !alt)
            {
                OpenSettings_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::Q:
            // Ctrl+Q handled by RootGrid KeyboardAccelerator.
            break;
        case VirtualKey::S:
            // Ctrl+S / Ctrl+Shift+S handled by RootGrid KeyboardAccelerators.
            if (!ctrl && !alt)
            {
                if (m_backend) m_backend->CycleTrack(L"sub");
                e.Handled(true);
            }
            break;
        case VirtualKey::L:
            // Ctrl+L handled by RootGrid KeyboardAccelerator.
            break;
        case VirtualKey::G:
            // Ctrl+G handled by RootGrid KeyboardAccelerator.
            break;
        case VirtualKey::I:
            if (alt)
            {
                SaveImage_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::F5:
            SaveImage_Click(nullptr, nullptr);
            e.Handled(true);
            break;
        case VirtualKey::F10:
            if (shift)
            {
                MediaInfo_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::J:
            // Ctrl+J handled by RootGrid KeyboardAccelerator.
            break;
        case VirtualKey::V:
            if (!ctrl && !alt)
            {
                ToggleVsr_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::W:
            if (!ctrl && !alt)
            {
                if (m_backend) m_backend->ToggleSubtitlesVisibility();
                e.Handled(true);
            }
            break;
        case VirtualKey::Back:
            SetPlaybackRate(1.0);
            e.Handled(true);
            break;
        case VirtualKey::R:
            if (alt)
            {
                m_videoRotate = (m_videoRotate + 90) % 360;
                if (m_backend) m_backend->SetVideoRotate(m_videoRotate);
                SyncAspectRotateUi();
                {
                    std::wstring degMsg = ::MpcWin11::Core::L10n("main_deg_template");
                    const size_t degPos = degMsg.find(L"{0}");
                    if (degPos != std::wstring::npos) degMsg.replace(degPos, 3, std::to_wstring(m_videoRotate));
                    ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_rotate") }, hstring{ degMsg });
                }
                e.Handled(true);
            }
            else if (ctrl)
            {
                m_videoZoom = 0.0;
                m_videoRotate = 0;
                m_aspectRatio.clear();
                SyncAspectRotateUi();
                SetPlaybackRate(1.0);
                if (m_backend)
                {
                    m_backend->SetVideoZoom(0.0);
                    m_backend->SetVideoRotate(0);
                    m_backend->SetAspectRatio(L"");
                    m_backend->ClearAbLoop();
                }
                ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_reset_title") }, hstring{ ::MpcWin11::Core::L10n("main_reset_message") });
                e.Handled(true);
            }
            break;
        case VirtualKey::F1:
            m_settingsStore.Data().SubtitleDelayMs -= 100;
            if (m_backend) m_backend->SetSubtitleDelayMs(m_settingsStore.Data().SubtitleDelayMs);
            {
                std::wstring delayMsg = ::MpcWin11::Core::L10n("main_ms_template");
                const size_t delayPos = delayMsg.find(L"{0}");
                if (delayPos != std::wstring::npos) delayMsg.replace(delayPos, 3, std::to_wstring(m_settingsStore.Data().SubtitleDelayMs));
                ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_subtitle_delay") }, hstring{ delayMsg });
            }
            e.Handled(true);
            break;
        case VirtualKey::F2:
            m_settingsStore.Data().SubtitleDelayMs += 100;
            if (m_backend) m_backend->SetSubtitleDelayMs(m_settingsStore.Data().SubtitleDelayMs);
            {
                std::wstring delayMsg = ::MpcWin11::Core::L10n("main_ms_template");
                const size_t delayPos = delayMsg.find(L"{0}");
                if (delayPos != std::wstring::npos) delayMsg.replace(delayPos, 3, std::to_wstring(m_settingsStore.Data().SubtitleDelayMs));
                ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_subtitle_delay") }, hstring{ delayMsg });
            }
            e.Handled(true);
            break;
        case VirtualKey::Add:
            m_settingsStore.Data().AudioDelayMs += 50;
            if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
            {
                std::wstring delayMsg = ::MpcWin11::Core::L10n("main_ms_template");
                const size_t delayPos = delayMsg.find(L"{0}");
                if (delayPos != std::wstring::npos) delayMsg.replace(delayPos, 3, std::to_wstring(m_settingsStore.Data().AudioDelayMs));
                ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_audio_delay") }, hstring{ delayMsg });
            }
            e.Handled(true);
            break;
        case VirtualKey::Subtract:
            m_settingsStore.Data().AudioDelayMs -= 50;
            if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
            {
                std::wstring delayMsg = ::MpcWin11::Core::L10n("main_ms_template");
                const size_t delayPos = delayMsg.find(L"{0}");
                if (delayPos != std::wstring::npos) delayMsg.replace(delayPos, 3, std::to_wstring(m_settingsStore.Data().AudioDelayMs));
                ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_audio_delay") }, hstring{ delayMsg });
            }
            e.Handled(true);
            break;
        case VirtualKey::NumberPad9:
            ZoomIn_Click(nullptr, nullptr);
            e.Handled(true);
            break;
        case VirtualKey::NumberPad1:
            ZoomOut_Click(nullptr, nullptr);
            e.Handled(true);
            break;
        case VirtualKey::NumberPad5:
            ZoomReset_Click(nullptr, nullptr);
            e.Handled(true);
            break;
        case VirtualKey::Number1:
            if (ctrl)
            {
                ToggleSeekBarItem().IsChecked(!ToggleSeekBarItem().IsChecked());
                ToggleSeekBar_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::Number2:
            if (ctrl)
            {
                ToggleControlsItem().IsChecked(!ToggleControlsItem().IsChecked());
                ToggleControls_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::A:
            // Ctrl+A handled by RootGrid KeyboardAccelerator.
            if (!ctrl && !alt)
            {
                if (m_backend) m_backend->CycleTrack(L"audio");
                e.Handled(true);
            }
            break;
        case VirtualKey::Left:
            if (ctrl) StepBackward_Click(nullptr, nullptr);
            else SeekByDelta(shift ? -seekStepSmall : -seekStep);
            e.Handled(true);
            break;
        case VirtualKey::Right:
            if (ctrl) StepForward_Click(nullptr, nullptr);
            else SeekByDelta(shift ? seekStepSmall : seekStep);
            e.Handled(true);
            break;
        case VirtualKey::Up:
            if (ctrl) SetPlaybackRate(m_playbackRate + speedStep);
            else AdjustVolume(volStep);
            e.Handled(true);
            break;
        case VirtualKey::Down:
            if (ctrl) SetPlaybackRate(m_playbackRate - speedStep);
            else AdjustVolume(-volStep);
            e.Handled(true);
            break;
        case VirtualKey::PageUp:
            // Handled by RootGrid KeyboardAccelerator (with interactive-focus guard).
            break;
        case VirtualKey::PageDown:
            // Handled by RootGrid KeyboardAccelerator (with interactive-focus guard).
            break;
        case VirtualKey::Number0:
            // Ctrl+0 handled by RootGrid KeyboardAccelerator.
            break;
        case VirtualKey::Number7:
            // Ctrl+7 handled by RootGrid KeyboardAccelerator.
            break;
        default:
        {
            int vk = static_cast<int>(e.Key());
            if (vk == VK_OEM_4) { AbLoopSetA_Click(nullptr, nullptr); e.Handled(true); }
            else if (vk == VK_OEM_6) { AbLoopSetB_Click(nullptr, nullptr); e.Handled(true); }
            else if (vk == VK_OEM_5) { AbLoopClear_Click(nullptr, nullptr); e.Handled(true); }
            else if (vk == VK_OEM_PLUS && !ctrl)
            {
                m_settingsStore.Data().AudioDelayMs += 50;
                if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
                {
                    std::wstring delayMsg = ::MpcWin11::Core::L10n("main_ms_template");
                    const size_t delayPos = delayMsg.find(L"{0}");
                    if (delayPos != std::wstring::npos) delayMsg.replace(delayPos, 3, std::to_wstring(m_settingsStore.Data().AudioDelayMs));
                    ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_audio_delay") }, hstring{ delayMsg });
                }
                e.Handled(true);
            }
            else if (vk == VK_OEM_MINUS && !ctrl)
            {
                m_settingsStore.Data().AudioDelayMs -= 50;
                if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
                {
                    std::wstring delayMsg = ::MpcWin11::Core::L10n("main_ms_template");
                    const size_t delayPos = delayMsg.find(L"{0}");
                    if (delayPos != std::wstring::npos) delayMsg.replace(delayPos, 3, std::to_wstring(m_settingsStore.Data().AudioDelayMs));
                    ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_audio_delay") }, hstring{ delayMsg });
                }
                e.Handled(true);
            }
            break;
        }
        }
    }

    void MainWindow::CheckPauseWhenMinimized()
    {
        bool minimized = false;
        if (m_appWindow)
        {
            if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
            {
                minimized = presenter.State() == OverlappedPresenterState::Minimized;
            }
        }
        if (!minimized)
        {
            m_pausedWhenMinimized = false;
            return;
        }
        if (m_pausedWhenMinimized || !m_settingsStore.Data().PauseWhenMinimized)
        {
            return;
        }
        if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing)
        {
            m_pausedWhenMinimized = true;
            PlayPause_Click(nullptr, nullptr);
        }
    }

    void MainWindow::VideoViewportGrid_PointerPressed(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        // Clicking the (non-focusable) video surface must give keyboard focus to the
        // viewport so RootGrid accelerators/KeyDown (Space, PageUp/Down, Ctrl+*) fire.
        VideoViewportGrid().Focus(FocusState::Pointer);
        auto props = e.GetCurrentPoint(VideoViewportGrid()).Properties();
        if (!props.IsMiddleButtonPressed())
        {
            return;
        }
        e.Handled(true);
        // Indices match the settings combo: 0=None, 1=Fullscreen, 2=Mute, 3=Play/Pause.
        switch (m_settingsStore.Data().MiddleClickAction)
        {
        case 1:
            ToggleFullscreen_Click(nullptr, nullptr);
            break;
        case 2:
            Mute_Click(nullptr, nullptr);
            break;
        case 3:
            PlayPause_Click(nullptr, nullptr);
            break;
        default:
            break;
        }
    }

    void MainWindow::VideoViewportGrid_Tapped(IInspectable const&, TappedRoutedEventArgs const& e)
    {
        VideoViewportGrid().Focus(FocusState::Pointer);
        if (!m_settingsStore.Data().SingleClickPlayPause)
        {
            return;
        }
        if (!m_singleTapTimer)
        {
            m_singleTapTimer = DispatcherTimer{};
            m_singleTapTimer.Interval(std::chrono::milliseconds(220));
            m_singleTapTimer.Tick([this](IInspectable const&, IInspectable const&)
            {
                m_singleTapTimer.Stop();
                PlayPause_Click(nullptr, nullptr);
                ResetAutoHideTimer();
            });
        }
        m_singleTapTimer.Stop();
        m_singleTapTimer.Start();
        e.Handled(true);
    }

    void MainWindow::VideoViewportGrid_DoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const& e)
    {
        if (m_singleTapTimer)
        {
            m_singleTapTimer.Stop();
        }
        if (m_settingsStore.Data().DoubleClickFullscreen)
        {
            ToggleFullscreen_Click(nullptr, nullptr);
            e.Handled(true);
        }
    }

    void MainWindow::VideoViewportGrid_PointerWheelChanged(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        auto props = e.GetCurrentPoint(VideoViewportGrid()).Properties();
        int32_t delta = props.MouseWheelDelta();
        if (delta == 0) return;

        using winrt::Windows::System::VirtualKey;
        const bool ctrl = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Control) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        const int32_t action = ctrl ? m_settingsStore.Data().CtrlWheelAction : m_settingsStore.Data().WheelAction;
        if (action == 1)
        {
            const double seekStep = static_cast<double>(m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5);
            SeekByDelta(delta > 0 ? seekStep : -seekStep);
        }
        else if (action == 2 && ctrl)
        {
            const double speedStep = (m_settingsStore.Data().SpeedStep >= 0.05) ? m_settingsStore.Data().SpeedStep : 0.25;
            SetPlaybackRate(m_playbackRate + (delta > 0 ? speedStep : -speedStep));
        }
        else if (action == 2 && !ctrl)
        {
            if (delta > 0) ZoomIn_Click(nullptr, nullptr);
            else ZoomOut_Click(nullptr, nullptr);
        }
        else
        {
            const double volStep = static_cast<double>(m_settingsStore.Data().VolumeStep > 0 ? m_settingsStore.Data().VolumeStep : 5);
            AdjustVolume(delta > 0 ? volStep : -volStep);
        }
        e.Handled(true);
    }

    void MainWindow::VideoViewportGrid_SizeChanged(IInspectable const&, SizeChangedEventArgs const& e)
    {
        if (m_backend)
        {
            uint32_t w = static_cast<uint32_t>(e.NewSize().Width);
            uint32_t h = static_cast<uint32_t>(e.NewSize().Height);
            float scale = 1.0f;
            if (auto xamlRoot = VideoSwapChainPanel().XamlRoot())
            {
                scale = static_cast<float>(xamlRoot.RasterizationScale());
            }
            m_backend->Resize(static_cast<uint32_t>(w * scale), static_cast<uint32_t>(h * scale), scale);
        }
    }

    void MainWindow::OpenFile_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto windowNative{ try_as<::IWindowNative>() };
        if (!windowNative)
        {
            return;
        }
        HWND hwnd{ nullptr };
        if (FAILED(windowNative->get_WindowHandle(&hwnd)) || !hwnd)
        {
            return;
        }

        FileOpenPicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(hwnd);
        }
        picker.ViewMode(PickerViewMode::List);
        picker.SuggestedStartLocation(PickerLocationId::VideosLibrary);
        picker.FileTypeFilter().Append(L".mkv");
        picker.FileTypeFilter().Append(L".mp4");
        picker.FileTypeFilter().Append(L".avi");
        picker.FileTypeFilter().Append(L".webm");
        picker.FileTypeFilter().Append(L".mov");
        picker.FileTypeFilter().Append(L".mp3");
        picker.FileTypeFilter().Append(L".flac");
        picker.FileTypeFilter().Append(L"*");

        auto op = picker.PickMultipleFilesAsync();
        auto weak = get_weak();
        op.Completed([weak, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                auto files = asyncOp.GetResults();
                std::vector<std::wstring> paths;
                for (auto const& file : files)
                {
                    paths.emplace_back(file.Path().c_str());
                }
                if (!paths.empty())
                {
                    dispatcher.TryEnqueue([weak, paths = std::move(paths)]()
                    {
                        if (auto strong = weak.get())
                        {
                            std::filesystem::path p(paths[0]);
                            strong->m_settingsStore.Data().LastOpenDirectory = p.parent_path().wstring();
                            // First pick plays; the rest join the playlist in pick order.
                            strong->OpenMediaUri(paths[0], true);
                            for (size_t i = 1; i < paths.size(); ++i)
                            {
                                strong->AddToPlaylist(paths[i]);
                            }
                        }
                    });
                }
            }
        });
    }

    void MainWindow::OpenUrl_Click(IInspectable const&, RoutedEventArgs const&)
    {
        using ::MpcWin11::Core::L10n;
        StackPanel panel;
        panel.Spacing(12);
        panel.MinWidth(360);

        TextBlock heading;
        heading.Text(hstring{ L10n("url_heading") });
        panel.Children().Append(heading);

        TextBox urlBox;
        urlBox.Header(box_value(hstring{ L10n("url_header") }));
        urlBox.PlaceholderText(L"https://...");
        urlBox.Text(hstring{ m_currentMediaPath });
        panel.Children().Append(urlBox);

        TextBlock errorText;
        errorText.Visibility(Visibility::Collapsed);
        Automation::AutomationProperties::SetLiveSetting(errorText, Automation::Peers::AutomationLiveSetting::Polite);
        panel.Children().Append(errorText);

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ L10n("main_open_file_url_title") }));
        dialog.Content(panel);
        dialog.PrimaryButtonText(hstring{ L10n("main_open_button") });
        dialog.CloseButtonText(hstring{ L10n("cancel") });
        dialog.DefaultButton(ContentDialogButton::Primary);

        dialog.PrimaryButtonClick([this, urlBox, errorText](ContentDialog const&, ContentDialogButtonClickEventArgs const& args)
        {
            std::wstring raw{ urlBox.Text().c_str() };
            const size_t begin = raw.find_first_not_of(L" \t\r\n");
            if (begin == std::wstring::npos)
            {
                args.Cancel(true);
                errorText.Text(hstring{ L10n("url_empty_error") });
                errorText.Visibility(Visibility::Visible);
                urlBox.Focus(FocusState::Programmatic);
                urlBox.SelectAll();
                return;
            }
            const size_t end = raw.find_last_not_of(L" \t\r\n");
            std::wstring url = raw.substr(begin, end - begin + 1);
            OpenMediaUri(url, true);
        });

        auto dispatcher = DispatcherQueue();
        dialog.Opened([dispatcher, urlBox](IInspectable const&, ContentDialogOpenedEventArgs const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([urlBox]()
                {
                    urlBox.Focus(FocusState::Programmatic);
                    urlBox.SelectAll();
                });
            }
        });
        dialog.ShowAsync();
        if (dispatcher)
        {
            dispatcher.TryEnqueue([urlBox]()
            {
                urlBox.Focus(FocusState::Programmatic);
                urlBox.SelectAll();
            });
        }
    }

    void MainWindow::OpenFolder_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto windowNative{ try_as<::IWindowNative>() };
        if (!windowNative)
        {
            return;
        }
        HWND hwnd{ nullptr };
        if (FAILED(windowNative->get_WindowHandle(&hwnd)) || !hwnd)
        {
            return;
        }

        FolderPicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(hwnd);
        }
        picker.SuggestedStartLocation(PickerLocationId::VideosLibrary);
        picker.FileTypeFilter().Append(L"*");

        auto op = picker.PickSingleFolderAsync();
        auto weak = get_weak();
        op.Completed([weak, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                if (auto folder = asyncOp.GetResults())
                {
                    std::wstring folderPath{ folder.Path().c_str() };
                    dispatcher.TryEnqueue([weak, folderPath]()
                    {
                        auto strong = weak.get();
                        if (!strong) return;
                        strong->m_settingsStore.Data().LastOpenDirectory = folderPath;
                        auto files = MainWindow::CollectMediaFilesInFolder(folderPath);
                        if (files.empty())
                        {
                            strong->ShowEphemeralInfoBar(InfoBarSeverity::Informational,
                                hstring{ ::MpcWin11::Core::L10n("no_media_found") }, L"");
                            return;
                        }
                        const size_t firstIndex = strong->m_playlistManager.Count();
                        for (auto const& file : files)
                        {
                            strong->AddToPlaylist(file);
                        }
                        if (auto* first = strong->m_playlistManager.SelectAt(firstIndex))
                        {
                            strong->PlayPlaylistItem(first);
                        }
                        if (!strong->ContentSplitView().IsPaneOpen())
                        {
                            strong->TogglePlaylist_Click(nullptr, nullptr);
                        }
                    });
                }
            }
        });
    }

    void MainWindow::CloseMedia_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty())
        {
            m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
            m_settingsStore.SavePositions();
        }
        m_currentMediaPath.clear();
        m_pendingSuccessTitle = false;
        m_pendingTitlePath.clear();
        m_hasSuccessfulTitle = false;
        m_consecutiveErrorCount = 0;
        m_lastCountedErrorPath.clear();
        m_recentRecordedPath.clear();
        m_lastPositionSeconds = 0.0;
        m_durationSeconds = 0.0;
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Pause();
            m_mediaPlayer.Source(nullptr);
        }
        else if (m_backend)
        {
            m_backend->Stop();
        }
        AppTitleBar().Title(L"MPC-HC");
        UpdatePositionUi(0.0, 0.0);
        UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
    }

    void MainWindow::SaveImage_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_useNativeMediaPlayer || !m_backend)
        {
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_snapshot_title") }, hstring{ ::MpcWin11::Core::L10n("main_snapshot_hint") });
            return;
        }
        std::wstring outDir = m_settingsStore.Data().ScreenshotDirectory;
        if (outDir.empty())
        {
            PWSTR picsPath = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &picsPath)) && picsPath)
            {
                outDir = picsPath;
                CoTaskMemFree(picsPath);
            }
            else
            {
                outDir = m_settingsStore.GetDataDirectory();
            }
        }
        std::wstring ext = m_settingsStore.Data().ScreenshotFormat.empty() ? L"png" : m_settingsStore.Data().ScreenshotFormat;
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t fname[96] = {};
        swprintf_s(fname, L"\\MPC-HC_%04u%02u%02u_%02u%02u%02u.%ls",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, ext.c_str());
        std::wstring fullPath = outDir + fname;
        if (m_backend->TakeScreenshot(fullPath))
        {
            ShowInfoBar(InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("main_screenshot_saved") }, hstring{ fullPath });
        }
        else
        {
            ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("main_screenshot_failed") }, hstring{ ::MpcWin11::Core::L10n("main_screenshot_no_frame") });
        }
    }

    void MainWindow::GoToTime_Click(IInspectable const&, RoutedEventArgs const&)
    {
        using ::MpcWin11::Core::L10n;
        StackPanel panel;
        panel.Spacing(12);
        panel.MinWidth(340);

        TextBlock heading;
        heading.Text(hstring{ L10n("goto_heading") });
        panel.Children().Append(heading);

        TextBox timeBox;
        timeBox.Header(box_value(hstring{ L10n("goto_header") }));
        timeBox.PlaceholderText(hstring{ L10n("main_goto_placeholder") });
        timeBox.Text(hstring{ FormatTime(m_lastPositionSeconds, m_durationSeconds >= 3600.0) });
        panel.Children().Append(timeBox);

        TextBlock errorText;
        errorText.Visibility(Visibility::Collapsed);
        Automation::AutomationProperties::SetLiveSetting(errorText, Automation::Peers::AutomationLiveSetting::Polite);
        panel.Children().Append(errorText);

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ L10n("main_goto_title") }));
        dialog.Content(panel);
        dialog.PrimaryButtonText(hstring{ L10n("main_go_button") });
        dialog.CloseButtonText(hstring{ L10n("cancel") });
        dialog.DefaultButton(ContentDialogButton::Primary);

        auto weak = get_weak();
        dialog.PrimaryButtonClick([weak, timeBox, errorText](ContentDialog const&, ContentDialogButtonClickEventArgs const& args)
        {
            auto strong = weak.get();
            if (!strong) return;
            std::wstring raw{ timeBox.Text().c_str() };
            double target = -1.0;
            int h = 0, m = 0;
            double s = 0.0;
            if (swscanf_s(raw.c_str(), L"%d:%d:%lf", &h, &m, &s) == 3)
            {
                target = h * 3600.0 + m * 60.0 + s;
            }
            else if (swscanf_s(raw.c_str(), L"%d:%lf", &m, &s) == 2)
            {
                target = m * 60.0 + s;
            }
            else if (swscanf_s(raw.c_str(), L"%lf", &s) == 1)
            {
                target = s;
            }
            if (target < 0.0)
            {
                args.Cancel(true);
                errorText.Text(hstring{ L10n("goto_invalid_error") });
                errorText.Visibility(Visibility::Visible);
                timeBox.Focus(FocusState::Programmatic);
                timeBox.SelectAll();
                return;
            }
            if (strong->m_durationSeconds > 0.0 && target > strong->m_durationSeconds)
            {
                target = strong->m_durationSeconds;
            }
            if (strong->m_useNativeMediaPlayer && strong->m_mediaPlayer)
            {
                strong->m_mediaPlayer.PlaybackSession().Position(
                    winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(target * 10000000.0) });
                strong->UpdatePositionUi(target, strong->m_durationSeconds);
            }
            else if (strong->m_backend)
            {
                strong->m_backend->Seek(target, true);
            }
        });
        auto dispatcher = DispatcherQueue();
        dialog.Opened([dispatcher, timeBox](IInspectable const&, ContentDialogOpenedEventArgs const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([timeBox]()
                {
                    timeBox.Focus(FocusState::Programmatic);
                    timeBox.SelectAll();
                });
            }
        });
        dialog.ShowAsync();
        if (dispatcher)
        {
            dispatcher.TryEnqueue([timeBox]()
            {
                timeBox.Focus(FocusState::Programmatic);
                timeBox.SelectAll();
            });
        }
    }

    void MainWindow::SyncAspectRotateUi()
    {
        AspectAutoItem().IsChecked(m_aspectRatio.empty());
        Aspect16x9Item().IsChecked(m_aspectRatio == L"16:9");
        Aspect4x3Item().IsChecked(m_aspectRatio == L"4:3");
        Aspect21x9Item().IsChecked(m_aspectRatio == L"21:9");
        Aspect1x1Item().IsChecked(m_aspectRatio == L"1:1");
        Rotate0Item().IsChecked(m_videoRotate == 0);
        Rotate90Item().IsChecked(m_videoRotate == 90);
        Rotate180Item().IsChecked(m_videoRotate == 180);
        Rotate270Item().IsChecked(m_videoRotate == 270);
    }

    void MainWindow::AspectRatio_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                m_aspectRatio = std::wstring{ tag->c_str() };
                if (m_backend)
                {
                    m_backend->SetAspectRatio(m_aspectRatio);
                }
                SyncAspectRotateUi();
            }
        }
    }

    void MainWindow::RotateVideo_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                int deg = static_cast<int>(std::wcstol(tag->c_str(), nullptr, 10));
                m_videoRotate = deg;
                if (m_backend)
                {
                    m_backend->SetVideoRotate(deg);
                }
                SyncAspectRotateUi();
            }
        }
    }

    void MainWindow::ZoomIn_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_videoZoom = (m_videoZoom + 0.1 < 2.0) ? (m_videoZoom + 0.1) : 2.0;
        if (m_backend) m_backend->SetVideoZoom(m_videoZoom);
    }

    void MainWindow::ZoomOut_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_videoZoom = (m_videoZoom - 0.1 > -1.0) ? (m_videoZoom - 0.1) : -1.0;
        if (m_backend) m_backend->SetVideoZoom(m_videoZoom);
    }

    void MainWindow::ZoomReset_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_videoZoom = 0.0;
        if (m_backend) m_backend->SetVideoZoom(0.0);
    }

    void MainWindow::ColorEq_Click(IInspectable const&, RoutedEventArgs const&)
    {
        StackPanel panel;
        panel.Spacing(10);
        panel.MinWidth(340);

        auto makeSlider = [&](std::wstring const& header, int32_t initialVal) -> Slider
        {
            Slider s;
            s.Header(box_value(hstring{ header }));
            s.Minimum(-100);
            s.Maximum(100);
            s.Value(static_cast<double>(initialVal));
            s.StepFrequency(1);
            panel.Children().Append(s);
            return s;
        };

        Slider bri = makeSlider(::MpcWin11::Core::L10n("main_brightness"), m_colorBrightness);
        Slider con = makeSlider(::MpcWin11::Core::L10n("main_contrast"), m_colorContrast);
        Slider sat = makeSlider(::MpcWin11::Core::L10n("main_saturation"), m_colorSaturation);
        Slider gam = makeSlider(::MpcWin11::Core::L10n("main_gamma"), m_colorGamma);

        auto weak = get_weak();
        auto applyColor = [weak, bri, con, sat, gam](IInspectable const&, RangeBaseValueChangedEventArgs const&)
        {
            if (auto strong = weak.get())
            {
                strong->m_colorBrightness = static_cast<int32_t>(bri.Value());
                strong->m_colorContrast = static_cast<int32_t>(con.Value());
                strong->m_colorSaturation = static_cast<int32_t>(sat.Value());
                strong->m_colorGamma = static_cast<int32_t>(gam.Value());
                strong->m_settingsStore.Data().ColorBrightness = strong->m_colorBrightness;
                strong->m_settingsStore.Data().ColorContrast = strong->m_colorContrast;
                strong->m_settingsStore.Data().ColorSaturation = strong->m_colorSaturation;
                strong->m_settingsStore.Data().ColorGamma = strong->m_colorGamma;
                if (strong->m_backend)
                {
                    strong->m_backend->SetVideoColor(
                        strong->m_colorBrightness,
                        strong->m_colorContrast,
                        strong->m_colorSaturation,
                        strong->m_colorGamma);
                }
            }
        };
        bri.ValueChanged(applyColor);
        con.ValueChanged(applyColor);
        sat.ValueChanged(applyColor);
        gam.ValueChanged(applyColor);

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("main_color_eq_title") }));
        dialog.Content(panel);
        dialog.PrimaryButtonText(hstring{ ::MpcWin11::Core::L10n("main_reset_title") });
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("close") });
        dialog.PrimaryButtonClick([weak, bri, con, sat, gam](ContentDialog const&, ContentDialogButtonClickEventArgs const& args)
        {
            args.Cancel(true);
            bri.Value(0);
            con.Value(0);
            sat.Value(0);
            gam.Value(0);
        });
        dialog.ShowAsync();
        if (auto dispatcher = DispatcherQueue())
        {
            dispatcher.TryEnqueue([bri]()
            {
                bri.Focus(FocusState::Programmatic);
            });
        }
    }

    void MainWindow::AbLoopSetA_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_abLoopA = m_lastPositionSeconds;
        if (m_backend) m_backend->SetAbLoop(m_abLoopA, m_abLoopB);
        {
            std::wstring abMsg = ::MpcWin11::Core::L10n("main_ab_point_a");
            const size_t abPos = abMsg.find(L"{0}");
            if (abPos != std::wstring::npos) abMsg.replace(abPos, 3, FormatTime(m_abLoopA));
            ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_ab_loop_title") }, hstring{ abMsg });
        }
    }

    void MainWindow::AbLoopSetB_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_abLoopB = m_lastPositionSeconds;
        if (m_backend) m_backend->SetAbLoop(m_abLoopA, m_abLoopB);
        {
            std::wstring abMsg = ::MpcWin11::Core::L10n("main_ab_loop_active");
            const size_t abPosB = abMsg.find(L"{1}");
            if (abPosB != std::wstring::npos) abMsg.replace(abPosB, 3, FormatTime(m_abLoopB));
            const size_t abPosA = abMsg.find(L"{0}");
            if (abPosA != std::wstring::npos) abMsg.replace(abPosA, 3, FormatTime(m_abLoopA >= 0 ? m_abLoopA : 0.0));
            ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_ab_loop_title") }, hstring{ abMsg });
        }
    }

    void MainWindow::AbLoopClear_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_abLoopA = -1.0;
        m_abLoopB = -1.0;
        if (m_backend) m_backend->ClearAbLoop();
        ShowEphemeralInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("main_ab_loop_title") }, hstring{ ::MpcWin11::Core::L10n("main_ab_loop_cleared") });
    }

    void MainWindow::SyncDisplayStatsUi()
    {
        StatsOffMenuItem().IsChecked(m_statsMode == 0);
        StatsFullMenuItem().IsChecked(m_statsMode == 1);
        StatsCompactMenuItem().IsChecked(m_statsMode == 2);
        OverflowStatsOffItem().IsChecked(m_statsMode == 0);
        OverflowStatsFullItem().IsChecked(m_statsMode == 1);
        OverflowStatsCompactItem().IsChecked(m_statsMode == 2);
    }

    void MainWindow::SetDisplayStatsMode(int32_t mode)
    {
        m_statsMode = std::clamp(mode, 0, 2);
        SyncDisplayStatsUi();
        if (m_statsMode == 0)
        {
            StatsOverlayCard().Visibility(Visibility::Collapsed);
            if (m_statsTimer) m_statsTimer.Stop();
            return;
        }

        std::wstring text = m_backend
            ? m_backend->GetDisplayStatsOverlay(m_statsMode == 2)
            : ::MpcWin11::Core::L10n("main_display_stats_mf");
        StatsOverlayText().Text(hstring{ text });
        StatsOverlayCard().Visibility(Visibility::Visible);

        if (!m_statsTimer)
        {
            m_statsTimer = DispatcherTimer{};
            m_statsTimer.Interval(std::chrono::milliseconds(500));
            auto weak = get_weak();
            m_statsTimer.Tick([weak](IInspectable const&, IInspectable const&)
            {
                if (auto strong = weak.get())
                {
                    if (strong->m_statsMode != 0)
                    {
                        std::wstring t = strong->m_backend
                            ? strong->m_backend->GetDisplayStatsOverlay(strong->m_statsMode == 2)
                            : ::MpcWin11::Core::L10n("main_display_stats_mf");
                        strong->StatsOverlayText().Text(hstring{ t });
                    }
                }
            });
        }
        m_statsTimer.Start();
    }

    void MainWindow::ToggleDisplayStats_Click(IInspectable const&, RoutedEventArgs const&)
    {
        SetDisplayStatsMode((m_statsMode + 1) % 3);
    }

    void MainWindow::DisplayStatsMode_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                SetDisplayStatsMode(static_cast<int32_t>(std::wcstol(tag->c_str(), nullptr, 10)));
            }
        }
    }

    void MainWindow::ToggleVsr_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool next = !m_settingsStore.Data().EnableNvidiaVsr;
        m_settingsStore.Data().EnableNvidiaVsr = next;
        VsrToggleItem().IsChecked(next);
        m_settingsStore.Save();
        if (m_backend)
        {
            m_backend->SetNvidiaVsrEnabled(next);
        }
        ShowEphemeralInfoBar(
            next ? InfoBarSeverity::Success : InfoBarSeverity::Informational,
            hstring{ ::MpcWin11::Core::L10n("main_vsr_title") },
            hstring{ ::MpcWin11::Core::L10n(next ? "main_vsr_enabled" : "main_vsr_disabled") });
    }

    void MainWindow::ApplyLocalization()
    {
        using ::MpcWin11::Core::L10n;
        PlaylistHeaderText().Text(hstring{ L10n("playlist") });
        DockVideoTrackSubMenu().Text(hstring{ L10n("video_track") });
        DockAudioTrackSubMenu().Text(hstring{ L10n("audio_track") });
        DockSubtitleTrackSubMenu().Text(hstring{ L10n("subtitles") });
        DockChaptersSubMenu().Text(hstring{ L10n("chapters") });
        DockAudioDeviceSubMenu().Text(hstring{ L10n("audio_device") });
        DockLoadSubItem().Text(hstring{ L10n("load_sub") });
        DockAiSubtitlesItem().Text(hstring{ L10n("ai_subtitles") });
        MenuAiSubtitlesItem().Text(hstring{ L10n("ai_subtitles") });
        ToolTipService::SetToolTip(TracksButton(), box_value(hstring{ L10n("tracks_subs") }));
        ToolTipService::SetToolTip(PlayPauseButton(), box_value(hstring{ L10n("play_pause") + L" (Space)" }));
        ToolTipService::SetToolTip(PrevButton(), box_value(hstring{ L10n("previous") + L" (Page Up)" }));
        ToolTipService::SetToolTip(NextButton(), box_value(hstring{ L10n("next") + L" (Page Down)" }));
        ToolTipService::SetToolTip(MuteToggle(), box_value(hstring{ L10n("mute") + L" (M)" }));
        ToolTipService::SetToolTip(PlaylistToggle(), box_value(hstring{ L10n("playlist") + L" (Ctrl+7)" }));
        ToolTipService::SetToolTip(FullscreenToggle(), box_value(hstring{ L10n("fullscreen") + L" (F / Alt+Enter)" }));
        ToolTipService::SetToolTip(OverflowButton(), box_value(hstring{ L10n("more_options") }));
        ToolTipService::SetToolTip(SpeedButton(), box_value(hstring{ L10n("playback_speed") + L" (Ctrl+Up / Ctrl+Down)" }));

        // UIA names: transport dock
        Automation::AutomationProperties::SetName(PrevButton(), hstring{ L10n("previous") });
        Automation::AutomationProperties::SetName(PlayPauseButton(), hstring{ L10n(m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing ? "pause_label" : "play_label") });
        Automation::AutomationProperties::SetName(NextButton(), hstring{ L10n("next") });
        Automation::AutomationProperties::SetName(TracksButton(), hstring{ L10n("tracks_subs") });
        {
            wchar_t rateLabel[32] = {};
            std::swprintf(rateLabel, 32, L"%.2gx", m_playbackRate);
            Automation::AutomationProperties::SetName(SpeedButton(), hstring{ L10n("playback_speed") + L" " + rateLabel });
        }
        Automation::AutomationProperties::SetName(MuteToggle(), hstring{ L10n("mute") });
        Automation::AutomationProperties::SetName(PlaylistToggle(), hstring{ L10n("playlist") });
        Automation::AutomationProperties::SetName(FullscreenToggle(), hstring{ L10n("fullscreen") });
        Automation::AutomationProperties::SetName(OverflowButton(), hstring{ L10n("more_options") });
        SyncRepeatUi();

        // UIA names: playlist header buttons
        Automation::AutomationProperties::SetName(PlaylistAddButton(), hstring{ L10n("add_file") });
        ToolTipService::SetToolTip(PlaylistAddButton(), box_value(hstring{ L10n("add_file") }));
        Automation::AutomationProperties::SetName(PlaylistAddFolderButton(), hstring{ L10n("add_folder") });
        ToolTipService::SetToolTip(PlaylistAddFolderButton(), box_value(hstring{ L10n("add_folder") }));
        Automation::AutomationProperties::SetName(PlaylistRemoveButton(), hstring{ L10n("remove_selected") });
        ToolTipService::SetToolTip(PlaylistRemoveButton(), box_value(hstring{ L10n("remove_selected") }));
        Automation::AutomationProperties::SetName(PlaylistShuffleButton(), hstring{ L10n("shuffle") });
        ToolTipService::SetToolTip(PlaylistShuffleButton(), box_value(hstring{ L10n("shuffle") }));

        // UIA names/help: sliders, viewport, playlist, buffering, live region
        Automation::AutomationProperties::SetName(SeekSlider(), hstring{ L10n("seek_position") });
        Automation::AutomationProperties::SetHelpText(SeekSlider(), hstring{ L10n("seek_help") });
        if (auto volumeSlider = VolumeSlider())
        {
            Automation::AutomationProperties::SetName(volumeSlider, hstring{ L10n("volume") });
            Automation::AutomationProperties::SetHelpText(volumeSlider, hstring{ L10n("volume_help") });
        }
        Automation::AutomationProperties::SetName(VideoViewportGrid(), hstring{ L10n("video_viewport") });
        Automation::AutomationProperties::SetName(NativeMediaPlayerElement(), hstring{ L10n("video_player") });
        Automation::AutomationProperties::SetName(VideoSwapChainPanel(), hstring{ L10n("video_surface") });
        Automation::AutomationProperties::SetName(PlaylistListView(), hstring{ L10n("playlist") });
        Automation::AutomationProperties::SetName(BufferingProgressBar(), hstring{ L10n("buffering") });
        Automation::AutomationProperties::SetName(PlaybackStateLiveText(), hstring{ L10n("playback_state_name") });

        // Empty state card (4.1) + File > Open Recent (4.5) + mini player (4.10)
        EmptyStateTitleText().Text(hstring{ L10n("empty_title") });
        EmptyStateHintText().Text(hstring{ L10n("empty_hint") });
        EmptyOpenFileButton().Content(box_value(hstring{ L10n("empty_open_file") }));
        EmptyOpenFolderButton().Content(box_value(hstring{ L10n("empty_open_folder") }));
        EmptyOpenUrlButton().Content(box_value(hstring{ L10n("empty_open_url") }));
        Automation::AutomationProperties::SetName(EmptyOpenFileButton(), hstring{ L10n("empty_open_file") });
        Automation::AutomationProperties::SetName(EmptyOpenFolderButton(), hstring{ L10n("empty_open_folder") });
        Automation::AutomationProperties::SetName(EmptyOpenUrlButton(), hstring{ L10n("empty_open_url") });
        OpenRecentSubItem().Text(hstring{ L10n("open_recent") });
        MiniPlayerItem().Text(hstring{ L10n("mini_player") });
        Automation::AutomationProperties::SetName(VolumeButton(), hstring{ L10n("volume") });
        ToolTipService::SetToolTip(VolumeButton(), box_value(hstring{ L10n("volume") }));

        // Display-stats radio labels (menu bar + overflow)
        StatsOffMenuItem().Text(hstring{ L10n("stats_off") });
        StatsFullMenuItem().Text(hstring{ L10n("stats_full") });
        StatsCompactMenuItem().Text(hstring{ L10n("stats_compact") });
        OverflowStatsOffItem().Text(hstring{ L10n("stats_off") });
        OverflowStatsFullItem().Text(hstring{ L10n("stats_full") });
        OverflowStatsCompactItem().Text(hstring{ L10n("stats_compact") });

        // Wave 5a: video context flyout + playlist context flyout
        CtxPlayPauseItem().Text(hstring{ L10n("play_pause") });
        CtxStopItem().Text(hstring{ L10n("stop") });
        CtxOpenFileItem().Text(hstring{ L10n("open_file") });
        CtxOpenUrlItem().Text(hstring{ L10n("open_url") });
        CtxMenuBarItem().Text(hstring{ L10n("menu_bar") });
        CtxFullscreenItem().Text(hstring{ L10n("fullscreen") });
        CtxPlaylistItem().Text(hstring{ L10n("playlist") });
        CtxMediaInfoItem().Text(hstring{ L10n("media_info") });
        CtxOptionsItem().Text(hstring{ L10n("main_options_dots") });
        PlaylistPlayCtxItem().Text(hstring{ L10n("play_label") });
        PlaylistRemoveCtxItem().Text(hstring{ L10n("main_remove") });
        PlaylistClearCtxItem().Text(hstring{ L10n("main_clear_playlist") });

        // Wave 5a: File menu
        FileMenuBarItem().Title(hstring{ L10n("main_menu_file") });
        FileQuickOpenItem().Text(hstring{ L10n("main_quick_open_file") });
        FileOpenUrlItem().Text(hstring{ L10n("main_open_file_url_dots") });
        FileOpenDirectoryItem().Text(hstring{ L10n("main_open_directory") });
        FileCloseItem().Text(hstring{ L10n("close") });
        FileSaveImageItem().Text(hstring{ L10n("main_save_image_dots") });
        FileMediaInfoItem().Text(hstring{ L10n("media_info") });
        FileExitItem().Text(hstring{ L10n("main_exit") });

        // Wave 5a: View menu
        ViewMenuBarItem().Title(hstring{ L10n("main_menu_view") });
        ToggleCaptionMenuItem().Text(hstring{ L10n("main_caption_menu") });
        ToggleSeekBarItem().Text(hstring{ L10n("main_seek_bar") });
        ToggleControlsItem().Text(hstring{ L10n("main_controls") });
        TogglePlaylistItem().Text(hstring{ L10n("playlist") });
        ToggleFullscreenItem().Text(hstring{ L10n("fullscreen") });
        ToggleOnTopItem().Text(hstring{ L10n("main_always_on_top") });
        DisplayStatsSubItem().Text(hstring{ L10n("display_stats") });
        ViewOptionsItem().Text(hstring{ L10n("main_options_dots") });

        // Wave 5a: Play menu (rate labels are numeric formats, only "(Normal)" is localized)
        PlayMenuBarItem().Title(hstring{ L10n("main_menu_play") });
        PlayMenuPlayPauseItem().Text(hstring{ L10n("play_pause") });
        PlayMenuStopItem().Text(hstring{ L10n("stop") });
        PlayMenuPreviousItem().Text(hstring{ L10n("previous") });
        PlayMenuNextItem().Text(hstring{ L10n("next") });
        PlaybackRateSubItem().Text(hstring{ L10n("main_playback_rate") });
        PlaybackRate10Item().Text(hstring{ L10n("main_rate_normal") });
        RepeatSubItem().Text(hstring{ L10n("repeat") });
        RepeatOffItem().Text(hstring{ L10n("stats_off") });
        RepeatOneItem().Text(hstring{ L10n("main_repeat_one_item") });
        RepeatAllItem().Text(hstring{ L10n("main_repeat_all_item") });
        MenuMuteItem().Text(hstring{ L10n("mute") });

        // Wave 5a: Navigate menu (track/chapter items are built from data in code)
        NavigateMenuBarItem().Title(hstring{ L10n("main_menu_navigate") });
        NavigateStepBackwardItem().Text(hstring{ L10n("main_step_backward") });
        NavigateStepForwardItem().Text(hstring{ L10n("main_step_forward") });
        VideoTrackSubMenu().Text(hstring{ L10n("video_track") });
        AudioTrackSubMenu().Text(hstring{ L10n("audio_track") });
        SubtitleTrackSubMenu().Text(hstring{ L10n("main_subtitle_track") });
        ChaptersSubMenu().Text(hstring{ L10n("chapters") });
        NavigateLoadSubItem().Text(hstring{ L10n("main_load_subtitle_file") });
        NavigateGoToItem().Text(hstring{ L10n("main_goto_dots") });

        // Wave 5a: Help menu
        HelpMenuBarItem().Title(hstring{ L10n("main_menu_help") });
        HelpAboutItem().Text(hstring{ L10n("main_about_menu") });

        // Wave 5a: static "(No ...)" placeholders (replaced by code-built items at runtime)
        MenuNoTracksVideoItem().Text(hstring{ L10n("main_no_tracks") });
        MenuNoTracksAudioItem().Text(hstring{ L10n("main_no_tracks") });
        MenuNoSubtitlesItem().Text(hstring{ L10n("main_no_subtitles") });
        MenuNoChaptersItem().Text(hstring{ L10n("main_no_chapters") });
        DockNoVideoTracksItem().Text(hstring{ L10n("main_no_video_tracks") });
        DockNoAudioTracksItem().Text(hstring{ L10n("main_no_audio_tracks") });
        DockNoSubtitlesItem().Text(hstring{ L10n("main_no_subtitles") });
        DockNoChaptersItem().Text(hstring{ L10n("main_no_chapters") });
        DockDefaultDeviceItem().Text(hstring{ L10n("main_default_only") });

        // Wave 5a: overflow flyout
        OverflowOpenFileItem().Text(hstring{ L10n("open_file") });
        OverflowOpenUrlItem().Text(hstring{ L10n("open_url") });
        OverflowGoToItem().Text(hstring{ L10n("main_goto_timestamp_ctrlg") });
        OverflowSaveScreenshotItem().Text(hstring{ L10n("main_save_screenshot_alt") });
        OverflowVideoFrameSubItem().Text(hstring{ L10n("video_frame") });
        AspectRatioSubItem().Text(hstring{ L10n("main_aspect_ratio") });
        AspectAutoItem().Text(hstring{ L10n("main_aspect_auto") });
        VideoRotateSubItem().Text(hstring{ L10n("main_rotate") });
        {
            auto degText = [](std::wstring fmt, const wchar_t* num) {
                const size_t p = fmt.find(L"{0}");
                if (p != std::wstring::npos) fmt.replace(p, 3, num);
                return fmt;
            };
            Rotate0Item().Text(hstring{ degText(L10n("main_deg_template"), L"0") });
            Rotate90Item().Text(hstring{ degText(L10n("main_deg_template"), L"90") });
            Rotate180Item().Text(hstring{ degText(L10n("main_deg_template"), L"180") });
            Rotate270Item().Text(hstring{ degText(L10n("main_deg_template"), L"270") });
        }
        OverflowZoomInItem().Text(hstring{ L10n("main_zoom_in") });
        OverflowZoomOutItem().Text(hstring{ L10n("main_zoom_out") });
        OverflowZoomResetItem().Text(hstring{ L10n("main_zoom_reset") });
        OverflowColorEqItem().Text(hstring{ L10n("main_color_eq_menu") });
        OverflowAbRepeatSubItem().Text(hstring{ L10n("ab_repeat") });
        OverflowSetPointAItem().Text(hstring{ L10n("main_set_point_a") });
        OverflowSetPointBItem().Text(hstring{ L10n("main_set_point_b") });
        OverflowClearAbLoopItem().Text(hstring{ L10n("main_clear_ab_loop") });
        OverflowStopItem().Text(hstring{ L10n("stop") });
        OverflowDisplayStatsSubItem().Text(hstring{ L10n("display_stats") });
        VsrToggleItem().Text(hstring{ L10n("main_vsr_toggle") });
        OverflowMenuBarItem().Text(hstring{ L10n("menu_bar") });
        OverflowMediaInfoItem().Text(hstring{ L10n("media_info") });
        OverflowOptionsItem().Text(hstring{ L10n("main_options_dots") });
    }

    void MainWindow::AiPipeline_Click(IInspectable const&, RoutedEventArgs const&)
    {
        using ::MpcWin11::Core::L10n;
        if (m_currentMediaPath.empty() || m_currentMediaPath.find(L"://") != std::wstring::npos)
        {
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ L10n("ai_title") }, hstring{ L10n("ai_no_media") });
            return;
        }

        auto const& s = m_settingsStore.Data();
        StackPanel panel;
        panel.Spacing(10);
        panel.MinWidth(380);

        CheckBox cbAsr;
        cbAsr.Content(box_value(hstring{ L10n("main_ai_asr") }));
        cbAsr.IsChecked(true);
        panel.Children().Append(cbAsr);

        CheckBox cbTranslate;
        cbTranslate.Content(box_value(hstring{ L10n("main_ai_translate_opt") }));
        cbTranslate.IsChecked(s.AiTranslateSubtitles);
        panel.Children().Append(cbTranslate);

        CheckBox cbChapters;
        cbChapters.Content(box_value(hstring{ L10n("main_ai_chapters_opt") }));
        cbChapters.IsChecked(s.AiGenerateChapters);
        panel.Children().Append(cbChapters);

        CheckBox cbTranscript;
        cbTranscript.Content(box_value(hstring{ L10n("main_ai_transcript_opt") }));
        cbTranscript.IsChecked(s.AiExportTranscript);
        panel.Children().Append(cbTranscript);

        ComboBox langCombo;
        langCombo.Header(box_value(hstring{ L10n("main_ai_target_lang") }));
        langCombo.HorizontalAlignment(HorizontalAlignment::Stretch);
        std::wstring autoLangLabel = L10n("main_ai_auto_lang");
        if (const size_t autoPos = autoLangLabel.find(L"{0}"); autoPos != std::wstring::npos)
        {
            autoLangLabel.replace(autoPos, 3, ::MpcWin11::Core::Localization::CurrentLanguageCode());
        }
        const std::vector<std::pair<std::wstring, std::wstring>> langs = {
            { autoLangLabel, L"auto" },
            { L"Русский (ru)", L"ru" },
            { L"English (en)", L"en" },
            { L"Українська (uk)", L"uk" },
            { L"Deutsch (de)", L"de" },
            { L"Français (fr)", L"fr" },
            { L"Español (es)", L"es" },
            { L"中文 (zh)", L"zh" },
            { L"日本語 (ja)", L"ja" }
        };
        int32_t sel = 0;
        for (size_t i = 0; i < langs.size(); ++i)
        {
            ComboBoxItem item;
            item.Content(box_value(hstring{ langs[i].first }));
            item.Tag(box_value(hstring{ langs[i].second }));
            langCombo.Items().Append(item);
            if (langs[i].second == s.AiTargetLanguage) sel = static_cast<int32_t>(i);
        }
        langCombo.SelectedIndex(sel);
        panel.Children().Append(langCombo);

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ L10n("ai_title") }));
        dialog.Content(panel);
        dialog.PrimaryButtonText(hstring{ L10n("ai_start") });
        dialog.CloseButtonText(hstring{ L10n("cancel") });
        dialog.DefaultButton(ContentDialogButton::Primary);

        auto weak = get_weak();
        dialog.PrimaryButtonClick([weak, cbAsr, cbTranslate, cbChapters, cbTranscript, langCombo](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
        {
            auto strong = weak.get();
            if (!strong) return;
            std::wstring lang = ::MpcWin11::Core::Localization::CurrentLanguageCode();
            if (auto item = langCombo.SelectedItem().try_as<ComboBoxItem>())
            {
                if (auto tag = item.Tag().try_as<hstring>())
                {
                    std::wstring t{ tag->c_str() };
                    if (t != L"auto") lang = t;
                }
            }
            strong->RunAiPipelineAsync(
                cbAsr.IsChecked().Value(),
                cbTranslate.IsChecked().Value(),
                cbChapters.IsChecked().Value(),
                cbTranscript.IsChecked().Value(),
                lang);
        });
        dialog.ShowAsync();
        if (auto dispatcher = DispatcherQueue())
        {
            dispatcher.TryEnqueue([cbAsr]()
            {
                cbAsr.Focus(FocusState::Programmatic);
            });
        }
    }

    void MainWindow::RunAiPipelineAsync(bool doAsr, bool doTranslate, bool doChapters, bool doTranscript, std::wstring targetLang)
    {
        if (m_aiRunning.exchange(true))
        {
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("main_ai_already_running") }, hstring{ ::MpcWin11::Core::L10n("main_ai_already_running_msg") });
            return;
        }

        auto sanitizeArg = [](const std::wstring& s) -> std::wstring
        {
            std::wstring out;
            out.reserve(s.size());
            for (wchar_t c : s)
            {
                if (c != L'"' && c != L'\r' && c != L'\n') out.push_back(c);
            }
            return out;
        };

        std::wstring exeBuf(32768, L'\0');
        DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
        exeBuf.resize(exeLen);
        std::filesystem::path scriptPath = std::filesystem::path(exeBuf).parent_path() / L"scripts" / L"ai_pipeline.py";

        std::wstring dev = m_settingsStore.Data().AiComputeDevice;
        if (dev != L"cuda" && dev != L"vulkan" && dev != L"cpu") dev = L"cuda";

        std::wstring safeLang;
        for (wchar_t c : targetLang)
        {
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'-') safeLang.push_back(c);
        }
        if (safeLang.empty()) safeLang = L"en";

        std::wstring cmd = L"python -u \"" + sanitizeArg(scriptPath.wstring()) + L"\" --input \"" + sanitizeArg(m_currentMediaPath) + L"\"";
        cmd += L" --start-sec " + std::to_wstring(static_cast<int64_t>(m_lastPositionSeconds > 1.0 ? m_lastPositionSeconds : 0.0));
        if (doAsr) cmd += L" --asr";
        if (doTranslate) cmd += L" --translate";
        if (doChapters) cmd += L" --chapters";
        if (doTranscript) cmd += L" --transcript";
        cmd += L" --target-lang " + safeLang;
        cmd += L" --device " + dev;
        if (!m_settingsStore.Data().AiTranscriptDirectory.empty())
        {
            cmd += L" --transcript-dir \"" + sanitizeArg(m_settingsStore.Data().AiTranscriptDirectory) + L"\"";
        }

        ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("ai_running") }, hstring{ ::MpcWin11::Core::L10n("main_ai_starting") });

        auto weak = get_weak();
        auto dispatcher = DispatcherQueue();
        std::thread([weak, dispatcher, cmd]()
        {
            auto clearRunning = [&]()
            {
                if (auto strong = weak.get())
                {
                    strong->m_aiChildPid.store(0);
                    strong->m_aiRunning.store(false);
                }
            };

            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(sa);
            sa.bInheritHandle = TRUE;
            HANDLE hRead = nullptr, hWrite = nullptr;
            if (!CreatePipe(&hRead, &hWrite, &sa, 0))
            {
                clearRunning();
                return;
            }
            SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
            si.hStdOutput = hWrite;
            si.hStdError = hWrite;
            si.wShowWindow = SW_HIDE;

            PROCESS_INFORMATION pi{};
            std::wstring mutableCmd = cmd;
            BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
            CloseHandle(hWrite);

            if (!ok)
            {
                CloseHandle(hRead);
                clearRunning();
                if (dispatcher)
                {
                    dispatcher.TryEnqueue([weak]()
                    {
                        if (auto strong = weak.get())
                        {
                            strong->ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("main_ai_error_title") }, hstring{ ::MpcWin11::Core::L10n("main_ai_launch_failed") });
                        }
                    });
                }
                return;
            }

            if (auto strong = weak.get())
            {
                strong->m_aiChildPid.store(pi.dwProcessId);
            }

            std::string buffer;
            char chunk[1024];
            DWORD bytesRead = 0;
            std::vector<::MpcWin11::Playback::ChapterInfo> aiChapters;
            std::wstring lastSubtitle;
            std::wstring loadedLiveSub;
            std::wstring lastTranscript;
            std::wstring lastError;

            auto processLine = [&](std::string const& line)
            {
                auto toWide = [](std::string const& u8) -> std::wstring
                {
                    if (u8.empty()) return {};
                    int n = MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), static_cast<int>(u8.size()), nullptr, 0);
                    if (n <= 0) return {};
                    std::wstring w(static_cast<size_t>(n), L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, u8.c_str(), static_cast<int>(u8.size()), w.data(), n);
                    return w;
                };

                if (line.rfind("PROGRESS:", 0) == 0)
                {
                    auto sep = line.find('|', 9);
                    std::wstring msg = toWide(sep != std::string::npos ? line.substr(sep + 1) : line.substr(9));
                    if (dispatcher)
                    {
                        dispatcher.TryEnqueue([weak, msg]()
                        {
                            if (auto strong = weak.get())
                            {
                                strong->ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("ai_running") }, hstring{ msg });
                            }
                        });
                    }
                }
                else if (line.rfind("SUBTITLE_LIVE:", 0) == 0)
                {
                    std::wstring subPath = toWide(line.substr(14));
                    if (!subPath.empty())
                    {
                        lastSubtitle = subPath;
                        bool firstLoad = (loadedLiveSub != subPath);
                        loadedLiveSub = subPath;
                        if (dispatcher)
                        {
                            dispatcher.TryEnqueue([weak, subPath, firstLoad]()
                            {
                                auto strong = weak.get();
                                if (!strong || !strong->m_backend) return;
                                if (firstLoad) strong->m_backend->LoadExternalSubtitle(subPath);
                                else strong->m_backend->ReloadSubtitles();
                            });
                        }
                    }
                }
                else if (line.rfind("SUBTITLE:", 0) == 0)
                {
                    lastSubtitle = toWide(line.substr(9));
                }
                else if (line.rfind("TRANSCRIPT:", 0) == 0)
                {
                    lastTranscript = toWide(line.substr(11));
                }
                else if (line.rfind("CHAPTER:", 0) == 0)
                {
                    auto sep = line.find('|', 8);
                    if (sep != std::string::npos)
                    {
                        ::MpcWin11::Playback::ChapterInfo ch{};
                        ch.Index = static_cast<int32_t>(aiChapters.size());
                        try { ch.TimeSeconds = std::stod(line.substr(8, sep - 8)); } catch (...) {}
                        ch.Title = toWide(line.substr(sep + 1));
                        aiChapters.push_back(std::move(ch));
                    }
                }
                else if (line.rfind("ERROR:", 0) == 0)
                {
                    lastError = toWide(line.substr(6));
                }
            };

            while (ReadFile(hRead, chunk, sizeof(chunk) - 1, &bytesRead, nullptr) && bytesRead > 0)
            {
                chunk[bytesRead] = '\0';
                buffer += chunk;
                size_t nl = 0;
                while ((nl = buffer.find('\n')) != std::string::npos)
                {
                    std::string line = buffer.substr(0, nl);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    buffer.erase(0, nl + 1);
                    if (!line.empty()) processLine(line);
                }
            }
            if (!buffer.empty())
            {
                if (buffer.back() == '\r') buffer.pop_back();
                if (!buffer.empty()) processLine(buffer);
            }

            WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD exitCode = 1;
            GetExitCodeProcess(pi.hProcess, &exitCode);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            CloseHandle(hRead);
            clearRunning();

            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, exitCode, lastSubtitle, lastTranscript, lastError, aiChapters = std::move(aiChapters)]()
                {
                    auto strong = weak.get();
                    if (!strong) return;
                    if (exitCode == 0)
                    {
                        if (!lastSubtitle.empty())
                        {
                            if (strong->m_useNativeMediaPlayer) strong->AttachExternalSubtitleToNativePlayer(lastSubtitle);
                            else if (strong->m_backend) strong->m_backend->LoadExternalSubtitle(lastSubtitle);
                        }
                        if (!aiChapters.empty())
                        {
                            strong->UpdateChaptersUi(aiChapters);
                        }
                        std::wstring doneMsg;
                        if (lastSubtitle.empty())
                        {
                            doneMsg = ::MpcWin11::Core::L10n("main_ai_completed");
                        }
                        else
                        {
                            doneMsg = ::MpcWin11::Core::L10n("main_ai_loaded");
                            const size_t loadedPos = doneMsg.find(L"{0}");
                            if (loadedPos != std::wstring::npos) doneMsg.replace(loadedPos, 3, std::filesystem::path(lastSubtitle).filename().wstring());
                        }
                        if (!lastTranscript.empty()) doneMsg += ::MpcWin11::Core::L10n("main_ai_transcript_saved_suffix");
                        if (!aiChapters.empty())
                        {
                            std::wstring chaptersMsg = ::MpcWin11::Core::L10n("main_ai_chapters_suffix");
                            const size_t chaptersPos = chaptersMsg.find(L"{0}");
                            if (chaptersPos != std::wstring::npos) chaptersMsg.replace(chaptersPos, 3, std::to_wstring(aiChapters.size()));
                            doneMsg += chaptersMsg;
                        }
                        strong->ShowInfoBar(InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("ai_done") }, hstring{ doneMsg });
                    }
                    else
                    {
                        strong->ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("main_ai_failed_title") },
                            lastError.empty() ? hstring{ ::MpcWin11::Core::L10n("main_ai_failed_hint") } : hstring{ lastError });
                    }
                });
            }
        }).detach();
    }

    void MainWindow::MediaInfo_Click(IInspectable const&, RoutedEventArgs const&)
    {
        TextBox infoBox;
        infoBox.FontFamily(Media::FontFamily(L"Cascadia Mono, Consolas"));
        infoBox.IsReadOnly(true);
        infoBox.AcceptsReturn(true);
        infoBox.TextWrapping(TextWrapping::Wrap);
        infoBox.MinWidth(420);
        infoBox.MinHeight(200);
        ScrollViewer::SetVerticalScrollBarVisibility(infoBox, ScrollBarVisibility::Auto);

        std::wstring backendName = m_useNativeMediaPlayer
            ? ::MpcWin11::Core::L10n("main_backend_mf")
            : (m_backend ? m_backend->Name() : ::MpcWin11::Core::L10n("main_backend_none"));

        if (m_currentMediaPath.empty())
        {
            std::wstring noMediaText = ::MpcWin11::Core::L10n("main_no_media_loaded");
            if (const size_t noMediaPos = noMediaText.find(L"{0}"); noMediaPos != std::wstring::npos)
            {
                noMediaText.replace(noMediaPos, 3, backendName);
            }
            infoBox.Text(hstring{ noMediaText });
        }
        else
        {
            std::wstring sizeStr = L"N/A";
            try
            {
                if (std::filesystem::exists(m_currentMediaPath))
                {
                    auto bytes = std::filesystem::file_size(m_currentMediaPath);
                    wchar_t buf[64] = {};
                    std::swprintf(buf, 64, L"%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
                    sizeStr = buf;
                }
            }
            catch (...) {}

            std::wstring resStr = L"N/A";
            std::wstring mpvStats;
            if (m_useNativeMediaPlayer && m_mediaPlayer)
            {
                auto s = m_mediaPlayer.PlaybackSession();
                uint32_t vw = s.NaturalVideoWidth();
                uint32_t vh = s.NaturalVideoHeight();
                if (vw > 0 && vh > 0)
                {
                    resStr = std::to_wstring(vw) + L"x" + std::to_wstring(vh);
                }
            }
            else if (m_backend)
            {
                mpvStats = m_backend->GetVideoStatsSummary();
                if (!mpvStats.empty())
                {
                    resStr = mpvStats;
                }
            }

            wchar_t rateBuf[32] = {};
            std::swprintf(rateBuf, 32, L"%.2gx", m_playbackRate);

            auto miField = [](std::wstring fmt, std::wstring const& value) {
                const size_t p = fmt.find(L"{0}");
                if (p != std::wstring::npos) fmt.replace(p, 3, value);
                return fmt;
            };
            std::wstring text =
                miField(::MpcWin11::Core::L10n("main_mi_path"), m_currentMediaPath) +
                miField(::MpcWin11::Core::L10n("main_mi_size"), sizeStr) +
                miField(::MpcWin11::Core::L10n("main_mi_resolution"), resStr) +
                miField(::MpcWin11::Core::L10n("main_mi_duration"), FormatTime(m_durationSeconds)) +
                miField(::MpcWin11::Core::L10n("main_mi_position"), FormatTime(m_lastPositionSeconds)) +
                miField(::MpcWin11::Core::L10n("main_mi_speed"), rateBuf) +
                miField(::MpcWin11::Core::L10n("main_mi_backend"), backendName);
            infoBox.Text(hstring{ text });
        }

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("main_media_info_title") }));
        dialog.Content(infoBox);
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("close") });
        dialog.ShowAsync();
    }

    void MainWindow::Exit_Click(IInspectable const&, RoutedEventArgs const&)
    {
        Close();
    }

    void MainWindow::ToggleMenuBar_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool show = (MainMenuBar().Visibility() != Visibility::Visible);
        ToggleCaptionMenuItem().IsChecked(show);
        CtxMenuBarItem().IsChecked(show);
        MainMenuBar().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
        m_settingsStore.Data().ShowLegacyMenuBar = show;
    }

    void MainWindow::ToggleSeekBar_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool show = ToggleSeekBarItem().IsChecked();
        m_settingsStore.Data().ShowSeekBar = show;
        SeekBarContainer().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::ToggleControls_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool show = ToggleControlsItem().IsChecked();
        m_settingsStore.Data().ShowControls = show;
        TransportDock().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::TogglePlaylist_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool open = !ContentSplitView().IsPaneOpen();
        ContentSplitView().IsPaneOpen(open);
        TogglePlaylistItem().IsChecked(open);
        PlaylistToggle().IsChecked(open);
        CtxPlaylistItem().IsChecked(open);
    }

    void MainWindow::ToggleMiniPlayer()
    {
        if (!m_appWindow)
        {
            return;
        }
        if (m_isMiniPlayer)
        {
            // Exit mini player: back to overlapped with the pre-mini bounds.
            try
            {
                m_appWindow.SetPresenter(AppWindowPresenterKind::Overlapped);
            }
            catch (...) {}
            if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
            {
                presenter.IsAlwaysOnTop(m_settingsStore.Data().AlwaysOnTop);
                presenter.PreferredMinimumWidth(480);
                presenter.PreferredMinimumHeight(300);
            }
            if (m_hasPreMiniBounds)
            {
                try
                {
                    m_appWindow.MoveAndResize(m_preMiniBounds);
                }
                catch (...) {}
            }
            m_isMiniPlayer = false;
            MiniPlayerItem().IsChecked(false);
            UpdateDockForWidth(RootGrid().ActualWidth());
            ResetAutoHideTimer();
            return;
        }

        // Entering mini player from fullscreen goes through the normal exit path.
        if (m_isFullscreen)
        {
            ToggleFullscreen_Click(nullptr, nullptr);
        }
        if (m_appWindow && m_appWindow.Size().Width > 0 && m_appWindow.Size().Height > 0)
        {
            auto pos = m_appWindow.Position();
            auto size = m_appWindow.Size();
            m_preMiniBounds = { pos.X, pos.Y, size.Width, size.Height };
            m_hasPreMiniBounds = true;
        }
        try
        {
            auto presenter = CompactOverlayPresenter::Create();
            presenter.InitialSize(CompactOverlaySize::Large);
            m_appWindow.SetPresenter(presenter);
        }
        catch (winrt::hresult_error const& ex)
        {
            // Compact overlay unavailable in this host: stay in normal mode.
            m_isMiniPlayer = false;
            MiniPlayerItem().IsChecked(false);
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("main_mini_unavailable") }, ex.message());
            return;
        }
        catch (...)
        {
            m_isMiniPlayer = false;
            MiniPlayerItem().IsChecked(false);
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("main_mini_unavailable") }, hstring{ ::MpcWin11::Core::L10n("main_mini_unavailable_msg") });
            return;
        }
        m_isMiniPlayer = true;
        MiniPlayerItem().IsChecked(true);
        UpdateDockForWidth(RootGrid().ActualWidth());
        ResetAutoHideTimer();
    }

    void MainWindow::MiniPlayer_Click(IInspectable const&, RoutedEventArgs const&)
    {
        ToggleMiniPlayer();
    }

    void MainWindow::OnWindowActivated(IInspectable const&, WindowActivatedEventArgs const& args)
    {
        // One-time initial focus on the empty-state primary action (4.1).
        if (m_emptyStateFocusGiven || args.WindowActivationState() == WindowActivationState::Deactivated)
        {
            return;
        }
        m_emptyStateFocusGiven = true;
        UpdateEmptyState();
        if (EmptyStateCard().Visibility() == Visibility::Visible)
        {
            EmptyOpenFileButton().Focus(FocusState::Programmatic);
        }
    }

    void MainWindow::ToggleFullscreen_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_isMiniPlayer)
        {
            // Fullscreen supersedes compact overlay; keep the flags in sync.
            m_isMiniPlayer = false;
            MiniPlayerItem().IsChecked(false);
        }
        m_isFullscreen = !m_isFullscreen;
        if (m_appWindow)
        {
            m_appWindow.SetPresenter(m_isFullscreen ? AppWindowPresenterKind::FullScreen : AppWindowPresenterKind::Overlapped);
        }
        if (!m_isFullscreen)
        {
            // The new OverlappedPresenter does not inherit the fullscreen-presenter state.
            if (m_appWindow)
            {
                if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
                {
                    presenter.IsAlwaysOnTop(m_settingsStore.Data().AlwaysOnTop);
                    presenter.PreferredMinimumWidth(480);
                    presenter.PreferredMinimumHeight(300);
                }
            }
            AppTitleBar().Visibility(Visibility::Visible);
        }
        ToggleFullscreenItem().IsChecked(m_isFullscreen);
        FullscreenToggle().IsChecked(m_isFullscreen);
        CtxFullscreenItem().IsChecked(m_isFullscreen);
        FullscreenIcon().Glyph(m_isFullscreen ? L"\uE73F" : L"\uE740");
        ResetAutoHideTimer();
    }

    void MainWindow::ToggleOnTop_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_appWindow)
        {
            if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
            {
                bool onTop = ToggleOnTopItem().IsChecked();
                presenter.IsAlwaysOnTop(onTop);
                m_settingsStore.Data().AlwaysOnTop = onTop;
            }
        }
    }

    void MainWindow::OpenSettings_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (!m_settingsWindow)
        {
            auto settingsImpl = make_self<SettingsWindow>();
            auto weak = get_weak();
            settingsImpl->SetOnSettingsApplied([weak]()
            {
                if (auto strong = weak.get())
                {
                    // Runtime fields live only in this store until exit; reloading the
                    // settings window's file must not clobber them with stale values.
                    auto& runtime = strong->m_settingsStore.Data();
                    const int32_t savedWidth = runtime.WindowWidth;
                    const int32_t savedHeight = runtime.WindowHeight;
                    const int32_t savedX = runtime.WindowX;
                    const int32_t savedY = runtime.WindowY;
                    const std::wstring savedLastDir = runtime.LastOpenDirectory;
                    const bool savedPlaylistPanel = runtime.ShowPlaylistPanel;
                    const std::vector<std::wstring> savedRecent = runtime.RecentMediaPaths;
                    strong->m_settingsStore.Load();
                    auto& restored = strong->m_settingsStore.Data();
                    restored.WindowWidth = savedWidth;
                    restored.WindowHeight = savedHeight;
                    restored.WindowX = savedX;
                    restored.WindowY = savedY;
                    restored.LastOpenDirectory = savedLastDir;
                    restored.ShowPlaylistPanel = savedPlaylistPanel;
                    restored.RecentMediaPaths = savedRecent;
                    strong->m_settingsStore.LoadPositions();
                    strong->ApplySettings(false);
                }
            });
            m_settingsWindow = *settingsImpl;
            m_settingsWindow.Closed([weak](IInspectable const&, WindowEventArgs const&)
            {
                if (auto strong = weak.get())
                {
                    strong->m_settingsWindow = nullptr;
                    auto& runtime = strong->m_settingsStore.Data();
                    const int32_t savedWidth = runtime.WindowWidth;
                    const int32_t savedHeight = runtime.WindowHeight;
                    const int32_t savedX = runtime.WindowX;
                    const int32_t savedY = runtime.WindowY;
                    const std::wstring savedLastDir = runtime.LastOpenDirectory;
                    const bool savedPlaylistPanel = runtime.ShowPlaylistPanel;
                    const std::vector<std::wstring> savedRecent = runtime.RecentMediaPaths;
                    strong->m_settingsStore.Load();
                    auto& restored = strong->m_settingsStore.Data();
                    restored.WindowWidth = savedWidth;
                    restored.WindowHeight = savedHeight;
                    restored.WindowX = savedX;
                    restored.WindowY = savedY;
                    restored.LastOpenDirectory = savedLastDir;
                    restored.ShowPlaylistPanel = savedPlaylistPanel;
                    restored.RecentMediaPaths = savedRecent;
                    strong->m_settingsStore.LoadPositions();
                    strong->ApplySettings(false);
                }
            });
        }
        m_settingsWindow.Activate();
    }

    void MainWindow::PlayPause_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing)
            {
                m_mediaPlayer.Pause();
                if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty())
                {
                    m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
                    m_settingsStore.SavePositions();
                }
            }
            else
            {
                m_mediaPlayer.Play();
            }
            return;
        }
        if (!m_backend)
        {
            return;
        }
        if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing)
        {
            m_backend->Pause();
        }
        else
        {
            m_backend->Play();
        }
    }

    void MainWindow::Stop_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Pause();
            m_mediaPlayer.PlaybackSession().Position(winrt::Windows::Foundation::TimeSpan{ 0 });
            UpdatePositionUi(0.0, m_durationSeconds);
            UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
            return;
        }
        if (m_backend)
        {
            m_backend->Stop();
        }
    }

    void MainWindow::Previous_Click(IInspectable const&, RoutedEventArgs const&)
    {
        PlayPlaylistItem(m_playlistManager.Previous());
    }

    void MainWindow::Next_Click(IInspectable const&, RoutedEventArgs const&)
    {
        PlayPlaylistItem(m_playlistManager.Next());
    }

    void MainWindow::StepBackward_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Pause();
            m_mediaPlayer.StepBackwardOneFrame();
            double pos = m_mediaPlayer.PlaybackSession().Position().count() / 10000000.0;
            UpdatePositionUi(pos, m_durationSeconds);
            return;
        }
        if (m_backend)
        {
            m_backend->FrameStep(-1);
        }
    }

    void MainWindow::StepForward_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Pause();
            m_mediaPlayer.StepForwardOneFrame();
            double pos = m_mediaPlayer.PlaybackSession().Position().count() / 10000000.0;
            UpdatePositionUi(pos, m_durationSeconds);
            return;
        }
        if (m_backend)
        {
            m_backend->FrameStep(1);
        }
    }

    void MainWindow::PlaybackRate_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                double rate = std::wcstod(tag->c_str(), nullptr);
                if (rate > 0.0)
                {
                    SetPlaybackRate(rate);
                }
            }
        }
    }

    void MainWindow::SyncRepeatUi()
    {
        using ::MpcWin11::Core::RepeatMode;
        using ::MpcWin11::Core::L10n;
        RepeatMode mode = m_playlistManager.GetRepeatMode();
        RepeatOffItem().IsChecked(mode == RepeatMode::None);
        RepeatOneItem().IsChecked(mode == RepeatMode::One);
        RepeatAllItem().IsChecked(mode == RepeatMode::All);
        RepeatButton().IsChecked(mode != RepeatMode::None);
        RepeatIcon().Glyph(mode == RepeatMode::One ? L"\uE8ED" : L"\uE8EE");
        const char* modeKey = mode == RepeatMode::One ? "repeat_one" : (mode == RepeatMode::All ? "repeat_all" : "repeat_off");
        Automation::AutomationProperties::SetName(RepeatButton(), hstring{ L10n(modeKey) });
        ToolTipService::SetToolTip(RepeatButton(), box_value(hstring{ L10n(modeKey) }));
    }

    void MainWindow::RepeatMode_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        using ::MpcWin11::Core::RepeatMode;
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                if (*tag == L"one")
                {
                    m_playlistManager.SetRepeatMode(RepeatMode::One);
                    m_settingsStore.Data().RepeatModeIndex = 1;
                }
                else if (*tag == L"all")
                {
                    m_playlistManager.SetRepeatMode(RepeatMode::All);
                    m_settingsStore.Data().RepeatModeIndex = 2;
                }
                else
                {
                    m_playlistManager.SetRepeatMode(RepeatMode::None);
                    m_settingsStore.Data().RepeatModeIndex = 0;
                }
            }
        }
        SyncRepeatUi();
    }

    void MainWindow::RepeatToggle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        using ::MpcWin11::Core::RepeatMode;
        RepeatMode current = m_playlistManager.GetRepeatMode();
        RepeatMode next = RepeatMode::None;
        if (current == RepeatMode::None)
        {
            next = RepeatMode::All;
        }
        else if (current == RepeatMode::All)
        {
            next = RepeatMode::One;
        }
        m_playlistManager.SetRepeatMode(next);
        m_settingsStore.Data().RepeatModeIndex = (next == RepeatMode::One) ? 1 : (next == RepeatMode::All ? 2 : 0);
        SyncRepeatUi();
    }

    void MainWindow::Mute_Click(IInspectable const&, RoutedEventArgs const&)
    {
        SetMuted(!m_isMuted);
    }

    void MainWindow::LoadSubtitle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        auto windowNative{ try_as<::IWindowNative>() };
        if (!windowNative)
        {
            return;
        }
        HWND hwnd{ nullptr };
        if (FAILED(windowNative->get_WindowHandle(&hwnd)) || !hwnd)
        {
            return;
        }

        FileOpenPicker picker;
        if (auto init = picker.try_as<::IInitializeWithWindow>())
        {
            init->Initialize(hwnd);
        }
        picker.FileTypeFilter().Append(L".ass");
        picker.FileTypeFilter().Append(L".ssa");
        picker.FileTypeFilter().Append(L".srt");
        picker.FileTypeFilter().Append(L".vtt");
        picker.FileTypeFilter().Append(L".sub");

        auto op = picker.PickSingleFileAsync();
        auto weak = get_weak();
        op.Completed([weak, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                if (auto file = asyncOp.GetResults())
                {
                    std::wstring subPath{ file.Path().c_str() };
                    dispatcher.TryEnqueue([weak, subPath]()
                    {
                        auto strong = weak.get();
                        if (!strong) return;
                        if (strong->m_useNativeMediaPlayer)
                        {
                            strong->AttachExternalSubtitleToNativePlayer(subPath);
                        }
                        else if (strong->m_backend)
                        {
                            strong->m_backend->LoadExternalSubtitle(subPath);
                        }
                    });
                }
            }
        });
    }

    void MainWindow::About_Click(IInspectable const&, RoutedEventArgs const&)
    {
        StackPanel panel;
        panel.Spacing(8);

        TextBlock title;
        title.Text(L"MPC-HC Win11");
        title.Style(Application::Current().Resources().Lookup(box_value(L"SubtitleTextBlockStyle")).try_as<Style>());
        panel.Children().Append(title);

        std::wstring backendName = m_useNativeMediaPlayer
            ? ::MpcWin11::Core::L10n("main_backend_mf")
            : (m_backend ? m_backend->Name() : ::MpcWin11::Core::L10n("main_backend_none"));
        TextBlock details;
        std::wstring aboutDetails = ::MpcWin11::Core::L10n("main_about_details");
        if (const size_t backendPos = aboutDetails.find(L"{0}"); backendPos != std::wstring::npos)
        {
            aboutDetails.replace(backendPos, 3, backendName);
        }
        if (const size_t configPos = aboutDetails.find(L"{1}"); configPos != std::wstring::npos)
        {
            aboutDetails.replace(configPos, 3, m_settingsStore.GetSettingsFilePath());
        }
        details.Text(hstring{ aboutDetails });
        details.TextWrapping(TextWrapping::Wrap);
        details.IsTextSelectionEnabled(true);
        panel.Children().Append(details);

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("nav_about") }));
        dialog.Content(panel);
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("close") });
        dialog.ShowAsync();
    }

    void MainWindow::SeekSlider_PointerPressed(IInspectable const&, PointerRoutedEventArgs const&)
    {
        m_isScrubbing = true;
        m_lastScrubSeekMs = 0;
    }

    void MainWindow::SeekSlider_PointerReleased(IInspectable const&, PointerRoutedEventArgs const&)
    {
        if (!m_isScrubbing)
        {
            return;
        }
        m_isScrubbing = false;
        m_lastScrubSeekMs = 0;
        // Final seek lands exactly where the thumb was released.
        if (m_durationSeconds > 0.0)
        {
            SeekToPosition(SeekSlider().Value());
        }
    }

    void MainWindow::SeekSlider_PointerCaptureLost(IInspectable const& sender, PointerRoutedEventArgs const& e)
    {
        SeekSlider_PointerReleased(sender, e);
    }

    void MainWindow::SeekSlider_ValueChanged(IInspectable const&, RangeBaseValueChangedEventArgs const& e)
    {
        if (m_isUpdatingSeekSlider)
        {
            return;
        }
        if (m_durationSeconds <= 0.0)
        {
            return;
        }
        // Scrubbing: the time label follows the thumb immediately (same formatting as
        // UpdatePositionUi), instead of waiting for the next engine position tick.
        // This covers both engines; the mpv branch previously never updated the label here.
        {
            const bool forceHours = m_settingsStore.Data().TimeAlwaysShowHours || (m_durationSeconds >= 3600.0);
            std::wstring rightTime = m_settingsStore.Data().TimeShowRemaining
                ? (L"-" + FormatTime((m_durationSeconds - e.NewValue()) > 0.0 ? (m_durationSeconds - e.NewValue()) : 0.0, forceHours))
                : FormatTime(m_durationSeconds, forceHours);
            TimeTextBlock().Text(hstring{ FormatTime(e.NewValue(), forceHours) + L" / " + rightTime });
            m_lastPositionSeconds = e.NewValue();
        }
        if (m_isScrubbing)
        {
            // Pointer scrub: preview seeks at most every ~220ms while dragging;
            // the exact seek happens on release (SeekSlider_PointerReleased).
            const uint64_t now = GetTickCount64();
            if (m_lastScrubSeekMs == 0 || now - m_lastScrubSeekMs >= 220)
            {
                m_lastScrubSeekMs = now;
                SeekToPosition(e.NewValue());
            }
            return;
        }
        // Keyboard / automation steps (no pointer capture): seek immediately.
        SeekToPosition(e.NewValue());
    }

    void MainWindow::VolumeSlider_ValueChanged(IInspectable const&, RangeBaseValueChangedEventArgs const& e)
    {
        if (m_isUpdatingVolumeSlider)
        {
            return;
        }
        m_settingsStore.Data().DefaultVolume = e.NewValue();
        m_volumePercent = e.NewValue();
        // User-raised volume above zero clears mute (4.8a).
        if (e.NewValue() > 0.0 && m_isMuted)
        {
            SetMuted(false);
        }
        else
        {
            UpdateVolumeIcon();
        }
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Volume(e.NewValue() / 100.0);
            return;
        }
        if (m_backend)
        {
            m_backend->SetVolume(e.NewValue());
        }
    }

    void MainWindow::PlaylistShuffle_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool shuffle = !m_playlistManager.IsShuffleEnabled();
        m_playlistManager.SetShuffleEnabled(shuffle);
        PlaylistShuffleButton().IsChecked(shuffle);
    }

    void MainWindow::PlaylistRemove_Click(IInspectable const&, RoutedEventArgs const&)
    {
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            m_playlistManager.RemoveAt(static_cast<size_t>(selected));
        }
        else
        {
            ShowEphemeralInfoBar(InfoBarSeverity::Informational,
                hstring{ ::MpcWin11::Core::L10n("playlist_no_selection") }, L"");
        }
    }

    void MainWindow::PlaylistClear_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_playlistManager.Count() <= 1)
        {
            m_playlistManager.Clear();
            return;
        }
        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("clear_playlist_title") }));
        TextBlock message;
        message.Text(hstring{ ::MpcWin11::Core::L10n("clear_playlist_message") });
        message.TextWrapping(TextWrapping::Wrap);
        dialog.Content(message);
        dialog.PrimaryButtonText(::MpcWin11::Core::L10n("clear"));
        dialog.CloseButtonText(::MpcWin11::Core::L10n("cancel"));
        dialog.DefaultButton(ContentDialogButton::Close);
        dialog.PrimaryButtonClick([this](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
        {
            m_playlistManager.Clear();
        });
        dialog.ShowAsync();
    }

    void MainWindow::PlaylistPlaySelected_Click(IInspectable const&, RoutedEventArgs const&)
    {
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            PlayPlaylistItem(m_playlistManager.SelectAt(static_cast<size_t>(selected)));
        }
    }

    void MainWindow::PlaylistListView_DoubleTapped(IInspectable const&, DoubleTappedRoutedEventArgs const&)
    {
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            PlayPlaylistItem(m_playlistManager.SelectAt(static_cast<size_t>(selected)));
        }
    }

    void MainWindow::PlaylistListView_PreviewKeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        using winrt::Windows::System::VirtualKey;
        if (e.Key() != VirtualKey::Enter)
        {
            return;
        }
        // Preview (tunnel) phase: ListViewItem consumes Enter at the target in the
        // bubble phase, so a plain KeyDown handler on the ListView never sees it.
        // Plain Enter plays the selection; Alt+Enter stays the fullscreen shortcut
        // (RootGrid accelerator). ListView is interactive, so RootGrid_KeyDown
        // deliberately ignores Enter here (wave-2 guard) — handle it locally.
        const bool alt = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Menu) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        if (alt)
        {
            return;
        }
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            PlayPlaylistItem(m_playlistManager.SelectAt(static_cast<size_t>(selected)));
            e.Handled(true);
        }
    }

    void MainWindow::PlaylistListView_DragItemsStarting(IInspectable const&, DragItemsStartingEventArgs const& e)
    {
        // WASDK 2.7.2 has no ItemReordered event: capture the dragged rows and
        // their view indices now; the drop index is read back on completion.
        m_reorderDraggedTitles.clear();
        m_reorderDraggedOldIndex = -1;
        auto viewItems = PlaylistListView().Items();
        for (auto const& dragged : e.Items())
        {
            std::wstring title;
            if (auto text = dragged.try_as<hstring>())
            {
                title = text->c_str();
            }
            if (m_reorderDraggedOldIndex < 0)
            {
                for (uint32_t i = 0; i < viewItems.Size(); ++i)
                {
                    if (auto candidate = viewItems.GetAt(i).try_as<hstring>())
                    {
                        if (std::wstring{ candidate->c_str() } == title)
                        {
                            m_reorderDraggedOldIndex = static_cast<int32_t>(i);
                            break;
                        }
                    }
                }
            }
            m_reorderDraggedTitles.push_back(std::move(title));
        }
    }

    void MainWindow::PlaylistListView_DragItemsCompleted(IInspectable const&, DragItemsCompletedEventArgs const& e)
    {
        using winrt::Windows::ApplicationModel::DataTransfer::DataPackageOperation;
        if (e.DropResult() != DataPackageOperation::Move
            || m_reorderDraggedTitles.empty()
            || m_reorderDraggedOldIndex < 0)
        {
            m_reorderDraggedTitles.clear();
            m_reorderDraggedOldIndex = -1;
            return;
        }

        auto stripMarker = [](std::wstring value) {
            if (value.size() > 2 && value[0] == L'\u25B6' && value[1] == L' ')
            {
                value.erase(0, 2);
            }
            return value;
        };

        // Suppress the enqueued OnChanged refresh while syncing the model:
        // intermediate rebuilds would fight the just-finished drag.
        m_playlistReorderSync = true;

        auto viewItems = PlaylistListView().Items();
        if (m_reorderDraggedTitles.size() == 1)
        {
            // The framework has already moved the item inside its Items
            // collection, so IndexOf yields the drop index.
            const std::wstring wanted = stripMarker(m_reorderDraggedTitles[0]);
            int32_t newIndex = -1;
            for (uint32_t i = 0; i < viewItems.Size(); ++i)
            {
                if (auto candidate = viewItems.GetAt(i).try_as<hstring>())
                {
                    if (stripMarker(std::wstring{ candidate->c_str() }) == wanted)
                    {
                        newIndex = static_cast<int32_t>(i);
                        break;
                    }
                }
            }
            const int32_t oldIndex = m_reorderDraggedOldIndex;
            if (newIndex >= 0 && newIndex != oldIndex
                && static_cast<size_t>(newIndex) < m_playlistManager.Count())
            {
                m_playlistManager.Move(static_cast<size_t>(oldIndex), static_cast<size_t>(newIndex));
            }
        }
        else
        {
            // Multi-row drag: reconcile the model order to the view order.
            std::vector<std::wstring> viewOrder;
            for (uint32_t i = 0; i < viewItems.Size(); ++i)
            {
                if (auto candidate = viewItems.GetAt(i).try_as<hstring>())
                {
                    viewOrder.push_back(stripMarker(std::wstring{ candidate->c_str() }));
                }
            }
            const size_t count = m_playlistManager.Count();
            for (size_t target = 0; target < viewOrder.size() && target < count; ++target)
            {
                size_t found = count;
                for (size_t j = target; j < count; ++j)
                {
                    if (m_playlistManager.Items()[j].DisplayTitle == viewOrder[target])
                    {
                        found = j;
                        break;
                    }
                }
                if (found != count && found != target)
                {
                    m_playlistManager.Move(found, target);
                }
            }
        }

        m_reorderDraggedTitles.clear();
        m_reorderDraggedOldIndex = -1;
        m_playlistReorderSync = false;
        m_playlistRefreshPending = false;
        RefreshPlaylistView();
    }
}
