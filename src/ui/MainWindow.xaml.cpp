#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif

#include "SettingsWindow.xaml.h"
#include "../core/Localization.h"
#include "../core/Logger.h"
#include "../core/AppVersion.h"
#include "../core/Updater.h"
#include "../playback/MpvBackend.h"
#include "../playback/MfFallbackBackend.h"
#include "../../resource.h"

#include <winrt/Microsoft.UI.Input.InputCursor.Interop.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <ShlObj.h>
#include <appmodel.h>
#include <dxgi1_2.h>
#include <powrprof.h>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>
#pragma comment(lib, "powrprof.lib")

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

        bool IsSupportedMediaExtension(std::wstring ext)
        {
            for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
            static const wchar_t* const kExts[] = {
                L".mkv", L".mp4", L".m4v", L".avi", L".webm", L".mov", L".wmv", L".asf",
                L".flv", L".f4v", L".mpg", L".mpeg", L".m2v", L".ts", L".m2ts", L".mts",
                L".vob", L".ogv", L".3gp", L".3g2",
                L".mp3", L".flac", L".wav", L".aac", L".m4a", L".ogg", L".opus", L".wma",
                L".ac3", L".dts", L".mka",
                L".m3u", L".m3u8", L".pls", L".xspf", L".mpcpl"
            };
            for (auto const* k : kExts)
            {
                if (ext == k) return true;
            }
            return false;
        }

        std::wstring FindRealPythonExe()
        {
            auto isStoreStub = [](std::wstring const& p) {
                std::wstring lower = p;
                for (auto& ch : lower) ch = static_cast<wchar_t>(towlower(ch));
                return lower.find(L"\\microsoft\\windowsapps\\") != std::wstring::npos;
            };
            wchar_t found[MAX_PATH * 2]{};
            if (SearchPathW(nullptr, L"python.exe", nullptr, static_cast<DWORD>(_countof(found)), found, nullptr) > 0)
            {
                std::wstring cand(found);
                if (!isStoreStub(cand)) return cand;
            }
            // Probe common per-user and system Python installs if PATH hits the Store stub
            wchar_t localApp[MAX_PATH]{};
            if (GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH) > 0)
            {
                std::error_code ec;
                std::filesystem::path pyRoot = std::filesystem::path(localApp) / L"Programs" / L"Python";
                if (std::filesystem::is_directory(pyRoot, ec))
                {
                    std::wstring best;
                    for (auto const& e : std::filesystem::directory_iterator(pyRoot, ec))
                    {
                        auto exe = e.path() / L"python.exe";
                        if (std::filesystem::is_regular_file(exe, ec))
                        {
                            std::wstring w = exe.wstring();
                            if (w > best) best = w;
                        }
                    }
                    if (!best.empty()) return best;
                }
            }
            if (SearchPathW(nullptr, L"py.exe", nullptr, static_cast<DWORD>(_countof(found)), found, nullptr) > 0)
            {
                std::wstring cand(found);
                if (!isStoreStub(cand)) return cand;
            }
            return L"python";
        }

        UINT s_taskbarCreatedMsg = 0;

        LRESULT CALLBACK ThumbBarSubclassProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR dwRefData)
        {
            auto* owner = reinterpret_cast<MainWindow*>(dwRefData);
            if (owner)
            {
                if (uMsg == WM_SETCURSOR && owner->IsCursorHidden() && LOWORD(lParam) == HTCLIENT)
                {
                    SetCursor(nullptr);
                    return TRUE;
                }
                else if (uMsg == WM_SIZE)
                {
                    bool minimized = (wParam == SIZE_MINIMIZED);
                    if (minimized || wParam == SIZE_RESTORED || wParam == SIZE_MAXIMIZED)
                    {
                        auto weak = owner->get_weak();
                        if (auto dispatcher = owner->DispatcherQueue())
                        {
                            dispatcher.TryEnqueue([weak, minimized]()
                            {
                                if (auto strong = weak.get())
                                {
                                    strong->HandleMinimizeState(minimized);
                                }
                            });
                        }
                    }
                }
                if (s_taskbarCreatedMsg != 0 && uMsg == s_taskbarCreatedMsg)
                {
                    owner->SetupTaskbarThumbButtons(hWnd);
                }
                else if (uMsg == WM_COPYDATA && lParam != 0)
                {
                    auto* cds = reinterpret_cast<COPYDATASTRUCT const*>(lParam);
                    if (cds->dwData == kCopyDataOpenMedia && cds->lpData &&
                        cds->cbData >= sizeof(wchar_t) && cds->cbData <= 1048576 &&
                        (cds->cbData % sizeof(wchar_t)) == 0)
                    {
                        size_t wcharCount = cds->cbData / sizeof(wchar_t);
                        const wchar_t* raw = static_cast<const wchar_t*>(cds->lpData);
                        size_t safeLen = wcsnlen(raw, wcharCount);
                        std::wstring path(raw, safeLen);
                        bool hasCtrl = false;
                        for (wchar_t ch : path)
                        {
                            if (ch < 0x20) { hasCtrl = true; break; }
                        }
                        bool safeScheme = true;
                        size_t schemePos = path.find(L"://");
                        if (schemePos != std::wstring::npos)
                        {
                            std::wstring scheme = path.substr(0, schemePos);
                            for (auto& ch : scheme) ch = static_cast<wchar_t>(towlower(ch));
                            safeScheme = (scheme == L"http" || scheme == L"https" || scheme == L"file" || scheme == L"rtsp" || scheme == L"rtmp");
                        }
                        if (!path.empty() && path.size() <= 32768 && !hasCtrl && safeScheme)
                        {
                            auto weak = owner->get_weak();
                            if (auto dispatcher = owner->DispatcherQueue())
                            {
                                dispatcher.TryEnqueue([weak, path = std::move(path), hWnd]()
                                {
                                    if (auto strong = weak.get())
                                    {
                                        if (IsIconic(hWnd)) ShowWindow(hWnd, SW_RESTORE);
                                        SetForegroundWindow(hWnd);
                                        strong->OpenMediaUri(path, true);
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

    MainWindow::MainWindow()
    {
        InitializeComponent();
        ConfigureWindowChrome();

        m_seekDebounceTimer = DispatcherTimer{};
        m_seekDebounceTimer.Interval(std::chrono::milliseconds(100));
        m_seekDebounceTimer.Tick([this](IInspectable const&, IInspectable const&)
        {
            // Never end a drag while the user is still holding down the mouse button.
            if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)
            {
                m_seekDebounceTimer.Start();
                return;
            }
            CompleteSeekDrag();
        });


        m_settingsStore.Load();
        m_settingsStore.LoadPositions();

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

        // Native WinUI 3 Fluent elevation for floating overlays over the video surface
        using winrt::Windows::Foundation::Numerics::float3;
        NotificationInfoBar().Translation(float3{ 0.0f, 0.0f, 32.0f });
        TransportDock().Translation(float3{ 0.0f, 0.0f, 24.0f });
        StatsOverlayCard().Translation(float3{ 0.0f, 0.0f, 16.0f });
        SeekHoverCard().Translation(float3{ 0.0f, 0.0f, 16.0f });
        SkipSegmentButton().Translation(float3{ 0.0f, 0.0f, 20.0f });
        if (auto statusCard = StatusBarGrid().Children().Size() > 0 ? StatusBarGrid().Children().GetAt(0).try_as<UIElement>() : nullptr)
        {
            statusCard.Translation(float3{ 0.0f, 0.0f, 24.0f });
        }

        RegisterCommandHandlers();
        InitializeBackend();
        ApplySettings(true);
        PrepareWindowEntrance();

        // Sync playlist drag-and-drop reorders back into PlaylistManager
        PlaylistListView().DragItemsCompleted([weak](ListViewBase const&, DragItemsCompletedEventArgs const&)
        {
            auto strong = weak.get();
            if (!strong) return;
            auto items = strong->PlaylistListView().Items();
            std::vector<size_t> newOrder;
            newOrder.reserve(items.Size());
            for (uint32_t i = 0; i < items.Size(); ++i)
            {
                if (auto lvi = items.GetAt(i).try_as<ListViewItem>())
                {
                    if (auto tag = lvi.Tag())
                    {
                        newOrder.push_back(static_cast<size_t>(unbox_value<uint64_t>(tag)));
                    }
                }
            }
            if (newOrder.size() == strong->m_playlistManager.Count())
            {
                strong->m_playlistManager.ApplyPermutation(newOrder);
            }
        });

        // Live Windows theme/accent change tracking when ThemeMode == System (0)
        try
        {
            m_uiSettings = winrt::Windows::UI::ViewManagement::UISettings{};
            m_colorValuesChangedToken = m_uiSettings.ColorValuesChanged([weak, dispatcher](auto const&, auto const&)
            {
                if (!dispatcher) return;
                dispatcher.TryEnqueue([weak]()
                {
                    auto strong = weak.get();
                    if (!strong || strong->m_isClosing) return;
                    if (strong->m_settingsStore.Data().ThemeMode == 0)
                    {
                        strong->RootGrid().RequestedTheme(ElementTheme::Default);
                        strong->ApplyTitleBarThemeColors(0);
                    }
                });
            });
        }
        catch (...) {}

        UINT32 pkgLen = 0;
        const bool isPackagedMsix = (GetCurrentPackageFullName(&pkgLen, nullptr) == ERROR_INSUFFICIENT_BUFFER);
        if (!isPackagedMsix &&
            m_settingsStore.Data().AutoCheckUpdates &&
            m_settingsStore.Data().LastUpdateCheckDate != ::MpcWin11::Core::Updater::TodayIsoDate())
        {
            CheckForUpdatesAsync(false);
        }

        Closed({ this, &MainWindow::OnWindowClosed });
    }

    MainWindow::~MainWindow()
    {
        if (m_uiSettings && m_colorValuesChangedToken.value != 0)
        {
            try { m_uiSettings.ColorValuesChanged(m_colorValuesChangedToken); } catch (...) {}
            m_colorValuesChangedToken = {};
        }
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
        SetCursorHidden(false);
        if (m_blankHcursor)
        {
            DestroyCursor(m_blankHcursor);
            m_blankHcursor = nullptr;
        }
        m_hiddenCursor = nullptr;
        HANDLE aiJob = m_aiJobHandle.exchange(nullptr);
        if (aiJob)
        {
            TerminateJobObject(aiJob, 1);
            CloseHandle(aiJob);
        }
        HANDLE aiProc = m_aiProcessHandle.exchange(nullptr);
        if (aiProc)
        {
            if (WaitForSingleObject(aiProc, 1500) == WAIT_TIMEOUT) TerminateProcess(aiProc, 1);
            CloseHandle(aiProc);
        }
        m_aiChildPid.store(0);
        if (m_backend)
        {
            m_backend->Shutdown();
            m_backend.reset();
        }
    }

    double MainWindow::QueryCurrentDisplayFps()
    {
        HWND hwnd = m_subclassedHwnd;
        if (!hwnd || !IsWindow(hwnd))
        {
            if (auto windowNative{ try_as<::IWindowNative>() })
            {
                HWND nativeHwnd{ nullptr };
                if (SUCCEEDED(windowNative->get_WindowHandle(&nativeHwnd)))
                {
                    hwnd = nativeHwnd;
                }
            }
        }
        if (!hwnd || !IsWindow(hwnd))
        {
            return 0.0;
        }

        RECT windowRect{};
        POINT center{};
        bool haveCenter = false;
        if (GetWindowRect(hwnd, &windowRect))
        {
            center.x = (windowRect.left + windowRect.right) / 2;
            center.y = (windowRect.top + windowRect.bottom) / 2;
            haveCenter = true;
        }

        HMONITOR monitor = haveCenter ? MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST) : nullptr;
        if (!monitor)
        {
            monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        }

        double targetHz = 0.0;
        if (monitor)
        {
            MONITORINFOEXW monitorInfo{};
            monitorInfo.cbSize = sizeof(monitorInfo);
            if (GetMonitorInfoW(monitor, &monitorInfo))
            {
                DEVMODEW devMode{};
                devMode.dmSize = sizeof(devMode);
                if (EnumDisplaySettingsW(monitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &devMode) &&
                    devMode.dmDisplayFrequency > 0)
                {
                    targetHz = static_cast<double>(devMode.dmDisplayFrequency);
                }
            }
        }

        winrt::com_ptr<::IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(__uuidof(::IDXGIFactory1), factory.put_void())) || !factory)
        {
            return targetHz;
        }

        auto getOutputFps = [targetHz](::IDXGIOutput* output, ::DXGI_OUTPUT_DESC const& desc) -> double
        {
            const UINT width = static_cast<UINT>(desc.DesktopCoordinates.right - desc.DesktopCoordinates.left);
            const UINT height = static_cast<UINT>(desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top);
            if (width == 0 || height == 0)
            {
                return targetHz;
            }

            UINT modeCount = 0;
            if (FAILED(output->GetDisplayModeList(DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ENUM_MODES_INTERLACED, &modeCount, nullptr)) ||
                modeCount == 0)
            {
                return targetHz;
            }

            std::vector<::DXGI_MODE_DESC> modes(modeCount);
            if (FAILED(output->GetDisplayModeList(DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ENUM_MODES_INTERLACED, &modeCount, modes.data())))
            {
                return targetHz;
            }

            double bestFps = 0.0;
            double bestDifference = std::numeric_limits<double>::max();
            for (auto const& mode : modes)
            {
                if (mode.Width != width || mode.Height != height || mode.RefreshRate.Denominator == 0)
                {
                    continue;
                }
                const double fps = static_cast<double>(mode.RefreshRate.Numerator) /
                    static_cast<double>(mode.RefreshRate.Denominator);
                if (fps <= 0.0)
                {
                    continue;
                }
                if (targetHz > 0.0)
                {
                    const double difference = std::abs(fps - targetHz);
                    if (difference < bestDifference)
                    {
                        bestDifference = difference;
                        bestFps = fps;
                    }
                }
                else if (fps > bestFps)
                {
                    bestFps = fps;
                }
            }
            return bestFps > 0.0 ? bestFps : targetHz;
        };

        double firstAttachedFps = 0.0;
        double desktopMatchFps = 0.0;
        double monitorMatchFps = 0.0;
        for (UINT adapterIndex = 0;; ++adapterIndex)
        {
            winrt::com_ptr<::IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(adapterIndex, adapter.put()) == DXGI_ERROR_NOT_FOUND)
            {
                break;
            }
            if (!adapter)
            {
                continue;
            }

            for (UINT outputIndex = 0;; ++outputIndex)
            {
                winrt::com_ptr<::IDXGIOutput> output;
                if (adapter->EnumOutputs(outputIndex, output.put()) == DXGI_ERROR_NOT_FOUND)
                {
                    break;
                }
                if (!output)
                {
                    continue;
                }

                ::DXGI_OUTPUT_DESC desc{};
                if (FAILED(output->GetDesc(&desc)) || !desc.AttachedToDesktop)
                {
                    continue;
                }

                const double fps = getOutputFps(output.get(), desc);
                if (fps <= 0.0)
                {
                    continue;
                }
                if (firstAttachedFps == 0.0)
                {
                    firstAttachedFps = fps;
                }
                if (haveCenter && PtInRect(&desc.DesktopCoordinates, center) && desktopMatchFps == 0.0)
                {
                    desktopMatchFps = fps;
                }
                if (monitor && desc.Monitor == monitor && monitorMatchFps == 0.0)
                {
                    monitorMatchFps = fps;
                }
            }
        }

        if (monitorMatchFps > 0.0)
        {
            return monitorMatchFps;
        }
        if (desktopMatchFps > 0.0)
        {
            return desktopMatchFps;
        }
        return firstAttachedFps > 0.0 ? firstAttachedFps : targetHz;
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

                    // Subclass + window property are published unconditionally: single-instance
                    // forwarding (WM_COPYDATA) must work even if ITaskbarList3 is unavailable.
                    if (SetWindowSubclass(hwnd, ThumbBarSubclassProc, kThumbSubclassId, reinterpret_cast<DWORD_PTR>(this)))
                    {
                        m_subclassedHwnd = hwnd;
                    }
                    SetPropW(hwnd, L"MpcWin11_MainHwnd", reinterpret_cast<HANDLE>(1));

                    // Initialize Windows 11 taskbar progress indicator & thumb buttons (ITaskbarList3)
                    winrt::com_ptr<ITaskbarList3> tb;
                    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(tb.put()))) && tb)
                    {
                        if (SUCCEEDED(tb->HrInit()))
                        {
                            m_taskbarList = std::move(tb);
                            s_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarButtonCreated");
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
        m_commandDispatcher.RegisterHandler(CommandId::OpenFolder, [this]() { OpenFolder_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::OpenUrl, [this]() { OpenUrl_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::SaveImage, [this]() { SaveImage_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::GoToTime, [this]() { GoToTime_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ShowMediaInfo, [this]() { MediaInfo_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::OpenOptions, [this]() { OpenSettings_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::AiPipeline, [this]() { AiPipeline_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ExitApp, [this]() { Exit_Click(nullptr, nullptr); });

        m_commandDispatcher.RegisterHandler(CommandId::PlayPause, [this]() { PlayPause_Click(nullptr, nullptr); ResetAutoHideTimer(); });
        m_commandDispatcher.RegisterHandler(CommandId::Play, [this]() { if (m_backend) m_backend->Play(); });
        m_commandDispatcher.RegisterHandler(CommandId::Pause, [this]() { if (m_backend) m_backend->Pause(); });
        m_commandDispatcher.RegisterHandler(CommandId::Stop, [this]() { Stop_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::PrevFile, [this]() { Previous_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::NextFile, [this]() { Next_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::FrameStepForward, [this]() { StepForward_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::FrameStepBackward, [this]() { StepBackward_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::JumpForwardSmall, [this]() {
            double s = m_settingsStore.Data().SeekStepSmallSeconds > 0 ? m_settingsStore.Data().SeekStepSmallSeconds : 1;
            SeekByDelta(s);
        });
        m_commandDispatcher.RegisterHandler(CommandId::JumpBackwardSmall, [this]() {
            double s = m_settingsStore.Data().SeekStepSmallSeconds > 0 ? m_settingsStore.Data().SeekStepSmallSeconds : 1;
            SeekByDelta(-s);
        });
        m_commandDispatcher.RegisterHandler(CommandId::JumpForwardMedium, [this]() {
            double s = m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5;
            SeekByDelta(s);
        });
        m_commandDispatcher.RegisterHandler(CommandId::JumpBackwardMedium, [this]() {
            double s = m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5;
            SeekByDelta(-s);
        });
        m_commandDispatcher.RegisterHandler(CommandId::JumpForwardKeyframe, [this]() {
            double s = m_settingsStore.Data().SeekStepLargeSeconds > 0 ? m_settingsStore.Data().SeekStepLargeSeconds : 30;
            SeekByDelta(s);
        });
        m_commandDispatcher.RegisterHandler(CommandId::JumpBackwardKeyframe, [this]() {
            double s = m_settingsStore.Data().SeekStepLargeSeconds > 0 ? m_settingsStore.Data().SeekStepLargeSeconds : 30;
            SeekByDelta(-s);
        });
        m_commandDispatcher.RegisterHandler(CommandId::IncreaseRate, [this]() {
            double st = (m_settingsStore.Data().SpeedStep >= 0.05 && m_settingsStore.Data().SpeedStep <= 1.0) ? m_settingsStore.Data().SpeedStep : 0.25;
            SetPlaybackRate(m_playbackRate + st);
        });
        m_commandDispatcher.RegisterHandler(CommandId::DecreaseRate, [this]() {
            double st = (m_settingsStore.Data().SpeedStep >= 0.05 && m_settingsStore.Data().SpeedStep <= 1.0) ? m_settingsStore.Data().SpeedStep : 0.25;
            SetPlaybackRate(m_playbackRate - st);
        });
        m_commandDispatcher.RegisterHandler(CommandId::ResetRate, [this]() { SetPlaybackRate(1.0); });
        m_commandDispatcher.RegisterHandler(CommandId::AbRepeatMarkA, [this]() { AbLoopSetA_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::AbRepeatMarkB, [this]() { AbLoopSetB_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::AbRepeatClear, [this]() { AbLoopClear_Click(nullptr, nullptr); });

        m_commandDispatcher.RegisterHandler(CommandId::VolumeUp, [this]() {
            AdjustVolume(m_settingsStore.Data().VolumeStep > 0 ? m_settingsStore.Data().VolumeStep : 5);
        });
        m_commandDispatcher.RegisterHandler(CommandId::VolumeDown, [this]() {
            AdjustVolume(-(m_settingsStore.Data().VolumeStep > 0 ? m_settingsStore.Data().VolumeStep : 5));
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleMute, [this]() { Mute_Click(nullptr, nullptr); ResetAutoHideTimer(); });
        m_commandDispatcher.RegisterHandler(CommandId::CycleAudio, [this]() { if (m_backend) m_backend->CycleTrack(L"audio"); });
        m_commandDispatcher.RegisterHandler(CommandId::AudioDelayMinus, [this]() {
            m_settingsStore.Data().AudioDelayMs -= 50;
            if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_audio_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().AudioDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
        });
        m_commandDispatcher.RegisterHandler(CommandId::AudioDelayPlus, [this]() {
            m_settingsStore.Data().AudioDelayMs += 50;
            if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_audio_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().AudioDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
        });

        m_commandDispatcher.RegisterHandler(CommandId::LoadSubtitle, [this]() { LoadSubtitle_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::CycleSub, [this]() { if (m_backend) m_backend->CycleTrack(L"sub"); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleSubVisibility, [this]() { if (m_backend) m_backend->ToggleSubtitlesVisibility(); });
        m_commandDispatcher.RegisterHandler(CommandId::SubtitleDelayMinus, [this]() {
            m_settingsStore.Data().SubtitleDelayMs -= 100;
            if (m_backend) m_backend->SetSubtitleDelayMs(m_settingsStore.Data().SubtitleDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_subtitle_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().SubtitleDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
        });
        m_commandDispatcher.RegisterHandler(CommandId::SubtitleDelayPlus, [this]() {
            m_settingsStore.Data().SubtitleDelayMs += 100;
            if (m_backend) m_backend->SetSubtitleDelayMs(m_settingsStore.Data().SubtitleDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_subtitle_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().SubtitleDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
        });

        m_commandDispatcher.RegisterHandler(CommandId::ToggleFullscreen, [this]() { ToggleFullscreen_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleStats, [this]() { ToggleDisplayStats_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleVsr, [this]() { ToggleVsr_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ZoomIn, [this]() { ZoomIn_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ZoomOut, [this]() { ZoomOut_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ZoomReset, [this]() { ZoomReset_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::RotateCw, [this]() {
            m_videoRotate = (m_videoRotate + 90) % 360;
            if (m_backend) m_backend->SetVideoRotate(m_videoRotate);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_rotate") }, hstring{ std::to_wstring(m_videoRotate) + ::MpcWin11::Core::L10n("mw_deg_suffix") });
        });
        m_commandDispatcher.RegisterHandler(CommandId::ResetTransforms, [this]() {
            m_videoZoom = 0.0;
            m_videoRotate = 0;
            SetPlaybackRate(1.0);
            if (m_backend)
            {
                m_backend->SetVideoZoom(0.0);
                m_backend->SetVideoRotate(0);
                m_backend->SetAspectRatio(L"");
                m_backend->ClearAbLoop();
            }
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_status_reset_title") }, hstring{ ::MpcWin11::Core::L10n("mw_status_reset_msg") });
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleAlwaysOnTop, [this]() {
            ToggleOnTopItem().IsChecked(!ToggleOnTopItem().IsChecked());
            ToggleOnTop_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleMenuBar, [this]() { ToggleMenuBar_Click(nullptr, nullptr); });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleSeekBar, [this]() {
            ToggleSeekBarItem().IsChecked(!ToggleSeekBarItem().IsChecked());
            ToggleSeekBar_Click(nullptr, nullptr);
        });
        m_commandDispatcher.RegisterHandler(CommandId::ToggleControls, [this]() {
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
                        if (strong->m_isClosing)
                        {
                            return;
                        }
                        if (seconds >= 1.0 && std::isfinite(seconds))
                        {
                            strong->m_hasPlaybackPosition = true;
                        }
                        const bool isMinimized = strong->m_subclassedHwnd && IsIconic(strong->m_subclassedHwnd);
                        if (!isMinimized)
                        {
                            strong->UpdatePositionUi(seconds, duration);
                        }
                        else
                        {
                            strong->m_lastPositionSeconds = seconds;
                            if (duration > 0.0) strong->m_durationSeconds = duration;
                        }
                        if (strong->m_settingsStore.Data().RememberPosition &&
                            !strong->m_currentMediaPath.empty() &&
                            strong->m_hasPlaybackPosition &&
                            !strong->m_isSeekDragging &&
                            strong->m_pendingResumePath.empty() &&
                            ++strong->m_autoSaveTick >= 100)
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
                            HRESULT hr = panelNative->SetSwapChain(sc.get());
                            if (FAILED(hr))
                            {
                                wchar_t buf[128]{};
                                std::swprintf(buf, _countof(buf), L"UI SetSwapChain failed: 0x%08lX", static_cast<unsigned long>(hr));
                                ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "MainWindow", buf);
                            }
                        }
                    }
                });
            }
        };

        callbacks.OnFileLoaded = [weak, dispatcher]()
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak]()
                {
                    auto strong = weak.get();
                    if (!strong || !strong->m_backend) return;
                    if (!strong->m_pendingResumePath.empty() && strong->m_pendingResumePath == strong->m_currentMediaPath)
                    {
                        double resumePos = strong->m_pendingResumePos;
                        strong->m_pendingResumePath.clear();
                        strong->m_pendingResumePos = 0.0;
                        if (strong->m_settingsStore.Data().RememberPosition && resumePos >= 1.0 &&
                            (strong->m_durationSeconds <= 0.0 || resumePos < strong->m_durationSeconds - 3.0))
                        {
                            strong->m_hasPlaybackPosition = true;
                            strong->m_backend->Seek(resumePos, true);
                            strong->BeginPendingSeek(resumePos);
                            strong->UpdatePositionUi(resumePos, strong->m_durationSeconds);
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
                        strong->m_settingsStore.SetSavedPosition(strong->m_currentMediaPath, strong->m_durationSeconds > 3.0 ? strong->m_durationSeconds : 0.0, strong->m_durationSeconds);
                        strong->m_settingsStore.SavePositions();
                    }
                    strong->m_hasPlaybackPosition = false;
                    if (auto* next = strong->m_playlistManager.Next())
                    {
                        strong->PlayPlaylistItem(next);
                    }
                    else
                    {
                        strong->HandleAfterPlaybackAction();
                    }
                });
            }
        };

        callbacks.OnVideoSizeChanged = [weak, dispatcher](uint32_t width, uint32_t height)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, width, height]()
                {
                    auto strong = weak.get();
                    if (!strong || width == 0 || height == 0)
                    {
                        return;
                    }
                    const double newAspect = static_cast<double>(width) / static_cast<double>(height);
                    const bool aspectChanged = (strong->m_lastFittedAspect <= 0.0) ||
                        (std::abs(newAspect - strong->m_lastFittedAspect) / strong->m_lastFittedAspect > 0.015);
                    strong->m_videoWidth = width;
                    strong->m_videoHeight = height;
                    if (strong->m_settingsStore.Data().AutoFitWindowToVideo &&
                        (!strong->m_autoFittedForCurrentMedia || aspectChanged))
                    {
                        strong->FitWindowToVideoAspect(width, height);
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
                        strong->ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_playback_error") }, hstring{ message });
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
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("mw_libmpv_unavailable") }, hstring{ ::MpcWin11::Core::L10n("mw_libmpv_fallback_msg") });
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
        m_mediaPlayer.Volume(std::clamp(m_settingsStore.Data().DefaultVolume / 100.0, 0.0, 1.0));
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
                        const uint32_t vw = session.NaturalVideoWidth();
                        const uint32_t vh = session.NaturalVideoHeight();
                        if (vw > 0 && vh > 0)
                        {
                            strong->m_videoWidth = vw;
                            strong->m_videoHeight = vh;
                            if (strong->m_settingsStore.Data().AutoFitWindowToVideo && !strong->m_autoFittedForCurrentMedia)
                            {
                                strong->FitWindowToVideoAspect(vw, vh);
                            }
                        }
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
                        strong->UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Error);
                        strong->ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_playback_error") },
                            errMsg.empty() ? hstring{ ::MpcWin11::Core::L10n("mw_unsupported_format") } : hstring{ errMsg });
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
                        strong->m_settingsStore.SetSavedPosition(strong->m_currentMediaPath, strong->m_durationSeconds > 3.0 ? strong->m_durationSeconds : 0.0, strong->m_durationSeconds);
                        strong->m_settingsStore.SavePositions();
                    }
                    strong->m_hasPlaybackPosition = false;
                    if (auto* next = strong->m_playlistManager.Next())
                    {
                        strong->PlayPlaylistItem(next);
                    }
                    else
                    {
                        strong->HandleAfterPlaybackAction();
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
        if (!m_thumbImageList)
        {
            m_thumbImageList = ImageList_Create(20, 20, ILC_COLOR32, 6, 0);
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
                    IMAGE_ICON, 20, 20, LR_DEFAULTCOLOR));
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
        initBtn(buttons[0], kThumbBtnPrev,       0, ::MpcWin11::Core::L10n("previous").c_str());
        initBtn(buttons[1], kThumbBtnStop,       1, ::MpcWin11::Core::L10n("stop").c_str());
        initBtn(buttons[2], kThumbBtnPlayPause,  m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing ? 3 : 2, ::MpcWin11::Core::L10n("play_pause").c_str());
        initBtn(buttons[3], kThumbBtnNext,       4, ::MpcWin11::Core::L10n("next").c_str());
        initBtn(buttons[4], kThumbBtnFullscreen, 5, ::MpcWin11::Core::L10n("fullscreen").c_str());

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
        wcscpy_s(btn.szTip, ::MpcWin11::Core::L10n(isPlaying ? "tb_pause" : "tb_play").c_str());
        m_taskbarList->ThumbBarUpdateButtons(hwnd, 1, &btn);
    }

    void MainWindow::EnsureHiddenCursor()
    {
        if (m_hiddenCursor)
        {
            return;
        }
        try
        {
            int cw = GetSystemMetrics(SM_CXCURSOR);
            int ch = GetSystemMetrics(SM_CYCURSOR);
            if (cw <= 0) cw = 32;
            if (ch <= 0) ch = 32;
            size_t rowBytes = static_cast<size_t>((cw + 7) / 8);
            size_t maskSize = rowBytes * static_cast<size_t>(ch);
            std::vector<BYTE> andMask(maskSize, 0xFF);
            std::vector<BYTE> xorMask(maskSize, 0x00);
            m_blankHcursor = CreateCursor(GetModuleHandleW(nullptr), 0, 0, cw, ch, andMask.data(), xorMask.data());
            if (m_blankHcursor)
            {
                auto interop = winrt::get_activation_factory<
                    winrt::Microsoft::UI::Input::InputCursor,
                    winrt::Microsoft::UI::Input::IInputCursorStaticsInterop>();
                winrt::Microsoft::UI::Input::InputCursor cursor{ nullptr };
                if (interop && SUCCEEDED(interop->CreateFromHCursor(
                    m_blankHcursor,
                    reinterpret_cast<winrt::Microsoft::UI::Input::IInputCursor**>(winrt::put_abi(cursor)))))
                {
                    m_hiddenCursor = cursor;
                }
                else
                {
                    ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Warn, "Cursor", L"IInputCursorStaticsInterop::CreateFromHCursor failed");
                }
            }
        }
        catch (...)
        {
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Warn, "Cursor", L"Exception creating transparent InputCursor");
        }
    }

    void MainWindow::SetCursorHidden(bool hidden)
    {
        if (m_cursorHidden == hidden)
        {
            return;
        }
        m_cursorHidden = hidden;
        if (hidden)
        {
            EnsureHiddenCursor();
            if (m_hiddenCursor)
            {
                if (auto p = VideoViewportGrid().try_as<winrt::Microsoft::UI::Xaml::IUIElementProtected>())
                {
                    p.ProtectedCursor(m_hiddenCursor);
                }
                if (auto p = RootGrid().try_as<winrt::Microsoft::UI::Xaml::IUIElementProtected>())
                {
                    p.ProtectedCursor(m_hiddenCursor);
                }
            }
            SetCursor(nullptr);
        }
        else
        {
            if (auto p = VideoViewportGrid().try_as<winrt::Microsoft::UI::Xaml::IUIElementProtected>())
            {
                p.ProtectedCursor(nullptr);
            }
            if (auto p = RootGrid().try_as<winrt::Microsoft::UI::Xaml::IUIElementProtected>())
            {
                p.ProtectedCursor(nullptr);
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        }
    }

    void MainWindow::HandleMinimizeState(bool minimized)
    {
        if (!m_settingsStore.Data().PauseWhenMinimized)
        {
            return;
        }
        if (minimized)
        {
            if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing)
            {
                m_pausedByMinimize = true;
                PlayPause_Click(nullptr, nullptr);
            }
        }
        else if (m_pausedByMinimize)
        {
            m_pausedByMinimize = false;
            if (m_playbackState == ::MpcWin11::Playback::PlaybackState::Paused)
            {
                PlayPause_Click(nullptr, nullptr);
            }
        }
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
            if (m_settingsStore.Data().AutoHideControls
                && m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing
                && !ContentSplitView().IsPaneOpen()
                && !m_isPointerOverDock
                && !m_dialogOpen)
            {
                TransportDock().Opacity(0.0);
                TransportDock().IsHitTestVisible(false);
                if (m_isFullscreen && m_settingsStore.Data().HideTitleBarInFullscreen)
                {
                    AppTitleBar().Opacity(0.0);
                    AppTitleBar().IsHitTestVisible(false);
                }
                SetCursorHidden(true);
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
            TransportDock().Opacity(1.0);
            TransportDock().IsHitTestVisible(true);
        }
        AppTitleBar().Visibility(Visibility::Visible);
        AppTitleBar().Opacity(1.0);
        AppTitleBar().IsHitTestVisible(true);
        SetCursorHidden(false);
        if (m_autoHideTimer)
        {
            m_autoHideTimer.Stop();
            int32_t delay = m_settingsStore.Data().AutoHideDelaySeconds;
            m_autoHideTimer.Interval(std::chrono::seconds(delay >= 1 && delay <= 30 ? delay : 3));
            if (m_settingsStore.Data().AutoHideControls
                && m_playbackState == ::MpcWin11::Playback::PlaybackState::Playing
                && !m_isPointerOverDock
                && !m_dialogOpen)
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

        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.PlaybackSession().PlaybackRate(rate);
        }
        else if (m_backend)
        {
            m_backend->SetRate(rate);
        }
    }

    void MainWindow::BeginPendingSeek(double targetSeconds)
    {
        m_pendingSeekTarget = targetSeconds;
        m_pendingSeekTickMs = GetTickCount64();
    }

    void MainWindow::RestoreScrubAudio()
    {
        if (!m_scrubAudioMuted)
        {
            return;
        }
        m_scrubAudioMuted = false;
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.IsMuted(m_isMuted);
        }
        else if (m_backend)
        {
            m_backend->SetMuted(m_isMuted);
        }
    }

    void MainWindow::PauseForScrub()
    {
        if (m_scrubPausedPlayback || m_playbackState != ::MpcWin11::Playback::PlaybackState::Playing)
        {
            return;
        }
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Pause();
        }
        else if (m_backend)
        {
            m_backend->Pause();
        }
        else
        {
            return;
        }
        m_scrubPausedPlayback = true;
        m_scrubWasPlaying = true;
    }

    void MainWindow::RestoreScrubPlayback()
    {
        if (!m_scrubPausedPlayback)
        {
            return;
        }
        m_scrubPausedPlayback = false;
        const bool wasPlaying = m_scrubWasPlaying;
        m_scrubWasPlaying = false;
        if (!wasPlaying)
        {
            return;
        }
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Play();
        }
        else if (m_backend)
        {
            m_backend->Play();
        }
    }

    void MainWindow::ApplyScrubPreviewSeek(double targetSeconds)
    {
        if (m_durationSeconds <= 0.0)
        {
            return;
        }
        // Silence audio bursts from preview seeks; restored on drag end.
        if (!m_isMuted && !m_scrubAudioMuted)
        {
            if (m_useNativeMediaPlayer && m_mediaPlayer)
            {
                m_mediaPlayer.IsMuted(true);
                m_scrubAudioMuted = true;
            }
            else if (m_backend)
            {
                m_backend->SetMuted(true);
                m_scrubAudioMuted = true;
            }
        }
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.PlaybackSession().Position(
                winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(targetSeconds * 10000000.0) });
        }
        else if (m_backend)
        {
            // Always use fast keyframe seeks while scrubbing so the decoder never piles up.
            m_backend->Seek(targetSeconds, false);
        }
    }

    void MainWindow::CompleteSeekDrag()
    {
        if (!m_isSeekDragging)
        {
            return;
        }
        m_isSeekDragging = false;
        if (m_seekDebounceTimer)
        {
            m_seekDebounceTimer.Stop();
        }
        RestoreScrubAudio();
        m_lastPreviewSeekTarget = -1.0;
        const double target = std::clamp(SeekSlider().Value(), 0.0, m_durationSeconds > 0.0 ? m_durationSeconds : SeekSlider().Maximum());
        m_lastPositionSeconds = target;
        m_pendingSeekTarget = -1.0;

        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.PlaybackSession().Position(
                winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(target * 10000000.0) });
            UpdatePositionUi(target, m_durationSeconds);
            RestoreScrubPlayback();
            return;
        }
        if (m_backend)
        {
            m_backend->Seek(target, !m_settingsStore.Data().FastSeekKeyframes);
            UpdatePositionUi(target, m_durationSeconds);
            BeginPendingSeek(target);
        }
        RestoreScrubPlayback();
    }

    void MainWindow::SeekByDelta(double deltaSeconds)
    {
        // Keyboard delta supersedes any in-flight slider gesture preview.
        if (m_seekDebounceTimer)
        {
            m_seekDebounceTimer.Stop();
        }
        m_isSeekDragging = false;
        RestoreScrubAudio();
        m_lastPreviewSeekTarget = -1.0;

        double base = m_lastPositionSeconds;
        if (!m_useNativeMediaPlayer && m_pendingSeekTarget >= 0.0 &&
            GetTickCount64() >= m_pendingSeekTickMs && (GetTickCount64() - m_pendingSeekTickMs) <= 1000)
        {
            // Previous seek has not landed yet: accumulate on the requested
            // target instead of the stale m_lastPositionSeconds.
            base = m_pendingSeekTarget;
        }
        double target = base + deltaSeconds;
        if (target < 0.0) target = 0.0;
        if (m_durationSeconds > 0.0 && target > m_durationSeconds) target = m_durationSeconds;
        m_lastPositionSeconds = target;
        m_pendingSeekTarget = -1.0;

        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.PlaybackSession().Position(
                winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(target * 10000000.0) });
            UpdatePositionUi(target, m_durationSeconds);
        }
        else if (m_backend)
        {
            m_backend->Seek(target, !m_settingsStore.Data().FastSeekKeyframes);
            UpdatePositionUi(target, m_durationSeconds);
            BeginPendingSeek(target);
        }
        RestoreScrubPlayback();
        ResetAutoHideTimer();
    }

    void MainWindow::AdjustVolume(double delta)
    {
        double next = VolumeSlider().Value() + delta;
        double maxVol = static_cast<double>(std::clamp(m_settingsStore.Data().MaxVolumePercent, 100, 200));
        if (next < 0.0) next = 0.0;
        if (next > maxVol) next = maxVol;
        m_isUpdatingVolumeSlider = true;
        VolumeSlider().Value(next);
        m_isUpdatingVolumeSlider = false;
        m_settingsStore.Data().DefaultVolume = next;
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Volume(std::clamp(next / 100.0, 0.0, 1.0));
        }
        else if (m_backend)
        {
            m_backend->SetVolume(next);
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
                if (pos >= 1.0)
                {
                    m_hasPlaybackPosition = true;
                }
                UpdatePositionUi(pos, m_durationSeconds);
                if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && m_hasPlaybackPosition && ++m_autoSaveTick >= 8)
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

            if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
            {
                presenter.IsAlwaysOnTop(settings.AlwaysOnTop);
            }
        }

        ToggleCaptionMenuItem().IsChecked(settings.ShowLegacyMenuBar);
        MainMenuBar().Visibility(settings.ShowLegacyMenuBar ? Visibility::Visible : Visibility::Collapsed);

        // Apply native Windows 11 system / user localization
        ::MpcWin11::Core::Localization::SetLanguage(settings.UiLanguage);
        ApplyLocalization();

        // Apply hotkey overrides from settings
        m_commandDispatcher.ApplyOverrides(settings.HotkeyOverrides);

        // Process priority
        SetPriorityClass(GetCurrentProcess(), settings.HighProcessPriority ? ABOVE_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS);

        // Native Windows 11 SystemBackdrop (0=MicaAlt, 1=MicaBase, 2=DesktopAcrylic).
        // Only recreate when the mode actually changes to avoid tearing down DWM backdrop on open/close.
        if (m_appliedBackdropMode != settings.BackdropMode)
        {
            m_appliedBackdropMode = settings.BackdropMode;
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
        }

        // Toolbar buttons & floating dock geometry
        TracksButton().Visibility(settings.ShowTracksButton ? Visibility::Visible : Visibility::Collapsed);
        SpeedButton().Visibility(settings.ShowSpeedButton ? Visibility::Visible : Visibility::Collapsed);
        VolumeSlider().Visibility(settings.ShowVolumeSlider ? Visibility::Visible : Visibility::Collapsed);
        VolumeSlider().Maximum(static_cast<double>(std::clamp(settings.MaxVolumePercent, 100, 200)));
        PlaylistToggle().Visibility(settings.ShowPlaylistButton ? Visibility::Visible : Visibility::Collapsed);
        FullscreenToggle().Visibility(settings.ShowFullscreenButton ? Visibility::Visible : Visibility::Collapsed);

        double hMargin = static_cast<double>(std::clamp(settings.DockHorizontalMargin, 0, 80));
        double bMargin = static_cast<double>(std::clamp(settings.DockBottomMargin, 0, 48));
        TransportDock().Margin(Thickness{ hMargin, 0.0, hMargin, bMargin });
        TransportDock().MaxWidth(settings.DockFullWidth ? std::numeric_limits<double>::infinity() : 1160.0);
        SkipSegmentButton().Margin(Thickness{ 0.0, 0.0, hMargin, bMargin + 62.0 });

        // Apply native ThemeMode (0=System, 1=Dark, 2=Light)
        if (settings.ThemeMode == 1) RootGrid().RequestedTheme(ElementTheme::Dark);
        else if (settings.ThemeMode == 2) RootGrid().RequestedTheme(ElementTheme::Light);
        else RootGrid().RequestedTheme(ElementTheme::Default);
        ApplyTitleBarThemeColors(settings.ThemeMode);
        UpdateTitleBarText();
        SeekSlider().LargeChange(static_cast<double>(std::clamp(settings.SeekStepLargeSeconds, 5, 300)));

        // Auto-hide disabled -> stop timer & restore dock/cursor immediately
        if (!settings.AutoHideControls)
        {
            if (m_autoHideTimer) m_autoHideTimer.Stop();
            SetCursorHidden(false);
            if (settings.ShowControls)
            {
                TransportDock().Opacity(1.0);
                TransportDock().IsHitTestVisible(true);
            }
            AppTitleBar().Opacity(1.0);
            AppTitleBar().IsHitTestVisible(true);
        }

        // Apply native video scaling mode (0=Uniform, 1=UniformToFill, 2=Fill)
        if (settings.StretchMode == 1) NativeMediaPlayerElement().Stretch(Media::Stretch::UniformToFill);
        else if (settings.StretchMode == 2) NativeMediaPlayerElement().Stretch(Media::Stretch::Fill);
        else NativeMediaPlayerElement().Stretch(Media::Stretch::Uniform);

        // Apply default repeat mode & sync menu radios
        using ::MpcWin11::Core::RepeatMode;
        RepeatMode rm = RepeatMode::None;
        if (settings.RepeatModeIndex == 1) rm = RepeatMode::One;
        else if (settings.RepeatModeIndex == 2) rm = RepeatMode::All;
        m_playlistManager.SetRepeatMode(rm);
        MenuRepeatOffItem().IsChecked(rm == RepeatMode::None);
        MenuRepeatOneItem().IsChecked(rm == RepeatMode::One);
        MenuRepeatAllItem().IsChecked(rm == RepeatMode::All);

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

        m_isMuted = settings.Muted;
        MenuMuteItem().IsChecked(m_isMuted);
        MuteToggle().IsChecked(m_isMuted);
        VolumeIcon().Glyph(m_isMuted ? L"\uE74F" : L"\uE767");

        m_isUpdatingVolumeSlider = true;
        VolumeSlider().Value(settings.DefaultVolume);
        m_isUpdatingVolumeSlider = false;

        SetPlaybackRate(std::clamp(settings.DefaultPlaybackRate, 0.25, 4.0));
        if (applyWindowGeometry && settings.RememberPanScanZoom)
        {
            m_videoZoom = std::clamp(settings.LastVideoZoom, -1.0, 2.0);
            m_videoRotate = ((settings.LastVideoRotate % 360) + 360) % 360;
            m_currentAspectRatio = settings.LastAspectRatio;
            if (m_backend)
            {
                m_backend->SetVideoZoom(m_videoZoom);
                m_backend->SetVideoRotate(m_videoRotate);
                m_backend->SetAspectRatio(m_currentAspectRatio);
            }
        }
        else if (!applyWindowGeometry)
        {
            // Flush current in-memory position before reloading from disk so Settings close never loses progress
            if (settings.RememberPosition && !m_currentMediaPath.empty() && m_hasPlaybackPosition)
            {
                m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
                m_settingsStore.SavePositions();
            }
            m_settingsStore.LoadPositions();
        }

        if (m_backend)
        {
            m_backend->SetVolume(settings.DefaultVolume);
            m_backend->SetMuted(m_isMuted);
            m_backend->SetDisplayFps(QueryCurrentDisplayFps());
            m_backend->ApplyAppSettings(settings);
        }
        m_colorBrightness = settings.ColorBrightness;
        m_colorContrast = settings.ColorContrast;
        m_colorSaturation = settings.ColorSaturation;
        m_colorGamma = settings.ColorGamma;

        if (!applyWindowGeometry && settings.AutoFitWindowToVideo && m_videoWidth > 0 && m_videoHeight > 0)
        {
            FitWindowToVideoAspect(m_videoWidth, m_videoHeight);
        }
    }

    void MainWindow::FitWindowToVideoAspect(uint32_t videoW, uint32_t videoH)
    {
        if (!m_appWindow || m_isFullscreen || m_isClosing || videoW == 0 || videoH == 0)
        {
            return;
        }
        if (auto presenter = m_appWindow.Presenter().try_as<OverlappedPresenter>())
        {
            if (presenter.State() == OverlappedPresenterState::Maximized ||
                presenter.State() == OverlappedPresenterState::Minimized)
            {
                return;
            }
        }

        HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
        const double rawScale = hwnd ? static_cast<double>(GetDpiForWindow(hwnd)) / 96.0 : 1.0;
        const double dpiScale = rawScale > 1.0 ? rawScale : 1.0;

        const auto curPos = m_appWindow.Position();
        const auto outerSize = m_appWindow.Size();
        const auto clientSize = m_appWindow.ClientSize();
        const int32_t frameW = (std::max)(0, outerSize.Width - clientSize.Width);
        const int32_t frameH = (std::max)(0, outerSize.Height - clientSize.Height);
        const int32_t curClientW = clientSize.Width > 0 ? clientSize.Width : static_cast<int32_t>(std::lround(960.0 * dpiScale));
        const int32_t curClientH = clientSize.Height > 0 ? clientSize.Height : static_cast<int32_t>(std::lround(540.0 * dpiScale));

        const double aspect = static_cast<double>(videoW) / static_cast<double>(videoH);
        const int32_t margin = static_cast<int32_t>(std::lround(24.0 * dpiScale));
        const int32_t minClientW = static_cast<int32_t>(std::lround(480.0 * dpiScale));
        const int32_t minClientH = static_cast<int32_t>(std::lround(270.0 * dpiScale));

        auto displayArea = DisplayArea::GetFromWindowId(m_appWindow.Id(), DisplayAreaFallback::Nearest);
        winrt::Windows::Graphics::RectInt32 work{};
        const bool hasWork = static_cast<bool>(displayArea);
        int32_t maxClientW = static_cast<int32_t>(std::lround(3840.0 * dpiScale));
        int32_t maxClientH = static_cast<int32_t>(std::lround(2160.0 * dpiScale));
        if (hasWork)
        {
            work = displayArea.WorkArea();
            maxClientW = (std::max)(minClientW, work.Width - frameW - margin * 2);
            maxClientH = (std::max)(minClientH, work.Height - frameH - margin * 2);
        }

        const double targetArea = static_cast<double>(curClientW) * static_cast<double>(curClientH);
        double newClientW = std::sqrt(targetArea * aspect);
        double newClientH = newClientW / aspect;

        if (newClientW > maxClientW)
        {
            const double scale = static_cast<double>(maxClientW) / newClientW;
            newClientW *= scale;
            newClientH *= scale;
        }
        if (newClientH > maxClientH)
        {
            const double scale = static_cast<double>(maxClientH) / newClientH;
            newClientW *= scale;
            newClientH *= scale;
        }
        if (newClientW < minClientW)
        {
            const double scale = static_cast<double>(minClientW) / newClientW;
            newClientW *= scale;
            newClientH *= scale;
        }
        if (newClientH < minClientH)
        {
            const double scale = static_cast<double>(minClientH) / newClientH;
            newClientW *= scale;
            newClientH *= scale;
        }
        if (newClientW > maxClientW) newClientW = maxClientW;
        if (newClientH > maxClientH) newClientH = maxClientH;

        const int32_t finalClientW = static_cast<int32_t>(std::lround(newClientW));
        const int32_t finalClientH = static_cast<int32_t>(std::lround(newClientH));
        m_autoFittedForCurrentMedia = true;
        m_lastFittedAspect = aspect;

        if (std::abs(finalClientW - curClientW) <= 2 && std::abs(finalClientH - curClientH) <= 2)
        {
            return;
        }

        const int32_t newOuterW = finalClientW + frameW;
        const int32_t newOuterH = finalClientH + frameH;
        const int32_t centerX = curPos.X + outerSize.Width / 2;
        const int32_t centerY = curPos.Y + outerSize.Height / 2;
        int32_t newX = centerX - newOuterW / 2;
        int32_t newY = centerY - newOuterH / 2;

        if (hasWork)
        {
            const int32_t minX = work.X;
            const int32_t maxX = (std::max)(work.X, work.X + work.Width - newOuterW);
            const int32_t minY = work.Y;
            const int32_t maxY = (std::max)(work.Y, work.Y + work.Height - newOuterH);
            newX = std::clamp(newX, minX, maxX);
            newY = std::clamp(newY, minY, maxY);
        }

        m_appWindow.MoveAndResize({ newX, newY, newOuterW, newOuterH });

        wchar_t msg[160]{};
        std::swprintf(msg, _countof(msg), L"Auto-fit window to %ux%u (aspect %.3f) -> %dx%d px", videoW, videoH, aspect, finalClientW, finalClientH);
        ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Info, "MainWindow", msg);
    }

    void MainWindow::SaveCurrentSettings()
    {
        auto& settings = m_settingsStore.Data();
        settings.DefaultVolume = VolumeSlider().Value();
        settings.Muted = m_isMuted;
        settings.AlwaysOnTop = ToggleOnTopItem().IsChecked();
        settings.ShowSeekBar = ToggleSeekBarItem().IsChecked();
        settings.ShowControls = ToggleControlsItem().IsChecked();
        settings.ShowPlaylistPanel = ContentSplitView().IsPaneOpen();
        settings.ShowLegacyMenuBar = (MainMenuBar().Visibility() == Visibility::Visible);
        if (settings.RememberPanScanZoom)
        {
            settings.LastVideoZoom = m_videoZoom;
            settings.LastVideoRotate = m_videoRotate;
            settings.LastAspectRatio = m_currentAspectRatio;
        }

        if (m_appWindow && !m_isFullscreen)
        {
            HWND hwnd = GetWindowFromWindowId(m_appWindow.Id());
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
        }

        if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && m_hasPlaybackPosition)
        {
            m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
            m_settingsStore.SavePositions();
        }
        m_settingsStore.Save();
    }

    void MainWindow::OnWindowClosed(IInspectable const&, WindowEventArgs const&)
    {
        m_isClosing = true;
        // Always restore display refresh rate, sleep inhibition, and cursor on exit
        RestoreDisplayRefreshRate();
        SetThreadExecutionState(ES_CONTINUOUS);
        SetCursorHidden(false);
        if (m_positionTimer)
        {
            m_positionTimer.Stop();
        }
        if (m_seekDebounceTimer)
        {
            m_seekDebounceTimer.Stop();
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
        if (m_uiSettings && m_colorValuesChangedToken.value != 0)
        {
            try { m_uiSettings.ColorValuesChanged(m_colorValuesChangedToken); } catch (...) {}
            m_colorValuesChangedToken = {};
        }
        // Terminate any active AI pipeline child tree (python + ffmpeg + llama-server).
        // Prefer the Job Object (OS-verified membership, no PID reuse risk); fall back to
        // the duplicated process handle, and only then to taskkill by PID.
        HANDLE aiJob = m_aiJobHandle.exchange(nullptr);
        HANDLE aiProc = m_aiProcessHandle.exchange(nullptr);
        uint32_t aiPid = m_aiChildPid.exchange(0);
        if (aiJob)
        {
            TerminateJobObject(aiJob, 1);
            CloseHandle(aiJob);
        }
        if (aiProc)
        {
            if (WaitForSingleObject(aiProc, 1500) == WAIT_TIMEOUT)
            {
                TerminateProcess(aiProc, 1);
            }
            CloseHandle(aiProc);
        }
        else if (aiPid != 0 && !aiJob)
        {
            wchar_t sysDir[MAX_PATH]{};
            UINT sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);
            std::wstring taskkillExe = (sysLen > 0) ? (std::wstring(sysDir, sysLen) + L"\\taskkill.exe") : L"taskkill.exe";
            std::wstring killCmd = L"\"" + taskkillExe + L"\" /F /T /PID " + std::to_wstring(aiPid);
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
            if (m_settingsClosedToken.value != 0)
            {
                m_settingsWindow.Closed(m_settingsClosedToken);
                m_settingsClosedToken = {};
            }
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

    void MainWindow::RefreshPlaylistView()
    {
        auto items = PlaylistListView().Items();
        items.Clear();
        const auto& entries = m_playlistManager.Items();
        for (size_t i = 0; i < entries.size(); ++i)
        {
            ListViewItem lvi;
            lvi.Content(box_value(hstring{ entries[i].DisplayTitle }));
            lvi.Tag(box_value(static_cast<uint64_t>(i)));
            items.Append(lvi);
        }

        if (auto current = m_playlistManager.CurrentIndex())
        {
            if (*current < items.Size())
            {
                PlaylistListView().SelectedIndex(static_cast<int32_t>(*current));
            }
        }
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
            ShowInfoBar(InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("mw_subtitle_loaded") },
                hstring{ std::filesystem::path(subPath).filename().wstring() });
        }
        catch (winrt::hresult_error const& ex)
        {
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("mw_subtitle_not_supported") }, ex.message());
        }
    }

    void MainWindow::OpenMediaUri(std::wstring const& uriOrPath, bool addToPlaylist)
    {
        if (uriOrPath.empty())
        {
            return;
        }

        if (m_backend)
        {
            m_backend->SetDisplayFps(QueryCurrentDisplayFps());
        }

        if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && m_currentMediaPath != uriOrPath && m_hasPlaybackPosition)
        {
            m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
            m_settingsStore.SavePositions();
        }

        // Cancel any in-flight AI job targeting the previous video
        if (m_aiRunning.load() && m_aiExpectedMediaPath != uriOrPath)
        {
            CancelAiPipeline();
        }

        m_currentMediaPath = uriOrPath;
        m_lastPositionSeconds = 0.0;
        m_durationSeconds = 0.0;
        m_videoWidth = 0;
        m_videoHeight = 0;
        m_autoFittedForCurrentMedia = false;
        m_lastFittedAspect = 0.0;
        m_skipSegments.clear();
        m_activeSkipIdx = -1;
        m_lastAutoSkippedIdx = -1;
        SkipSegmentButton().Visibility(Visibility::Collapsed);
        m_hasPlaybackPosition = false;
        m_autoSaveTick = 0;

        if (addToPlaylist)
        {
            m_playlistManager.Add(uriOrPath);
            if (m_playlistManager.Count() > 0)
            {
                m_playlistManager.SelectAt(m_playlistManager.Count() - 1);
            }
        }

        std::filesystem::path p(uriOrPath);
        std::wstring title = p.has_filename() ? p.filename().wstring() : uriOrPath;
        m_chapters.clear();
        m_externalChapters.clear();
        m_skipSegments.clear();
        m_activeSkipIdx = -1;
        m_lastAutoSkippedIdx = -1;
        SkipSegmentButton().Visibility(Visibility::Collapsed);
        m_lastSliderMax = 0.0;
        m_lastDisplayedTimeSec = -1;
        m_lastDisplayedDurSec = -1;
        m_lastActiveChapterIdx = -2;
        m_lastHoverSec = -1;
        m_lastHoverChapterIdx = -2;
        m_lastTaskbarPct = -1;
        RenderChapterMarkers();
        UpdateCurrentChapterLabel(0.0);
        if (uriOrPath.find(L"://") == std::wstring::npos)
        {
            LoadSidecarChapters(uriOrPath);
            LoadSidecarSkips(uriOrPath);
        }
        UpdateTitleBarText();
        UpdateSmtcMetadata(title);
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
                ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_cannot_open") }, ex.message());
            }
        }
        else if (m_backend)
        {
            m_pendingResumePath = uriOrPath;
            m_pendingResumePos = m_settingsStore.Data().RememberPosition ? m_settingsStore.GetSavedPosition(uriOrPath) : 0.0;
            m_backend->Open(uriOrPath, m_settingsStore.Data().AutoPlayOnOpen);
        }

        // Optional: Auto-generate AI subtitles when opening a local video with no sidecar subtitle
        if (m_settingsStore.Data().AiAutoGenerateOnOpen && uriOrPath.find(L"://") == std::wstring::npos && !m_aiRunning.load())
        {
            std::error_code ec;
            bool hasSidecar = false;
            std::filesystem::path base{ uriOrPath };
            for (wchar_t const* ext : { L".srt", L".vtt", L".ass", L".ai.srt" })
            {
                auto cand = base;
                cand.replace_extension(ext);
                if (std::filesystem::exists(cand, ec)) { hasSidecar = true; break; }
            }
            if (!hasSidecar)
            {
                auto cacheDir = GetAiMediaCacheDirectory(base.wstring());
                if (std::filesystem::is_regular_file(cacheDir / L"subtitles.ai.srt", ec)) hasSidecar = true;
            }
            if (!hasSidecar && std::filesystem::exists(base, ec))
            {
                auto lang = m_settingsStore.Data().AiTargetLanguage;
                if (lang.empty() || lang == L"auto") lang = ::MpcWin11::Core::Localization::CurrentLanguageCode();
                RunAiPipelineAsync(true, m_settingsStore.Data().AiTranslateSubtitles, m_settingsStore.Data().AiGenerateChapters, m_settingsStore.Data().AiExportTranscript, lang, m_settingsStore.Data().AiSaveFilesBesideMedia);
            }
        }
    }

    void MainWindow::UpdateTitleBarText()
    {
        if (m_currentMediaPath.empty())
        {
            AppTitleBar().Title(L"MPC-HC");
            return;
        }
        std::filesystem::path p(m_currentMediaPath);
        std::wstring title = p.has_filename() ? p.filename().wstring() : m_currentMediaPath;
        if (m_settingsStore.Data().TitleBarDisplayMode == 1)
        {
            AppTitleBar().Title(hstring{ m_currentMediaPath });
        }
        else if (m_settingsStore.Data().TitleBarDisplayMode == 2)
        {
            AppTitleBar().Title(L"MPC-HC");
        }
        else
        {
            AppTitleBar().Title(hstring{ title });
        }
    }

    void MainWindow::ApplyTitleBarThemeColors(int32_t themeMode)
    {
        if (!m_appWindow) return;
        auto titleBar = m_appWindow.TitleBar();
        if (themeMode == 1) // Dark
        {
            titleBar.ButtonForegroundColor(Colors::White());
            titleBar.ButtonInactiveForegroundColor(winrt::Windows::UI::ColorHelper::FromArgb(160, 255, 255, 255));
        }
        else if (themeMode == 2) // Light
        {
            titleBar.ButtonForegroundColor(Colors::Black());
            titleBar.ButtonInactiveForegroundColor(winrt::Windows::UI::ColorHelper::FromArgb(160, 0, 0, 0));
        }
        else
        {
            titleBar.ButtonForegroundColor(nullptr);
            titleBar.ButtonInactiveForegroundColor(nullptr);
        }
    }

    void MainWindow::ShowContentDialogSafe(ContentDialog const& dialog)
    {
        if (m_dialogOpen) return;
        m_dialogOpen = true;
        auto weak = get_weak();
        try
        {
            auto op = dialog.ShowAsync();
            op.Completed([weak](auto const&, auto const&)
            {
                if (auto strong = weak.get())
                {
                    strong->m_dialogOpen = false;
                }
            });
        }
        catch (...)
        {
            m_dialogOpen = false;
        }
    }

    void MainWindow::PlayPlaylistItem(::MpcWin11::Core::PlaylistItem const* item)
    {
        if (!item)
        {
            return;
        }
        OpenMediaUri(item->PathOrUri, false);
        RefreshPlaylistView();
    }

    void MainWindow::ShowInfoBar(InfoBarSeverity severity, hstring const& title, hstring const& message)
    {
        NotificationInfoBar().Severity(severity);
        NotificationInfoBar().Title(title);
        NotificationInfoBar().Message(message);
        NotificationInfoBar().IsOpen(true);
    }

    void MainWindow::UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState state)
    {
        m_playbackState = state;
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
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("mw_status_loading") });
            AppTitleBar().Subtitle(L"");
            StatusBarGrid().Visibility(Visibility::Visible);
            BufferingProgressBar().IsActive(true);
            BufferingProgressBar().Visibility(Visibility::Visible);
            break;
        case ::MpcWin11::Playback::PlaybackState::Playing:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("mw_status_playing") });
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE769");
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().IsActive(false);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Paused:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("mw_status_paused") });
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE768");
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().IsActive(false);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Error:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("mw_status_error") });
            AppTitleBar().Subtitle(hstring{ ::MpcWin11::Core::L10n("mw_status_error") });
            PlayPauseIcon().Glyph(L"\uE768");
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().IsActive(false);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        case ::MpcWin11::Playback::PlaybackState::Idle:
        case ::MpcWin11::Playback::PlaybackState::Stopped:
        default:
            StatusTextBlock().Text(hstring{ ::MpcWin11::Core::L10n("mw_status_stopped") });
            AppTitleBar().Subtitle(L"");
            PlayPauseIcon().Glyph(L"\uE768");
            StatusBarGrid().Visibility(Visibility::Collapsed);
            BufferingProgressBar().IsActive(false);
            BufferingProgressBar().Visibility(Visibility::Collapsed);
            break;
        }
    }

    void MainWindow::UpdatePositionUi(double seconds, double duration)
    {
        if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
        if (!std::isfinite(duration) || duration < 0.0) duration = 0.0;

        if (m_isSeekDragging)
        {
            if (duration > 0.0 && std::abs(duration - m_lastSliderMax) > 0.05)
            {
                m_durationSeconds = duration;
                m_lastSliderMax = duration;
                m_isUpdatingSeekSlider = true;
                SeekSlider().Maximum(duration);
                m_isUpdatingSeekSlider = false;
            }
            return;
        }

        if (!m_useNativeMediaPlayer && m_pendingSeekTarget >= 0.0)
        {
            const uint64_t now = GetTickCount64();
            const uint64_t age = now >= m_pendingSeekTickMs ? (now - m_pendingSeekTickMs) : 0;
            // mpv reports the requested target as time-pos immediately after a
            // seek command, before the frame actually lands (keyframe seeks
            // land earlier). Only treat a matching sample as landed once it is
            // at least 200ms old, otherwise keyframe seeks would lose the
            // pending target instantly and block delta accumulation.
            const bool landed = age >= 200 && std::abs(seconds - m_pendingSeekTarget) <= 2.5;
            const bool expired = age > 1800;
            if (landed || expired)
            {
                m_pendingSeekTarget = -1.0;
            }
            else
            {
                // Stale pre-seek sample: keep the optimistic target UI.
                if (duration > 0.0)
                {
                    m_durationSeconds = duration;
                }
                return;
            }
        }

        m_lastPositionSeconds = seconds;
        m_durationSeconds = duration;
        const double sliderMax = duration > 0.0 ? duration : 100.0;
        m_isUpdatingSeekSlider = true;
        if (std::abs(sliderMax - m_lastSliderMax) > 0.05)
        {
            m_lastSliderMax = sliderMax;
            SeekSlider().Maximum(sliderMax);
        }
        SeekSlider().Value(seconds);
        m_isUpdatingSeekSlider = false;

        const int64_t curSecInt = static_cast<int64_t>(seconds);
        const int64_t durSecInt = static_cast<int64_t>(duration);
        if (curSecInt != m_lastDisplayedTimeSec || durSecInt != m_lastDisplayedDurSec)
        {
            m_lastDisplayedTimeSec = curSecInt;
            m_lastDisplayedDurSec = durSecInt;
            const bool forceHours = m_settingsStore.Data().TimeAlwaysShowHours || (duration >= 3600.0);
            std::wstring rightTime = m_settingsStore.Data().TimeShowRemaining && duration > 0.0
                ? (L"-" + FormatTime((duration - seconds) > 0.0 ? (duration - seconds) : 0.0, forceHours))
                : FormatTime(duration, forceHours);
            TimeTextBlock().Text(hstring{ FormatTime(seconds, forceHours) + L" / " + rightTime });
        }
        if (duration > 0.0 && std::abs(duration - m_lastMarkerRenderDuration) > 0.5)
        {
            RenderChapterMarkers();
        }
        UpdateCurrentChapterLabel(seconds);
        UpdateChapterTickOcclusion(seconds);
        UpdateSkipButtonForPosition(seconds);
        const uint64_t tbNow = GetTickCount64();
        const int32_t tbPct = duration > 0.0 ? static_cast<int32_t>(std::clamp(seconds / duration, 0.0, 1.0) * 100.0) : -1;
        if (tbPct != m_lastTaskbarPct && (tbNow - m_lastTaskbarTickMs) >= 250)
        {
            m_lastTaskbarPct = tbPct;
            m_lastTaskbarTickMs = tbNow;
            UpdateTaskbarProgress(seconds, duration);
        }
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
                offItem.Text(hstring{ ::MpcWin11::Core::L10n("set_opt_off") });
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

            if (targetKind == L"sub" && count > 1)
            {
                menu.Items().Append(MenuFlyoutSeparator{});
                MenuFlyoutSubItem secSub;
                secSub.Text(hstring{ ::MpcWin11::Core::L10n("mw_secondary_sub") });
                auto weak = get_weak();
                for (auto const& track : tracks)
                {
                    if (track.Kind != L"sub") continue;
                    RadioMenuFlyoutItem sItem;
                    std::wstring label = L"#" + std::to_wstring(track.Id);
                    if (!track.Title.empty()) label += L" " + track.Title;
                    if (!track.Language.empty()) label += L" [" + track.Language + L"]";
                    sItem.Text(hstring{ label });
                    sItem.GroupName(hstring{ groupName + L"_Sec" });
                    int64_t sid = track.Id;
                    sItem.Click([weak, sid](IInspectable const&, RoutedEventArgs const&)
                    {
                        if (auto strong = weak.get())
                        {
                            strong->m_settingsStore.Data().DualSubtitlesEnabled = true;
                            if (strong->m_backend) strong->m_backend->SelectSecondarySubtitle(sid);
                        }
                    });
                    secSub.Items().Append(sItem);
                }
                RadioMenuFlyoutItem secOff;
                secOff.Text(hstring{ ::MpcWin11::Core::L10n("set_opt_off") });
                secOff.GroupName(hstring{ groupName + L"_Sec" });
                secOff.Click([weak](IInspectable const&, RoutedEventArgs const&)
                {
                    if (auto strong = weak.get())
                    {
                        strong->m_settingsStore.Data().DualSubtitlesEnabled = false;
                        if (strong->m_backend) strong->m_backend->SelectSecondarySubtitle(0);
                    }
                });
                secSub.Items().Append(secOff);
                menu.Items().Append(secSub);
            }

            if (count == 0)
            {
                MenuFlyoutItem emptyItem;
                emptyItem.Text(hstring{ ::MpcWin11::Core::L10n("mw_none_tracks") });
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
        bool incomingExternal = (!chapters.empty() && chapters.front().IsExternal);
        if (incomingExternal)
        {
            m_externalChapters = chapters;
            m_chapters = m_externalChapters;
        }
        else if (!chapters.empty())
        {
            m_chapters = chapters;
        }
        else if (!m_externalChapters.empty())
        {
            // Keep loaded AI/sidecar chapters when the container itself has 0 embedded chapters.
            m_chapters = m_externalChapters;
        }
        else
        {
            m_chapters.clear();
        }

        auto populateItems = [this](winrt::Windows::Foundation::Collections::IVector<MenuFlyoutItemBase> const& target, bool useRadio)
        {
            target.Clear();
            if (m_chapters.empty())
            {
                MenuFlyoutItem emptyItem;
                emptyItem.Text(hstring{ ::MpcWin11::Core::L10n("mw_no_chapters") });
                emptyItem.IsEnabled(false);
                target.Append(emptyItem);
                return;
            }
            for (auto const& ch : m_chapters)
            {
                std::wstring label = FormatTime(ch.TimeSeconds, m_durationSeconds >= 3600.0) + L"  " + ch.Title;
                MenuFlyoutItem item{ nullptr };
                if (useRadio)
                {
                    RadioMenuFlyoutItem radio;
                    radio.GroupName(L"ChapterQuickJump");
                    radio.IsChecked(ch.Index == m_lastActiveChapterIdx);
                    item = radio;
                }
                else
                {
                    item = MenuFlyoutItem{};
                }
                item.Text(hstring{ label });
                int32_t idx = ch.Index;
                double timeSec = ch.TimeSeconds;
                bool isExternal = ch.IsExternal;
                auto weak = get_weak();
                item.Click([weak, idx, timeSec, isExternal](IInspectable const&, RoutedEventArgs const&)
                {
                    if (auto strong = weak.get())
                    {
                        if (isExternal || strong->m_useNativeMediaPlayer)
                        {
                            if (strong->m_useNativeMediaPlayer && strong->m_mediaPlayer)
                            {
                                strong->m_mediaPlayer.PlaybackSession().Position(
                                    winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(timeSec * 10000000.0) });
                                strong->UpdatePositionUi(timeSec, strong->m_durationSeconds);
                            }
                            else if (strong->m_backend)
                            {
                                strong->m_pendingSeekTarget = -1.0;
                                strong->m_backend->Seek(timeSec, true);
                                strong->UpdatePositionUi(timeSec, strong->m_durationSeconds);
                                strong->BeginPendingSeek(timeSec);
                            }
                        }
                        else if (strong->m_backend)
                        {
                            strong->m_backend->SelectChapter(idx);
                        }
                    }
                });
                target.Append(item);
            }
        };
        populateItems(ChaptersSubMenu().Items(), false);
        populateItems(DockChaptersSubMenu().Items(), false);
        populateItems(CurrentChapterMenuFlyout().Items(), true);
        m_lastActiveChapterIdx = -2;
        m_lastHoverChapterIdx = -2;
        RenderChapterMarkers();
        UpdateCurrentChapterLabel(m_lastPositionSeconds);
    }

    std::filesystem::path MainWindow::GetAiMediaCacheDirectory(std::wstring const& mediaPath)
    {
        wchar_t localApp[MAX_PATH]{};
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
        std::filesystem::path root = (n > 0 && n < MAX_PATH)
            ? (std::filesystem::path(localApp) / L"MpcWin11" / L"ai" / L"cache")
            : (std::filesystem::temp_directory_path() / L"MpcWin11" / L"ai" / L"cache");

        std::error_code ec;
        std::filesystem::path normPath = std::filesystem::weakly_canonical(mediaPath, ec);
        if (ec) normPath = mediaPath;
        std::wstring lower = normPath.wstring();
        for (auto& ch : lower) ch = static_cast<wchar_t>(towlower(ch));

        uint64_t fsize = 0;
        if (auto sz = std::filesystem::file_size(normPath, ec); !ec) fsize = sz;

        std::wstring keyW = lower + L"|" + std::to_wstring(fsize);
        int utf8Len = WideCharToMultiByte(CP_UTF8, 0, keyW.c_str(), static_cast<int>(keyW.size()), nullptr, 0, nullptr, nullptr);
        std::string keyUtf8;
        if (utf8Len > 0)
        {
            keyUtf8.resize(static_cast<size_t>(utf8Len));
            WideCharToMultiByte(CP_UTF8, 0, keyW.c_str(), static_cast<int>(keyW.size()), keyUtf8.data(), utf8Len, nullptr, nullptr);
        }

        uint64_t hash = 14695981039346656037ULL;
        for (unsigned char b : keyUtf8)
        {
            hash ^= static_cast<uint64_t>(b);
            hash *= 1099511628211ULL;
        }
        wchar_t hexBuf[17]{};
        swprintf_s(hexBuf, L"%016llx", static_cast<unsigned long long>(hash));
        return root / hexBuf;
    }

    void MainWindow::LoadSidecarChapters(std::wstring const& mediaPath)
    {
        std::error_code ec;
        std::filesystem::path base{ mediaPath };
        std::filesystem::path found;
        for (wchar_t const* suffix : { L".ai.chapters.txt", L".chapters.txt" })
        {
            std::filesystem::path cand = base.parent_path() / (base.stem().wstring() + suffix);
            if (std::filesystem::is_regular_file(cand, ec))
            {
                found = cand;
                break;
            }
        }
        if (found.empty())
        {
            std::filesystem::path cached = GetAiMediaCacheDirectory(mediaPath) / L"chapters.ai.txt";
            if (std::filesystem::is_regular_file(cached, ec))
            {
                found = cached;
            }
        }
        if (found.empty()) return;

        HANDLE h = CreateFileW(found.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER sz{};
        std::string raw;
        if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < 2 * 1024 * 1024)
        {
            raw.resize(static_cast<size_t>(sz.QuadPart));
            DWORD got = 0;
            ReadFile(h, raw.data(), static_cast<DWORD>(raw.size()), &got, nullptr);
            raw.resize(got);
        }
        CloseHandle(h);
        if (raw.empty()) return;

        int wn = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), static_cast<int>(raw.size()), nullptr, 0);
        if (wn <= 0) return;
        std::wstring text(static_cast<size_t>(wn), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), static_cast<int>(raw.size()), text.data(), wn);

        std::vector<::MpcWin11::Playback::ChapterInfo> parsed;
        size_t pos = 0;
        while (pos < text.size())
        {
            size_t nl = text.find(L'\n', pos);
            std::wstring line = (nl == std::wstring::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
            pos = (nl == std::wstring::npos) ? text.size() : nl + 1;
            while (!line.empty() && (line.back() == L'\r' || line.back() == L' ' || line.back() == L'\t')) line.pop_back();
            size_t start = 0;
            while (start < line.size() && (line[start] == L' ' || line[start] == L'\t' || line[start] == L'[')) ++start;
            if (start >= line.size()) continue;
            line = line.substr(start);

            int h1 = 0, m1 = 0, s1 = 0;
            int consumed = 0;
            bool ok = false;
            if (swscanf_s(line.c_str(), L"%d:%d:%d%n", &h1, &m1, &s1, &consumed) == 3)
            {
                ok = true;
            }
            else if (swscanf_s(line.c_str(), L"%d:%d%n", &m1, &s1, &consumed) == 2)
            {
                h1 = 0;
                ok = true;
            }
            if (!ok || consumed <= 0 || static_cast<size_t>(consumed) >= line.size()) continue;
            double tSec = static_cast<double>(h1 * 3600 + m1 * 60 + s1);
            std::wstring title = line.substr(static_cast<size_t>(consumed));
            while (!title.empty() && (title.front() == L']' || title.front() == L' ' || title.front() == L'\t' || title.front() == L'-' || title.front() == L'|'))
            {
                title.erase(title.begin());
            }
            if (!title.empty() && tSec >= 0.0)
            {
                ::MpcWin11::Playback::ChapterInfo ch{};
                ch.Index = static_cast<int32_t>(parsed.size());
                ch.TimeSeconds = tSec;
                ch.Title = std::move(title);
                ch.IsExternal = true;
                parsed.push_back(std::move(ch));
            }
        }
        if (!parsed.empty())
        {
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Info, "Chapters",
                L"Auto-loaded " + std::to_wstring(parsed.size()) + L" chapters from " + found.filename().wstring());
            UpdateChaptersUi(parsed);
        }
    }

    void MainWindow::RenderChapterMarkers()
    {
        auto canvas = ChapterMarkersCanvas();
        const double width = canvas.ActualWidth();
        if (m_chapters.empty() || m_durationSeconds <= 0.0 || width <= 4.0)
        {
            if (canvas.Children().Size() > 0) canvas.Children().Clear();
            m_lastMarkerRenderWidth = width;
            m_lastMarkerRenderDuration = m_durationSeconds;
            return;
        }
        if (std::abs(width - m_lastMarkerRenderWidth) < 0.5 &&
            std::abs(m_durationSeconds - m_lastMarkerRenderDuration) < 0.5 &&
            canvas.Children().Size() > 0)
        {
            return;
        }

        // Fast path: reposition existing ticks during window resize without reallocating XAML elements.
        uint32_t validCount = 0;
        for (auto const& ch : m_chapters)
        {
            if (ch.TimeSeconds > 0.5 && ch.TimeSeconds < m_durationSeconds - 0.5) ++validCount;
        }
        if (std::abs(m_durationSeconds - m_lastMarkerRenderDuration) < 0.5 &&
            canvas.Children().Size() == validCount)
        {
            uint32_t idx = 0;
            for (auto const& ch : m_chapters)
            {
                if (ch.TimeSeconds <= 0.5 || ch.TimeSeconds >= m_durationSeconds - 0.5) continue;
                const double ratio = std::clamp(ch.TimeSeconds / m_durationSeconds, 0.0, 1.0);
                Canvas::SetLeft(canvas.Children().GetAt(idx++), ratio * width - 1.0);
            }
            m_lastMarkerRenderWidth = width;
            UpdateChapterTickOcclusion(m_lastPositionSeconds);
            return;
        }

        canvas.Children().Clear();
        m_lastMarkerRenderWidth = width;
        m_lastMarkerRenderDuration = m_durationSeconds;

        Media::Brush tickBrush{ nullptr };
        if (auto obj = Application::Current().Resources().TryLookup(box_value(L"ControlStrongFillColorDefaultBrush")))
        {
            tickBrush = obj.try_as<Media::Brush>();
        }
        if (!tickBrush)
        {
            tickBrush = Media::SolidColorBrush(winrt::Windows::UI::ColorHelper::FromArgb(220, 255, 255, 255));
        }

        for (auto const& ch : m_chapters)
        {
            if (ch.TimeSeconds <= 0.5 || ch.TimeSeconds >= m_durationSeconds - 0.5)
            {
                continue;
            }
            const double ratio = std::clamp(ch.TimeSeconds / m_durationSeconds, 0.0, 1.0);
            Shapes::Rectangle tick;
            tick.Width(2.0);
            tick.Height(4.0);
            tick.RadiusX(0.5);
            tick.RadiusY(0.5);
            tick.Fill(tickBrush);
            tick.Opacity(0.75);
            tick.IsHitTestVisible(false);
            Canvas::SetLeft(tick, ratio * width - 1.0);
            Canvas::SetTop(tick, 4.0);
            canvas.Children().Append(tick);
        }
        UpdateChapterTickOcclusion(m_lastPositionSeconds);
    }

    void MainWindow::UpdateChapterTickOcclusion(double seconds)
    {
        auto canvas = ChapterMarkersCanvas();
        const double width = canvas.ActualWidth();
        if (width <= 8.0 || m_durationSeconds <= 0.0 || canvas.Children().Size() == 0)
        {
            return;
        }
        const double thumbX = std::clamp(seconds / m_durationSeconds, 0.0, 1.0) * width;
        constexpr double kThumbClearance = 13.0;
        auto children = canvas.Children();
        for (uint32_t i = 0; i < children.Size(); ++i)
        {
            auto el = children.GetAt(i);
            const double tickX = Canvas::GetLeft(el) + 1.0;
            const double dist = std::abs(tickX - thumbX);
            el.Opacity(dist <= kThumbClearance ? 0.0 : 0.75);
        }
    }

    void MainWindow::UpdateCurrentChapterLabel(double seconds)
    {
        if (m_chapters.empty())
        {
            if (m_lastActiveChapterIdx != -1)
            {
                m_lastActiveChapterIdx = -1;
                CurrentChapterButton().Visibility(Visibility::Collapsed);
                CurrentChapterText().Text(L"");
            }
            return;
        }
        int32_t activeIdx = -1;
        for (int32_t i = static_cast<int32_t>(m_chapters.size()) - 1; i >= 0; --i)
        {
            if (seconds + 0.25 >= m_chapters[static_cast<size_t>(i)].TimeSeconds)
            {
                activeIdx = i;
                break;
            }
        }
        if (activeIdx == m_lastActiveChapterIdx)
        {
            return;
        }
        m_lastActiveChapterIdx = activeIdx;
        if (activeIdx < 0)
        {
            // Keep the chapter picker button visible whenever chapters exist (e.g. during
            // intro/cold-open or if a keyframe seek lands slightly before the first chapter)
            // so the user can always jump to any chapter and the seekbar never jumps width.
            std::wstring fallback = ::MpcWin11::Core::L10n("chapters");
            CurrentChapterText().Text(hstring{ fallback });
            CurrentChapterButton().Visibility(Visibility::Visible);
            ToolTipService::SetToolTip(CurrentChapterButton(), box_value(hstring{ fallback }));
            auto items = CurrentChapterMenuFlyout().Items();
            for (uint32_t i = 0; i < items.Size(); ++i)
            {
                if (auto radio = items.GetAt(i).try_as<RadioMenuFlyoutItem>())
                {
                    radio.IsChecked(false);
                }
            }
        }
        else
        {
            auto const& active = m_chapters[static_cast<size_t>(activeIdx)].Title;
            CurrentChapterText().Text(hstring{ active });
            CurrentChapterButton().Visibility(Visibility::Visible);
            ToolTipService::SetToolTip(CurrentChapterButton(), box_value(hstring{ active }));
            auto items = CurrentChapterMenuFlyout().Items();
            for (uint32_t i = 0; i < items.Size(); ++i)
            {
                if (auto radio = items.GetAt(i).try_as<RadioMenuFlyoutItem>())
                {
                    radio.IsChecked(static_cast<int32_t>(i) == activeIdx);
                }
            }
        }
    }

    void MainWindow::LoadSidecarSkips(std::wstring const& mediaPath)
    {
        std::error_code ec;
        std::filesystem::path base{ mediaPath };
        std::filesystem::path found;
        std::filesystem::path beside = base.parent_path() / (base.stem().wstring() + L".ai.skips.txt");
        if (std::filesystem::is_regular_file(beside, ec))
        {
            found = beside;
        }
        else
        {
            std::filesystem::path cached = GetAiMediaCacheDirectory(mediaPath) / L"skips.ai.txt";
            if (std::filesystem::is_regular_file(cached, ec))
            {
                found = cached;
            }
        }
        if (found.empty()) return;

        HANDLE h = CreateFileW(found.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        LARGE_INTEGER sz{};
        std::string raw;
        if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < 512 * 1024)
        {
            raw.resize(static_cast<size_t>(sz.QuadPart));
            DWORD got = 0;
            ReadFile(h, raw.data(), static_cast<DWORD>(raw.size()), &got, nullptr);
            raw.resize(got);
        }
        CloseHandle(h);
        if (raw.empty()) return;

        std::vector<SkipSegment> parsed;
        size_t pos = 0;
        while (pos < raw.size())
        {
            size_t nl = raw.find('\n', pos);
            std::string line = (nl == std::string::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos);
            pos = (nl == std::string::npos) ? raw.size() : nl + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
            if (line.empty()) continue;

            std::istringstream iss(line);
            double st = 0.0;
            double en = 0.0;
            std::string kindA;
            if ((iss >> st >> en >> kindA) && std::isfinite(st) && std::isfinite(en) && st >= 0.0 && (en - st) >= 5.0)
            {
                std::wstring kindW;
                for (unsigned char ch : kindA) kindW.push_back(static_cast<wchar_t>(std::toupper(ch)));
                parsed.push_back(SkipSegment{ st, en, std::move(kindW) });
            }
        }
        if (!parsed.empty())
        {
            m_skipSegments = std::move(parsed);
            m_activeSkipIdx = -1;
            UpdateSkipButtonForPosition(m_lastPositionSeconds);
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Info, "Skips", L"Auto-loaded " + std::to_wstring(m_skipSegments.size()) + L" skip segments from " + found.filename().wstring());
        }
    }

    void MainWindow::UpdateSkipButtonForPosition(double seconds)
    {
        if (m_skipSegments.empty() || m_isClosing)
        {
            if (m_activeSkipIdx != -1)
            {
                m_activeSkipIdx = -1;
                SkipSegmentButton().Visibility(Visibility::Collapsed);
            }
            return;
        }
        int32_t foundIdx = -1;
        for (int32_t i = 0; i < static_cast<int32_t>(m_skipSegments.size()); ++i)
        {
            auto const& seg = m_skipSegments[static_cast<size_t>(i)];
            if (seconds >= seg.StartSeconds && seconds < seg.EndSeconds - 1.5)
            {
                foundIdx = i;
                break;
            }
        }
        if (foundIdx == m_activeSkipIdx)
        {
            return;
        }
        m_activeSkipIdx = foundIdx;
        if (foundIdx < 0)
        {
            SkipSegmentButton().Visibility(Visibility::Collapsed);
            return;
        }
        auto const& seg = m_skipSegments[static_cast<size_t>(foundIdx)];
        auto const& st = m_settingsStore.Data();
        const bool shouldAutoSkip =
            (seg.Kind == L"INTRO" && st.AiAutoSkipIntro) ||
            (seg.Kind == L"SPONSOR" && st.AiAutoSkipSponsor) ||
            (seg.Kind == L"OUTRO" && st.AiAutoSkipOutro) ||
            (seg.Kind == L"RECAP" && st.AiAutoSkipRecap);

        const char* key = "skip_intro";
        if (seg.Kind == L"SPONSOR") key = "skip_sponsor";
        else if (seg.Kind == L"OUTRO") key = "skip_outro";
        else if (seg.Kind == L"RECAP") key = "skip_recap";

        if (shouldAutoSkip && m_lastAutoSkippedIdx != foundIdx && !m_isSeekDragging)
        {
            m_lastAutoSkippedIdx = foundIdx;
            m_activeSkipIdx = -1;
            SkipSegmentButton().Visibility(Visibility::Collapsed);
            const double target = seg.EndSeconds;
            if (m_useNativeMediaPlayer && m_mediaPlayer)
            {
                m_mediaPlayer.PlaybackSession().Position(
                    winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(target * 10000000.0) });
            }
            else if (m_backend)
            {
                m_backend->Seek(target, !st.FastSeekKeyframes);
                BeginPendingSeek(target);
            }
            m_lastPositionSeconds = target;
            ShowInfoBar(InfoBarSeverity::Informational,
                hstring{ ::MpcWin11::Core::L10n("auto_skipped_title") },
                hstring{ ::MpcWin11::Core::L10n(key) });
            return;
        }

        SkipSegmentText().Text(hstring{ ::MpcWin11::Core::L10n(key) });

        double dockH = TransportDock().ActualHeight();
        double dockBottom = TransportDock().Margin().Bottom;
        double hMargin = TransportDock().Margin().Right;
        double bottomOffset = (dockH > 10.0 ? dockH : 52.0) + dockBottom + 10.0;
        SkipSegmentButton().Margin(Thickness{ 0.0, 0.0, hMargin, bottomOffset });
        SkipSegmentButton().Visibility(Visibility::Visible);
    }

    void MainWindow::SkipSegment_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_activeSkipIdx < 0 || static_cast<size_t>(m_activeSkipIdx) >= m_skipSegments.size())
        {
            return;
        }
        const double target = m_skipSegments[static_cast<size_t>(m_activeSkipIdx)].EndSeconds;
        m_activeSkipIdx = -1;
        SkipSegmentButton().Visibility(Visibility::Collapsed);
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.PlaybackSession().Position(
                winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(target * 10000000.0) });
        }
        else if (m_backend)
        {
            m_backend->Seek(target, !m_settingsStore.Data().FastSeekKeyframes);
            BeginPendingSeek(target);
        }
        m_lastPositionSeconds = target;
        UpdatePositionUi(target, m_durationSeconds);
        ResetAutoHideTimer();
    }

    void MainWindow::SeekBarContainer_SizeChanged(IInspectable const&, SizeChangedEventArgs const&)
    {
        RenderChapterMarkers();
    }

    void MainWindow::UpdateAudioDevicesUi(std::vector<::MpcWin11::Playback::AudioDeviceInfo> const& devices)
    {
        m_audioDevices = devices;
        auto menu = DockAudioDeviceSubMenu();
        menu.Items().Clear();
        if (devices.empty())
        {
            MenuFlyoutItem emptyItem;
            emptyItem.Text(hstring{ ::MpcWin11::Core::L10n("mw_default_device") });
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
                    strong->m_settingsStore.Data().AudioOutputDevice = devName;
                    strong->m_settingsStore.Save();
                    if (strong->m_backend) strong->m_backend->SelectAudioDevice(devName);
                }
            });
            menu.Items().Append(item);
        }
    }

    void MainWindow::SeekSlider_PointerCaptureLost(IInspectable const&, PointerRoutedEventArgs const&)
    {
        CompleteSeekDrag();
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
        int32_t hoverSecInt = static_cast<int32_t>(hoverSec);

        int32_t chIdx = -1;
        for (int32_t i = static_cast<int32_t>(m_chapters.size()) - 1; i >= 0; --i)
        {
            if (hoverSec >= m_chapters[static_cast<size_t>(i)].TimeSeconds)
            {
                chIdx = i;
                break;
            }
        }
        if (hoverSecInt != m_lastHoverSec || chIdx != m_lastHoverChapterIdx)
        {
            m_lastHoverSec = hoverSecInt;
            m_lastHoverChapterIdx = chIdx;
            std::wstring label = FormatTime(hoverSec, m_durationSeconds >= 3600.0);
            if (chIdx >= 0)
            {
                label += L"  " + m_chapters[static_cast<size_t>(chIdx)].Title;
            }
            SeekHoverText().Text(hstring{ label });
        }

        auto ptInRoot = e.GetCurrentPoint(RootGrid()).Position();
        double rootW = RootGrid().ActualWidth();
        double cardW = SeekHoverCard().ActualWidth();
        if (cardW <= 0.0) cardW = 180.0;
        double left = static_cast<double>(ptInRoot.X) - cardW * 0.5;
        if (left < 16.0) left = 16.0;
        if (rootW > cardW + 16.0 && left > rootW - cardW - 16.0) left = rootW - cardW - 16.0;
        double dockH = TransportDock().ActualHeight();
        double dockBottom = TransportDock().Margin().Bottom;
        double bottomOffset = (dockH > 0.0 ? dockH : 46.0) + dockBottom + 8.0;
        if (std::abs(left - m_lastHoverLeft) >= 1.0 || std::abs(bottomOffset - m_lastHoverBottom) >= 1.0)
        {
            m_lastHoverLeft = left;
            m_lastHoverBottom = bottomOffset;
            SeekHoverCard().Margin(Thickness{ left, 0.0, 0.0, bottomOffset });
        }
        if (SeekHoverCard().Visibility() != Visibility::Visible)
        {
            SeekHoverCard().Visibility(Visibility::Visible);
        }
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

    void MainWindow::RootGrid_SizeChanged(IInspectable const&, SizeChangedEventArgs const&)
    {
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
                if (auto file = item.try_as<winrt::Windows::Storage::StorageFile>())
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
                    for (size_t i = 0; i < paths.size(); ++i)
                    {
                        if (i == 0)
                        {
                            strong->OpenMediaUri(paths[i], true);
                        }
                        else
                        {
                            strong->m_playlistManager.Add(paths[i]);
                        }
                    }
                });
            }
        });
    }

    void MainWindow::RootGrid_PointerMoved(IInspectable const&, PointerRoutedEventArgs const&)
    {
        POINT pt{};
        if (GetCursorPos(&pt))
        {
            if (pt.x == m_lastCursorPos.x && pt.y == m_lastCursorPos.y)
            {
                return;
            }
            m_lastCursorPos = pt;
        }
        ResetAutoHideTimer();
    }

    void MainWindow::RootGrid_KeyDown(IInspectable const&, KeyRoutedEventArgs const& e)
    {
        if (e.OriginalSource().try_as<TextBox>())
        {
            return;
        }
        // Wake floating dock and cursor on keyboard navigation (Tab/arrows/shortcuts) for accessibility
        ResetAutoHideTimer();

        using winrt::Windows::System::VirtualKey;
        const bool ctrl = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Control) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        const bool shift = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Shift) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        const bool alt = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Menu) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;

        const double seekStep = static_cast<double>(m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5);
        const double volStep = static_cast<double>(m_settingsStore.Data().VolumeStep > 0 ? m_settingsStore.Data().VolumeStep : 5);

        const double seekStepSmall = static_cast<double>(m_settingsStore.Data().SeekStepSmallSeconds > 0 ? m_settingsStore.Data().SeekStepSmallSeconds : 1);
        const double seekStepLarge = static_cast<double>(m_settingsStore.Data().SeekStepLargeSeconds > 0 ? m_settingsStore.Data().SeekStepLargeSeconds : 30);
        const double speedStep = (m_settingsStore.Data().SpeedStep >= 0.05 && m_settingsStore.Data().SpeedStep <= 1.0) ? m_settingsStore.Data().SpeedStep : 0.25;

        // Live CommandDispatcher routing (honors user HotkeyOverrides from Settings -> Input)
        std::wstring combo = FormatKeyCombo(e.Key(), ctrl, shift, alt);
        if (!combo.empty())
        {
            if (m_commandDispatcher.ExecuteByHotkey(combo))
            {
                e.Handled(true);
                return;
            }
            // Do not fall through into legacy hardcoded switch when a CommandDispatcher default was cleared/remapped.
            if (m_commandDispatcher.IsDefaultHotkey(combo))
            {
                e.Handled(true);
                return;
            }
        }

        switch (e.Key())
        {
        case VirtualKey::Space:
            if (!ctrl && !alt)
            {
                PlayPause_Click(nullptr, nullptr);
                ResetAutoHideTimer();
                e.Handled(true);
            }
            break;
        case VirtualKey::Enter:
            if (alt)
            {
                ToggleFullscreen_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::F:
            if (!ctrl && !alt)
            {
                ToggleFullscreen_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::Escape:
            if (m_isFullscreen)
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
            if (ctrl && shift) OpenFolder_Click(nullptr, nullptr);
            else if (ctrl) OpenFile_Click(nullptr, nullptr);
            else if (!alt) OpenSettings_Click(nullptr, nullptr);
            e.Handled(true);
            break;
        case VirtualKey::Q:
            if (ctrl)
            {
                OpenUrl_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::S:
            if (ctrl && shift)
            {
                AiPipeline_Click(nullptr, nullptr);
                e.Handled(true);
            }
            else if (ctrl)
            {
                Stop_Click(nullptr, nullptr);
                e.Handled(true);
            }
            else if (!alt)
            {
                if (m_backend) m_backend->CycleTrack(L"sub");
                e.Handled(true);
            }
            break;
        case VirtualKey::L:
            if (ctrl)
            {
                LoadSubtitle_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::G:
            if (ctrl)
            {
                GoToTime_Click(nullptr, nullptr);
                e.Handled(true);
            }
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
            if (ctrl)
            {
                ToggleDisplayStats_Click(nullptr, nullptr);
                e.Handled(true);
            }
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
                ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_rotate") }, hstring{ std::to_wstring(m_videoRotate) + ::MpcWin11::Core::L10n("mw_deg_suffix") });
                e.Handled(true);
            }
            else if (ctrl)
            {
                m_videoZoom = 0.0;
                m_videoRotate = 0;
                SetPlaybackRate(1.0);
                if (m_backend)
                {
                    m_backend->SetVideoZoom(0.0);
                    m_backend->SetVideoRotate(0);
                    m_backend->SetAspectRatio(L"");
                    m_backend->ClearAbLoop();
                }
                ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_status_reset_title") }, hstring{ ::MpcWin11::Core::L10n("mw_status_reset_msg") });
                e.Handled(true);
            }
            break;
        case VirtualKey::F1:
            m_settingsStore.Data().SubtitleDelayMs -= 100;
            if (m_backend) m_backend->SetSubtitleDelayMs(m_settingsStore.Data().SubtitleDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_subtitle_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().SubtitleDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
            e.Handled(true);
            break;
        case VirtualKey::F2:
            m_settingsStore.Data().SubtitleDelayMs += 100;
            if (m_backend) m_backend->SetSubtitleDelayMs(m_settingsStore.Data().SubtitleDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_subtitle_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().SubtitleDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
            e.Handled(true);
            break;
        case VirtualKey::Add:
            m_settingsStore.Data().AudioDelayMs += 50;
            if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_audio_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().AudioDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
            e.Handled(true);
            break;
        case VirtualKey::Subtract:
            m_settingsStore.Data().AudioDelayMs -= 50;
            if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_audio_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().AudioDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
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
            if (ctrl)
            {
                ToggleOnTopItem().IsChecked(!ToggleOnTopItem().IsChecked());
                ToggleOnTop_Click(nullptr, nullptr);
                e.Handled(true);
            }
            else if (!alt)
            {
                if (m_backend) m_backend->CycleTrack(L"audio");
                e.Handled(true);
            }
            break;
        case VirtualKey::Left:
            if (ctrl && shift) SeekByDelta(-seekStepLarge);
            else if (ctrl) StepBackward_Click(nullptr, nullptr);
            else SeekByDelta(shift ? -seekStepSmall : -seekStep);
            e.Handled(true);
            break;
        case VirtualKey::Right:
            if (ctrl && shift) SeekByDelta(seekStepLarge);
            else if (ctrl) StepForward_Click(nullptr, nullptr);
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
            Previous_Click(nullptr, nullptr);
            e.Handled(true);
            break;
        case VirtualKey::PageDown:
            Next_Click(nullptr, nullptr);
            e.Handled(true);
            break;
        case VirtualKey::Number0:
            if (ctrl)
            {
                ToggleMenuBar_Click(nullptr, nullptr);
                e.Handled(true);
            }
            break;
        case VirtualKey::Number7:
            if (ctrl)
            {
                TogglePlaylist_Click(nullptr, nullptr);
                e.Handled(true);
            }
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
                ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_audio_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().AudioDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
                e.Handled(true);
            }
            else if (vk == VK_OEM_MINUS && !ctrl)
            {
                m_settingsStore.Data().AudioDelayMs -= 50;
                if (m_backend) m_backend->SetAudioDelayMs(m_settingsStore.Data().AudioDelayMs);
                ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_audio_delay") }, hstring{ std::to_wstring(m_settingsStore.Data().AudioDelayMs) + ::MpcWin11::Core::L10n("mw_ms_suffix") });
                e.Handled(true);
            }
            break;
        }
        }
    }

    void MainWindow::VideoViewportGrid_Tapped(IInspectable const&, TappedRoutedEventArgs const& e)
    {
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

    void MainWindow::VideoViewportGrid_PointerPressed(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        auto props = e.GetCurrentPoint(VideoViewportGrid()).Properties();
        if (props.IsMiddleButtonPressed())
        {
            switch (m_settingsStore.Data().MiddleClickAction)
            {
            case 1: ToggleFullscreen_Click(nullptr, nullptr); e.Handled(true); break;
            case 2: Mute_Click(nullptr, nullptr); e.Handled(true); break;
            case 3: PlayPause_Click(nullptr, nullptr); e.Handled(true); break;
            default: break;
            }
        }
        else if (props.IsXButton1Pressed())
        {
            const double seekStep = static_cast<double>(m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5);
            const double speedStep = (m_settingsStore.Data().SpeedStep >= 0.05) ? m_settingsStore.Data().SpeedStep : 0.25;
            switch (m_settingsStore.Data().MouseX1Action)
            {
            case 1: SeekByDelta(-seekStep); e.Handled(true); break;
            case 2: Previous_Click(nullptr, nullptr); e.Handled(true); break;
            case 3: SetPlaybackRate(m_playbackRate - speedStep); e.Handled(true); break;
            case 4: Mute_Click(nullptr, nullptr); e.Handled(true); break;
            case 5: PlayPause_Click(nullptr, nullptr); e.Handled(true); break;
            default: break;
            }
        }
        else if (props.IsXButton2Pressed())
        {
            const double seekStep = static_cast<double>(m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5);
            const double speedStep = (m_settingsStore.Data().SpeedStep >= 0.05) ? m_settingsStore.Data().SpeedStep : 0.25;
            switch (m_settingsStore.Data().MouseX2Action)
            {
            case 1: SeekByDelta(seekStep); e.Handled(true); break;
            case 2: Next_Click(nullptr, nullptr); e.Handled(true); break;
            case 3: SetPlaybackRate(m_playbackRate + speedStep); e.Handled(true); break;
            case 4: ToggleFullscreen_Click(nullptr, nullptr); e.Handled(true); break;
            case 5: PlayPause_Click(nullptr, nullptr); e.Handled(true); break;
            default: break;
            }
        }
    }

    void MainWindow::VideoViewportGrid_PointerWheelChanged(IInspectable const&, PointerRoutedEventArgs const& e)
    {
        auto props = e.GetCurrentPoint(VideoViewportGrid()).Properties();
        int32_t delta = props.MouseWheelDelta();
        if (delta == 0) return;

        using winrt::Windows::System::VirtualKey;
        const bool ctrl = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Control) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        const bool shift = (winrt::Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(VirtualKey::Shift) & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        int32_t action = m_settingsStore.Data().WheelAction;
        bool allowSpeed = false;
        if (shift)
        {
            action = m_settingsStore.Data().ShiftWheelAction;
            allowSpeed = true;
        }
        else if (ctrl)
        {
            action = m_settingsStore.Data().CtrlWheelAction;
            allowSpeed = true;
        }
        if (action == 1)
        {
            const double seekStep = static_cast<double>(m_settingsStore.Data().SeekStepSeconds > 0 ? m_settingsStore.Data().SeekStepSeconds : 5);
            SeekByDelta(delta > 0 ? seekStep : -seekStep);
        }
        else if ((action == 2 && allowSpeed) || (action == 2 && shift))
        {
            const double speedStep = (m_settingsStore.Data().SpeedStep >= 0.05) ? m_settingsStore.Data().SpeedStep : 0.25;
            SetPlaybackRate(m_playbackRate + (delta > 0 ? speedStep : -speedStep));
        }
        else if (action == 3 || (action == 2 && !allowSpeed))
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
        for (auto const* ext : {
            L".mkv", L".mp4", L".m4v", L".avi", L".webm", L".mov", L".wmv", L".asf",
            L".flv", L".f4v", L".mpg", L".mpeg", L".m2v", L".ts", L".m2ts", L".mts",
            L".vob", L".ogv", L".3gp", L".3g2",
            L".mp3", L".flac", L".wav", L".aac", L".m4a", L".ogg", L".opus", L".wma",
            L".ac3", L".dts", L".mka",
            L".m3u", L".m3u8", L".pls", L".xspf", L".mpcpl", L"*" })
        {
            picker.FileTypeFilter().Append(ext);
        }

        auto op = picker.PickSingleFileAsync();
        auto weak = get_weak();
        op.Completed([weak, dispatcher = DispatcherQueue()](auto const& asyncOp, auto const& status)
        {
            if (status == winrt::Windows::Foundation::AsyncStatus::Completed)
            {
                if (auto file = asyncOp.GetResults())
                {
                    std::wstring path{ file.Path().c_str() };
                    dispatcher.TryEnqueue([weak, path]()
                    {
                        if (auto strong = weak.get())
                        {
                            std::filesystem::path p(path);
                            strong->m_settingsStore.Data().LastOpenDirectory = p.parent_path().wstring();
                            strong->OpenMediaUri(path, true);
                        }
                    });
                }
            }
        });
    }

    void MainWindow::OpenUrl_Click(IInspectable const&, RoutedEventArgs const&)
    {
        TextBox urlBox;
        urlBox.PlaceholderText(L"https://...");
        urlBox.Text(hstring{ m_currentMediaPath });

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("mw_open_url_title") }));
        dialog.Content(urlBox);
        dialog.PrimaryButtonText(hstring{ ::MpcWin11::Core::L10n("mw_open_btn") });
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("cancel") });
        dialog.DefaultButton(ContentDialogButton::Primary);

        auto weak = get_weak();
        dialog.PrimaryButtonClick([weak, urlBox](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
        {
            if (auto strong = weak.get())
            {
                std::wstring url{ urlBox.Text().c_str() };
                if (!url.empty())
                {
                    strong->OpenMediaUri(url, true);
                }
            }
        });

        ShowContentDialogSafe(dialog);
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
                        std::error_code ec;
                        for (auto const& entry : std::filesystem::directory_iterator(folderPath, ec))
                        {
                            if (!entry.is_regular_file())
                            {
                                continue;
                            }
                            auto ext = entry.path().extension().wstring();
                            if (IsSupportedMediaExtension(ext))
                            {
                                strong->m_playlistManager.Add(entry.path().wstring());
                            }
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
        if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && m_hasPlaybackPosition)
        {
            m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
            m_settingsStore.SavePositions();
        }
        m_currentMediaPath.clear();
        m_lastPositionSeconds = 0.0;
        m_durationSeconds = 0.0;
        m_videoWidth = 0;
        m_videoHeight = 0;
        m_autoFittedForCurrentMedia = false;
        m_lastFittedAspect = 0.0;
        m_skipSegments.clear();
        m_activeSkipIdx = -1;
        m_lastAutoSkippedIdx = -1;
        SkipSegmentButton().Visibility(Visibility::Collapsed);
        m_hasPlaybackPosition = false;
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

    std::wstring MainWindow::BuildScreenshotPath() const
    {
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
        std::wstring tpl = m_settingsStore.Data().ScreenshotTemplate.empty() ? L"MPC-HC_%Y%m%d_%H%M%S" : m_settingsStore.Data().ScreenshotTemplate;

        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::wstring baseName = L"media";
        if (!m_currentMediaPath.empty() && m_currentMediaPath.find(L"://") == std::wstring::npos)
        {
            baseName = std::filesystem::path(m_currentMediaPath).stem().wstring();
            if (baseName.empty()) baseName = L"media";
        }
        int totalSec = static_cast<int>(std::max(0.0, m_lastPositionSeconds));
        wchar_t posBuf[32] = {};
        swprintf_s(posBuf, L"%02d-%02d-%02d", totalSec / 3600, (totalSec % 3600) / 60, totalSec % 60);
        wchar_t seqBuf[16] = {};
        swprintf_s(seqBuf, L"%03u", ++m_screenshotSeq);
        auto fmt2 = [](WORD v) { wchar_t b[8] = {}; swprintf_s(b, L"%02u", v); return std::wstring(b); };
        auto fmt4 = [](WORD v) { wchar_t b[12] = {}; swprintf_s(b, L"%04u", v); return std::wstring(b); };

        std::wstring rendered;
        for (size_t i = 0; i < tpl.size(); ++i)
        {
            if (tpl[i] == L'%' && i + 1 < tpl.size())
            {
                wchar_t tok = tpl[++i];
                switch (tok)
                {
                case L'F': rendered += baseName; break;
                case L'Y': rendered += fmt4(st.wYear); break;
                case L'm': rendered += fmt2(st.wMonth); break;
                case L'd': rendered += fmt2(st.wDay); break;
                case L'H': rendered += fmt2(st.wHour); break;
                case L'M': rendered += fmt2(st.wMinute); break;
                case L'S': rendered += fmt2(st.wSecond); break;
                case L'P': rendered += posBuf; break;
                case L'n': rendered += seqBuf; break;
                case L'%': rendered.push_back(L'%'); break;
                default: rendered.push_back(L'%'); rendered.push_back(tok); break;
                }
            }
            else
            {
                rendered.push_back(tpl[i]);
            }
        }
        for (wchar_t& ch : rendered)
        {
            if (ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' || ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*')
                ch = L'_';
        }
        if (rendered.empty()) rendered = L"MPC-HC_screenshot";
        return outDir + L"\\" + rendered + L"." + ext;
    }

    void MainWindow::SaveImage_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_useNativeMediaPlayer || !m_backend)
        {
            ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_snapshot") }, hstring{ ::MpcWin11::Core::L10n("mw_snapshot_msg") });
            return;
        }
        std::wstring fullPath = BuildScreenshotPath();
        if (m_backend->TakeScreenshot(fullPath))
        {
            ShowInfoBar(InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("mw_screenshot_saved") }, hstring{ fullPath });
        }
        else
        {
            ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_screenshot_failed") }, hstring{ ::MpcWin11::Core::L10n("mw_screenshot_failed_msg") });
        }
    }

    void MainWindow::GoToTime_Click(IInspectable const&, RoutedEventArgs const&)
    {
        TextBox timeBox;
        timeBox.PlaceholderText(hstring{ ::MpcWin11::Core::L10n("mw_goto_placeholder") });
        timeBox.Text(hstring{ FormatTime(m_lastPositionSeconds, m_durationSeconds >= 3600.0) });

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("mw_goto_title") }));
        dialog.Content(timeBox);
        dialog.PrimaryButtonText(hstring{ ::MpcWin11::Core::L10n("mw_go_btn") });
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("cancel") });
        dialog.DefaultButton(ContentDialogButton::Primary);

        auto weak = get_weak();
        dialog.PrimaryButtonClick([weak, timeBox](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
        {
            auto strong = weak.get();
            if (!strong) return;
            std::wstring raw{ timeBox.Text().c_str() };
            double target = -1.0;
            {
                // Parse ss / m:ss / h:mm:ss without scanf integer overflow.
                std::vector<std::wstring> parts;
                size_t pstart = 0;
                while (pstart <= raw.size())
                {
                    size_t colon = raw.find(L':', pstart);
                    if (colon == std::wstring::npos) { parts.push_back(raw.substr(pstart)); break; }
                    parts.push_back(raw.substr(pstart, colon - pstart));
                    pstart = colon + 1;
                }
                auto trimPart = [](std::wstring const& s) {
                    size_t b = s.find_first_not_of(L" \t\r\n");
                    if (b == std::wstring::npos) return std::wstring{};
                    size_t e = s.find_last_not_of(L" \t\r\n");
                    return s.substr(b, e - b + 1);
                };
                auto parseInt = [](std::wstring const& s, long long& out) {
                    if (s.empty()) return false;
                    wchar_t* end = nullptr;
                    errno = 0;
                    long long v = std::wcstoll(s.c_str(), &end, 10);
                    if (errno == ERANGE || end == s.c_str() || *end != L'\0') return false;
                    out = v;
                    return true;
                };
                auto parseSec = [](std::wstring const& s, double& out) {
                    if (s.empty()) return false;
                    wchar_t* end = nullptr;
                    errno = 0;
                    double v = std::wcstod(s.c_str(), &end);
                    if (errno == ERANGE || end == s.c_str() || *end != L'\0' || !std::isfinite(v)) return false;
                    out = v;
                    return true;
                };
                if (parts.size() == 1)
                {
                    double sec = 0.0;
                    if (parseSec(trimPart(parts[0]), sec)) target = sec;
                }
                else if (parts.size() == 2)
                {
                    long long mm = 0;
                    double sec = 0.0;
                    if (parseInt(trimPart(parts[0]), mm) && parseSec(trimPart(parts[1]), sec)) target = static_cast<double>(mm) * 60.0 + sec;
                }
                else if (parts.size() == 3)
                {
                    long long hh = 0, mm = 0;
                    double sec = 0.0;
                    if (parseInt(trimPart(parts[0]), hh) && parseInt(trimPart(parts[1]), mm) && parseSec(trimPart(parts[2]), sec)) target = static_cast<double>(hh) * 3600.0 + static_cast<double>(mm) * 60.0 + sec;
                }
            }
            if (target >= 0.0 && std::isfinite(target))
            {
                if (strong->m_durationSeconds > 0.0 && target > strong->m_durationSeconds)
                {
                    target = strong->m_durationSeconds;
                }
                const double maxSec = 9.0e11; // keeps target*1e7 ticks below int64 max
                if (target > maxSec) target = maxSec;
                if (strong->m_useNativeMediaPlayer && strong->m_mediaPlayer)
                {
                    strong->m_mediaPlayer.PlaybackSession().Position(
                        winrt::Windows::Foundation::TimeSpan{ static_cast<int64_t>(target * 10000000.0) });
                    strong->UpdatePositionUi(target, strong->m_durationSeconds);
                }
                else if (strong->m_backend)
                {
                    strong->m_backend->Seek(target, true);
                    strong->UpdatePositionUi(target, strong->m_durationSeconds);
                    strong->BeginPendingSeek(target);
                }
            }
        });
        ShowContentDialogSafe(dialog);
    }

    void MainWindow::AspectRatio_Click(IInspectable const& sender, RoutedEventArgs const&)
    {
        if (auto item = sender.try_as<RadioMenuFlyoutItem>())
        {
            if (auto tag = item.Tag().try_as<hstring>())
            {
                m_currentAspectRatio = tag->c_str();
                if (m_backend)
                {
                    m_backend->SetAspectRatio(m_currentAspectRatio);
                }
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

        auto makeSlider = [&](const wchar_t* header, int32_t initialVal) -> Slider
        {
            Slider s;
            s.Header(box_value(header));
            s.Minimum(-100);
            s.Maximum(100);
            s.Value(static_cast<double>(initialVal));
            s.StepFrequency(1);
            panel.Children().Append(s);
            return s;
        };

        Slider bri = makeSlider(hstring{ ::MpcWin11::Core::L10n("set_brightness") }.c_str(), m_colorBrightness);
        Slider con = makeSlider(hstring{ ::MpcWin11::Core::L10n("set_contrast") }.c_str(), m_colorContrast);
        Slider sat = makeSlider(hstring{ ::MpcWin11::Core::L10n("set_saturation") }.c_str(), m_colorSaturation);
        Slider gam = makeSlider(hstring{ ::MpcWin11::Core::L10n("set_gamma") }.c_str(), m_colorGamma);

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
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("mw_color_dialog_title") }));
        dialog.Content(panel);
        dialog.PrimaryButtonText(hstring{ ::MpcWin11::Core::L10n("mw_reset_btn") });
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("close") });
        dialog.PrimaryButtonClick([weak, bri, con, sat, gam](ContentDialog const&, ContentDialogButtonClickEventArgs const& args)
        {
            args.Cancel(true);
            bri.Value(0);
            con.Value(0);
            sat.Value(0);
            gam.Value(0);
        });
        ShowContentDialogSafe(dialog);
    }

    void MainWindow::AbLoopSetA_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_abLoopA = m_lastPositionSeconds;
        if (m_backend) m_backend->SetAbLoop(m_abLoopA, m_abLoopB);
        ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_ab_loop_title") }, hstring{ ::MpcWin11::Core::L10n("mw_ab_point_a") + FormatTime(m_abLoopA) });
    }

    void MainWindow::AbLoopSetB_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_abLoopB = m_lastPositionSeconds;
        if (m_backend) m_backend->SetAbLoop(m_abLoopA, m_abLoopB);
        ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_ab_loop_title") }, hstring{ ::MpcWin11::Core::L10n("mw_ab_loop_active") + FormatTime(m_abLoopA >= 0 ? m_abLoopA : 0.0) + L" -> " + FormatTime(m_abLoopB) });
    }

    void MainWindow::AbLoopClear_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_abLoopA = -1.0;
        m_abLoopB = -1.0;
        if (m_backend) m_backend->ClearAbLoop();
        ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("mw_ab_loop_title") }, hstring{ ::MpcWin11::Core::L10n("mw_ab_loop_cleared") });
    }

    void MainWindow::ToggleDisplayStats_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_statsMode = (m_statsMode + 1) % 3;
        if (m_statsMode == 0)
        {
            if (m_backend) m_backend->SetStatsOverlayEnabled(false, false);
            StatsOverlayCard().Visibility(Visibility::Collapsed);
            if (m_statsTimer) m_statsTimer.Stop();
            return;
        }

        if (m_backend) m_backend->SetStatsOverlayEnabled(true, m_statsMode == 2);
        std::wstring text = m_backend
            ? m_backend->GetDisplayStatsOverlay(m_statsMode == 2)
            : ::MpcWin11::Core::L10n("mw_stats_mf_active");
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
                            : ::MpcWin11::Core::L10n("mw_stats_mf_active");
                        strong->StatsOverlayText().Text(hstring{ t });
                    }
                }
            });
        }
        m_statsTimer.Start();
    }

    void MainWindow::ToggleVsr_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool next = !m_settingsStore.Data().EnableNvidiaVsr;
        m_settingsStore.Data().EnableNvidiaVsr = next;
        m_settingsStore.Save();
        if (m_backend)
        {
            m_backend->SetNvidiaVsrEnabled(next);
        }
        ShowInfoBar(
            next ? InfoBarSeverity::Success : InfoBarSeverity::Informational,
            hstring{ ::MpcWin11::Core::L10n("mw_vsr_title") },
            next ? hstring{ ::MpcWin11::Core::L10n("mw_vsr_enabled") } : hstring{ ::MpcWin11::Core::L10n("mw_vsr_disabled") });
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
        CtxPlayPauseItem().Text(hstring{ L10n("play_pause") });
        CtxStopItem().Text(hstring{ L10n("stop") });
        CtxOpenFileItem().Text(hstring{ L10n("open_file") });
        CtxOpenUrlItem().Text(hstring{ L10n("open_url") });
        CtxMenuBarItem().Text(hstring{ L10n("menu_bar") });
        CtxFullscreenItem().Text(hstring{ L10n("fullscreen") });
        CtxPlaylistItem().Text(hstring{ L10n("playlist") });
        CtxMediaInfoItem().Text(hstring{ L10n("media_info") });
        CtxOptionsItem().Text(hstring{ L10n("mw_options") });
        PlaylistPlayItem().Text(hstring{ L10n("mw_play") });
        PlaylistRemoveItem().Text(hstring{ L10n("mw_remove") });
        PlaylistClearItem().Text(hstring{ L10n("mw_clear_playlist") });
        MenuFileBar().Title(hstring{ L10n("mw_menu_file") });
        MenuViewBar().Title(hstring{ L10n("mw_menu_view") });
        MenuPlayBar().Title(hstring{ L10n("mw_menu_play") });
        MenuNavigateBar().Title(hstring{ L10n("mw_menu_navigate") });
        MenuHelpBar().Title(hstring{ L10n("mw_menu_help") });
        MenuQuickOpenItem().Text(hstring{ L10n("mw_quick_open") });
        MenuOpenFileUrlItem().Text(hstring{ L10n("mw_open_file_url") });
        MenuOpenDirItem().Text(hstring{ L10n("mw_open_directory") });
        MenuCloseItem().Text(hstring{ L10n("close") });
        MenuSaveImageItem().Text(hstring{ L10n("mw_save_image") });
        MenuMediaInfoItem().Text(hstring{ L10n("media_info") });
        MenuExitItem().Text(hstring{ L10n("mw_exit") });
        ToggleCaptionMenuItem().Text(hstring{ L10n("mw_caption_menu") });
        ToggleSeekBarItem().Text(hstring{ L10n("mw_seek_bar") });
        ToggleControlsItem().Text(hstring{ L10n("mw_controls") });
        TogglePlaylistItem().Text(hstring{ L10n("playlist") });
        ToggleFullscreenItem().Text(hstring{ L10n("fullscreen") });
        ToggleOnTopItem().Text(hstring{ L10n("set_always_on_top") });
        MenuDisplayStatsItem().Text(hstring{ L10n("display_stats") });
        MenuOptionsItem().Text(hstring{ L10n("mw_options") });
        MenuPlayPauseItem().Text(hstring{ L10n("play_pause") });
        MenuStopItem().Text(hstring{ L10n("stop") });
        MenuPreviousItem().Text(hstring{ L10n("previous") });
        MenuNextItem().Text(hstring{ L10n("next") });
        MenuPlaybackRateSub().Text(hstring{ L10n("mw_playback_rate") });
        MenuRateNormalItem().Text(hstring{ L10n("mw_rate_normal") });
        MenuRepeatSub().Text(hstring{ L10n("mw_repeat_sub") });
        MenuRepeatOffItem().Text(hstring{ L10n("set_opt_off") });
        MenuRepeatOneItem().Text(hstring{ L10n("set_opt_repeat_one") });
        MenuRepeatAllItem().Text(hstring{ L10n("set_opt_repeat_all") });
        MenuMuteItem().Text(hstring{ L10n("mute") });
        MenuStepBackItem().Text(hstring{ L10n("mw_step_backward") });
        MenuStepForwardItem().Text(hstring{ L10n("mw_step_forward") });
        VideoTrackSubMenu().Text(hstring{ L10n("video_track") });
        AudioTrackSubMenu().Text(hstring{ L10n("audio_track") });
        SubtitleTrackSubMenu().Text(hstring{ L10n("mw_subtitle_track") });
        ChaptersSubMenu().Text(hstring{ L10n("chapters") });
        MenuNoVideoTracksItem().Text(hstring{ L10n("mw_no_tracks") });
        MenuNoAudioTracksItem().Text(hstring{ L10n("mw_no_tracks") });
        MenuNoSubtitlesItem().Text(hstring{ L10n("mw_no_subtitles") });
        MenuNoChaptersItem().Text(hstring{ L10n("mw_no_chapters") });
        MenuLoadSubItem().Text(hstring{ L10n("mw_load_subtitle_file") });
        MenuGoToItem().Text(hstring{ L10n("mw_go_to") });
        MenuAboutItem().Text(hstring{ L10n("mw_about") });
        DockNoVideoTracksItem().Text(hstring{ L10n("mw_no_video_tracks") });
        DockNoAudioTracksItem().Text(hstring{ L10n("mw_no_audio_tracks") });
        DockNoSubtitlesItem().Text(hstring{ L10n("mw_no_subtitles") });
        DockNoChaptersItem().Text(hstring{ L10n("mw_no_chapters") });
        DockDefaultDeviceItem().Text(hstring{ L10n("mw_default_device") });
        DockOpenFileItem().Text(hstring{ L10n("open_file") });
        DockOpenUrlItem().Text(hstring{ L10n("open_url") });
        DockGoToItem().Text(hstring{ L10n("mw_go_to_timestamp") });
        DockScreenshotItem().Text(hstring{ L10n("mw_save_screenshot") });
        DockVideoFrameSub().Text(hstring{ L10n("video_frame") });
        DockAspectSub().Text(hstring{ L10n("mw_aspect_ratio") });
        DockAspectAutoItem().Text(hstring{ L10n("mw_aspect_auto") });
        DockRotateSub().Text(hstring{ L10n("mw_rotate") });
        DockRotate0Item().Text(hstring{ L10n("mw_deg0") });
        DockRotate90Item().Text(hstring{ L10n("mw_deg90") });
        DockRotate180Item().Text(hstring{ L10n("mw_deg180") });
        DockRotate270Item().Text(hstring{ L10n("mw_deg270") });
        DockZoomInItem().Text(hstring{ L10n("mw_zoom_in") });
        DockZoomOutItem().Text(hstring{ L10n("mw_zoom_out") });
        DockResetZoomItem().Text(hstring{ L10n("mw_reset_zoom") });
        DockColorEqItem().Text(hstring{ L10n("mw_color_eq") });
        DockAbSub().Text(hstring{ L10n("ab_repeat") });
        DockAbSetAItem().Text(hstring{ L10n("mw_ab_set_a") });
        DockAbSetBItem().Text(hstring{ L10n("mw_ab_set_b") });
        DockAbClearItem().Text(hstring{ L10n("mw_ab_clear") });
        DockStopItem().Text(hstring{ L10n("stop") });
        DockDisplayStatsItem().Text(hstring{ L10n("display_stats") });
        DockVsrItem().Text(hstring{ L10n("toggle_vsr") });
        DockMenuBarItem().Text(hstring{ L10n("menu_bar") });
        DockMediaInfoItem().Text(hstring{ L10n("media_info") });
        DockOptionsItem().Text(hstring{ L10n("mw_options") });
        ToolTipService::SetToolTip(PlaylistAddFileButton(), box_value(hstring{ L10n("mw_add_file") }));
        Automation::AutomationProperties::SetName(PlaylistAddFileButton(), hstring{ L10n("mw_add_file") });
        ToolTipService::SetToolTip(PlaylistAddFolderButton(), box_value(hstring{ L10n("mw_add_folder") }));
        Automation::AutomationProperties::SetName(PlaylistAddFolderButton(), hstring{ L10n("mw_add_folder") });
        ToolTipService::SetToolTip(PlaylistRemoveButton(), box_value(hstring{ L10n("mw_remove_selected") }));
        Automation::AutomationProperties::SetName(PlaylistRemoveButton(), hstring{ L10n("mw_remove_selected") });
        ToolTipService::SetToolTip(PlaylistShuffleButton(), box_value(hstring{ L10n("mw_shuffle") }));
        Automation::AutomationProperties::SetName(PlaylistShuffleButton(), hstring{ L10n("mw_shuffle") });
        ToolTipService::SetToolTip(DockMoreButton(), box_value(hstring{ L10n("mw_more_options") }));
        Automation::AutomationProperties::SetName(DockMoreButton(), hstring{ L10n("mw_more_options") });
        ToolTipService::SetToolTip(SpeedButton(), box_value(hstring{ L10n("mw_speed_tip") }));
        Automation::AutomationProperties::SetName(SpeedButton(), hstring{ L10n("mw_speed_tip") });
        Automation::AutomationProperties::SetName(TracksButton(), hstring{ L10n("mw_tracks_name") });
        Automation::AutomationProperties::SetName(PlayPauseButton(), hstring{ L10n("mw_play_or_pause_name") });
        Automation::AutomationProperties::SetName(PrevButton(), hstring{ L10n("previous") });
        Automation::AutomationProperties::SetName(NextButton(), hstring{ L10n("next") });
        Automation::AutomationProperties::SetName(MuteToggle(), hstring{ L10n("mute") });
        Automation::AutomationProperties::SetName(PlaylistToggle(), hstring{ L10n("playlist") });
        Automation::AutomationProperties::SetName(FullscreenToggle(), hstring{ L10n("fullscreen") });
        Automation::AutomationProperties::SetName(SeekSlider(), hstring{ L10n("mw_seek_position_name") });
        Automation::AutomationProperties::SetName(VolumeSlider(), hstring{ L10n("set_opt_volume") });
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
        cbAsr.Content(box_value(hstring{ L10n("mw_ai_asr") }));
        cbAsr.IsChecked(true);
        panel.Children().Append(cbAsr);

        CheckBox cbTranslate;
        cbTranslate.Content(box_value(hstring{ L10n("mw_ai_translate_dlg") }));
        cbTranslate.IsChecked(s.AiTranslateSubtitles);
        panel.Children().Append(cbTranslate);

        CheckBox cbChapters;
        cbChapters.Content(box_value(hstring{ L10n("set_ai_chapters") }));
        cbChapters.IsChecked(s.AiGenerateChapters);
        panel.Children().Append(cbChapters);

        CheckBox cbTranscript;
        cbTranscript.Content(box_value(hstring{ L10n("set_ai_transcript") }));
        cbTranscript.IsChecked(s.AiExportTranscript);
        panel.Children().Append(cbTranscript);

        CheckBox cbSaveBeside;
        cbSaveBeside.Content(box_value(hstring{ L10n("mw_ai_save_beside") }));
        cbSaveBeside.IsChecked(s.AiSaveFilesBesideMedia);
        panel.Children().Append(cbSaveBeside);

        ComboBox langCombo;
        langCombo.Header(box_value(hstring{ L10n("mw_ai_target_lang") }));
        langCombo.HorizontalAlignment(HorizontalAlignment::Stretch);
        const std::vector<std::pair<std::wstring, std::wstring>> langs = {
            { ::MpcWin11::Core::L10n("mw_ai_auto_prefix") + ::MpcWin11::Core::Localization::CurrentLanguageCode() + L")", L"auto" },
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
        dialog.PrimaryButtonClick([weak, cbAsr, cbTranslate, cbChapters, cbTranscript, cbSaveBeside, langCombo](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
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
                cbAsr.IsChecked() && cbAsr.IsChecked().Value(),
                cbTranslate.IsChecked() && cbTranslate.IsChecked().Value(),
                cbChapters.IsChecked() && cbChapters.IsChecked().Value(),
                cbTranscript.IsChecked() && cbTranscript.IsChecked().Value(),
                lang,
                cbSaveBeside.IsChecked() && cbSaveBeside.IsChecked().Value());
        });
        ShowContentDialogSafe(dialog);
    }

    void MainWindow::CancelAiPipeline()
    {
        m_aiRunGeneration.fetch_add(1);
        m_aiExpectedMediaPath.clear();
        HANDLE aiJob = m_aiJobHandle.exchange(nullptr);
        HANDLE aiProc = m_aiProcessHandle.exchange(nullptr);
        m_aiChildPid.store(0);
        if (aiJob)
        {
            TerminateJobObject(aiJob, 1);
            CloseHandle(aiJob);
        }
        if (aiProc)
        {
            if (WaitForSingleObject(aiProc, 1000) == WAIT_TIMEOUT)
            {
                TerminateProcess(aiProc, 1);
            }
            CloseHandle(aiProc);
        }
        m_aiRunning.store(false);
        NotificationInfoBar().ActionButton(nullptr);
        ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("ai_title") }, hstring{ ::MpcWin11::Core::L10n("mw_ai_cancelled") });
    }

    void MainWindow::RunAiPipelineAsync(bool doAsr, bool doTranslate, bool doChapters, bool doTranscript, std::wstring targetLang, bool saveBeside)
    {
        if (m_aiRunning.exchange(true))
        {
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("mw_ai_already_running") }, hstring{ ::MpcWin11::Core::L10n("mw_ai_already_running_msg") });
            return;
        }

        std::error_code existEc;
        if (!std::filesystem::exists(m_currentMediaPath, existEc))
        {
            m_aiRunning.store(false);
            ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_ai_failed") }, hstring{ m_currentMediaPath });
            return;
        }

        // Escape Windows CRT quoting rules (double trailing backslashes before closing quote)
        auto quoteArg = [](const std::wstring& s) -> std::wstring
        {
            std::wstring cleaned;
            cleaned.reserve(s.size() + 4);
            for (wchar_t c : s)
            {
                if (c != L'"' && c != L'\r' && c != L'\n') cleaned.push_back(c);
            }
            size_t bs = 0;
            for (auto it = cleaned.rbegin(); it != cleaned.rend() && *it == L'\\'; ++it) ++bs;
            return L"\"" + cleaned + std::wstring(bs, L'\\') + L"\"";
        };

        std::wstring exeBuf(32768, L'\0');
        DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
        exeBuf.resize(exeLen);
        std::filesystem::path scriptPath = std::filesystem::path(exeBuf).parent_path() / L"scripts" / L"ai_pipeline.py";
        if (!std::filesystem::exists(scriptPath, existEc))
        {
            m_aiRunning.store(false);
            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "AI", L"Missing script: " + scriptPath.wstring());
            ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_ai_error") }, hstring{ L"Missing: " + scriptPath.wstring() });
            return;
        }

        std::wstring dev = m_settingsStore.Data().AiComputeDevice;
        if (dev != L"cuda" && dev != L"vulkan" && dev != L"cpu") dev = L"vulkan";

        std::wstring safeLang;
        for (wchar_t c : targetLang)
        {
            if (c == L'-' || c == L'_') break;
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) safeLang.push_back(static_cast<wchar_t>(towlower(c)));
        }
        if (safeLang.empty()) safeLang = L"en";

        const uint64_t runGen = m_aiRunGeneration.fetch_add(1) + 1;
        m_aiExpectedMediaPath = m_currentMediaPath;
        const std::wstring expectedMedia = m_currentMediaPath;

        std::filesystem::path cacheDir = GetAiMediaCacheDirectory(m_currentMediaPath);
        std::error_code cacheEc;
        std::filesystem::create_directories(cacheDir, cacheEc);

        std::wstring pythonExe = FindRealPythonExe();
        std::wstring pyArgs = (pythonExe.size() >= 6 && _wcsicmp(pythonExe.c_str() + pythonExe.size() - 6, L"py.exe") == 0)
            ? L" -3 -X utf8 -u "
            : L" -X utf8 -u ";
        std::wstring cmd = quoteArg(pythonExe) + pyArgs + quoteArg(scriptPath.wstring()) + L" --input " + quoteArg(m_currentMediaPath);
        cmd += L" --cache-dir " + quoteArg(cacheDir.wstring());
        if (saveBeside) cmd += L" --save-beside";
        cmd += L" --start-sec " + std::to_wstring(static_cast<int64_t>(m_lastPositionSeconds > 1.0 ? m_lastPositionSeconds : 0.0));
        if (doAsr) cmd += L" --asr";
        if (doTranslate) cmd += L" --translate";
        if (doChapters) cmd += L" --chapters";
        if (doTranscript) cmd += L" --transcript";
        cmd += L" --target-lang " + safeLang;
        cmd += L" --device " + dev;
        if (!m_settingsStore.Data().AiTranscriptDirectory.empty())
        {
            cmd += L" --transcript-dir " + quoteArg(m_settingsStore.Data().AiTranscriptDirectory);
        }

        ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Info, "AI", L"Launching: " + cmd);

        auto weak = get_weak();
        Button cancelBtn;
        cancelBtn.Content(box_value(hstring{ ::MpcWin11::Core::L10n("mw_ai_cancel_btn") }));
        cancelBtn.Click([weak](IInspectable const&, RoutedEventArgs const&)
        {
            if (auto strong = weak.get()) strong->CancelAiPipeline();
        });
        NotificationInfoBar().ActionButton(cancelBtn);
        ShowInfoBar(InfoBarSeverity::Informational, hstring{ ::MpcWin11::Core::L10n("ai_running") }, hstring{ ::MpcWin11::Core::L10n("mw_ai_starting") });

        auto dispatcher = DispatcherQueue();
        std::thread([weak, dispatcher, cmd, runGen, expectedMedia]()
        {
            auto clearRunning = [&]()
            {
                if (auto strong = weak.get())
                {
                    if (strong->m_aiRunGeneration.load() == runGen)
                    {
                        strong->m_aiChildPid.store(0);
                        HANDLE job = strong->m_aiJobHandle.exchange(nullptr);
                        if (job) CloseHandle(job);
                        HANDLE proc = strong->m_aiProcessHandle.exchange(nullptr);
                        if (proc) CloseHandle(proc);
                        strong->m_aiRunning.store(false);
                    }
                }
            };

            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(sa);
            sa.bInheritHandle = TRUE;
            HANDLE hRead = nullptr, hWrite = nullptr;
            if (!CreatePipe(&hRead, &hWrite, &sa, 0))
            {
                DWORD err = GetLastError();
                ::MpcWin11::Core::Logger::LogWin32Error("AI", L"CreatePipe failed", err);
                clearRunning();
                if (dispatcher)
                {
                    dispatcher.TryEnqueue([weak, runGen, err]()
                    {
                        if (auto strong = weak.get())
                        {
                            if (strong->m_aiRunGeneration.load() != runGen) return;
                            strong->NotificationInfoBar().ActionButton(nullptr);
                            strong->ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_ai_error") }, hstring{ L"CreatePipe failed (Win32 " + std::to_wstring(err) + L")" });
                        }
                    });
                }
                return;
            }
            SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
            si.hStdOutput = hWrite;
            si.hStdError = hWrite;
            si.wShowWindow = SW_HIDE;

            SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
            SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");

            PROCESS_INFORMATION pi{};
            std::wstring mutableCmd = cmd;
            BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
            DWORD spawnErr = ok ? 0 : GetLastError();
            CloseHandle(hWrite);

            if (!ok)
            {
                CloseHandle(hRead);
                ::MpcWin11::Core::Logger::LogWin32Error("AI", L"CreateProcessW failed", spawnErr);
                clearRunning();
                if (dispatcher)
                {
                    dispatcher.TryEnqueue([weak, runGen, spawnErr]()
                    {
                        if (auto strong = weak.get())
                        {
                            if (strong->m_aiRunGeneration.load() != runGen) return;
                            strong->NotificationInfoBar().ActionButton(nullptr);
                            strong->ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_ai_error") },
                                hstring{ ::MpcWin11::Core::L10n("mw_ai_error_msg") + L" (Win32 " + std::to_wstring(spawnErr) + L")" });
                        }
                    });
                }
                return;
            }

            bool published = false;
            if (auto strong = weak.get())
            {
                if (strong->m_aiRunGeneration.load() == runGen)
                {
                    HANDLE dupProc = nullptr;
                    if (DuplicateHandle(GetCurrentProcess(), pi.hProcess, GetCurrentProcess(), &dupProc, 0, FALSE, DUPLICATE_SAME_ACCESS))
                    {
                        strong->m_aiProcessHandle.store(dupProc);
                    }
                    strong->m_aiChildPid.store(pi.dwProcessId);
                    HANDLE job = CreateJobObjectW(nullptr, nullptr);
                    if (job)
                    {
                        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
                        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof(lim)) && AssignProcessToJobObject(job, pi.hProcess))
                        {
                            strong->m_aiJobHandle.store(job);
                        }
                        else
                        {
                            CloseHandle(job);
                        }
                    }
                    published = true;
                }
            }
            if (!published)
            {
                TerminateProcess(pi.hProcess, 1);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                CloseHandle(hRead);
                return;
            }
            ResumeThread(pi.hThread);

            std::string buffer;
            char chunk[8192];
            DWORD bytesRead = 0;
            std::vector<::MpcWin11::Playback::ChapterInfo> aiChapters;
            std::vector<SkipSegment> aiSkips;
            std::wstring lastSubtitle;
            std::wstring loadedLiveSub;
            std::wstring lastTranscript;
            std::wstring lastError;
            std::vector<std::wstring> rawTail;
            int32_t warnCount = 0;

            auto processLine = [&](std::string const& line)
            {
                auto toWide = [](std::string const& raw) -> std::wstring
                {
                    if (raw.empty()) return {};
                    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.c_str(), static_cast<int>(raw.size()), nullptr, 0);
                    UINT cp = CP_UTF8;
                    if (n <= 0)
                    {
                        cp = CP_ACP;
                        n = MultiByteToWideChar(cp, 0, raw.c_str(), static_cast<int>(raw.size()), nullptr, 0);
                    }
                    if (n <= 0) return {};
                    std::wstring w(static_cast<size_t>(n), L'\0');
                    MultiByteToWideChar(cp, 0, raw.c_str(), static_cast<int>(raw.size()), w.data(), n);
                    return w;
                };

                std::wstring wline = toWide(line);
                if (line.rfind("PROGRESS:", 0) == 0)
                {
                    auto sep = line.find('|', 9);
                    std::wstring msg = toWide(sep != std::string::npos ? line.substr(sep + 1) : line.substr(9));
                    if (dispatcher)
                    {
                        dispatcher.TryEnqueue([weak, runGen, msg]()
                        {
                            if (auto strong = weak.get())
                            {
                                if (strong->m_aiRunGeneration.load() != runGen) return;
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
                            dispatcher.TryEnqueue([weak, runGen, expectedMedia, subPath, firstLoad]()
                            {
                                auto strong = weak.get();
                                if (!strong || !strong->m_backend) return;
                                if (strong->m_aiRunGeneration.load() != runGen || strong->m_currentMediaPath != expectedMedia) return;
                                if (firstLoad) strong->m_backend->LoadExternalSubtitle(subPath);
                                else strong->m_backend->ReloadSubtitles(strong->m_backend->GetSelectedSubtitleTrackId());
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
                        try
                        {
                            double tSec = std::stod(line.substr(8, sep - 8));
                            if (std::isfinite(tSec) && tSec >= 0.0)
                            {
                                ::MpcWin11::Playback::ChapterInfo ch{};
                                ch.Index = static_cast<int32_t>(aiChapters.size());
                                ch.TimeSeconds = tSec;
                                ch.Title = toWide(line.substr(sep + 1));
                                ch.IsExternal = true;
                                aiChapters.push_back(std::move(ch));
                            }
                        }
                        catch (...)
                        {
                            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Warn, "AI", L"Malformed CHAPTER line: " + wline);
                        }
                    }
                }
                else if (line.rfind("SKIP:", 0) == 0)
                {
                    auto p1 = line.find('|', 5);
                    auto p2 = (p1 != std::string::npos) ? line.find('|', p1 + 1) : std::string::npos;
                    if (p1 != std::string::npos && p2 != std::string::npos)
                    {
                        try
                        {
                            double st = std::stod(line.substr(5, p1 - 5));
                            double en = std::stod(line.substr(p1 + 1, p2 - p1 - 1));
                            std::wstring kind = toWide(line.substr(p2 + 1));
                            if (std::isfinite(st) && std::isfinite(en) && st >= 0.0 && (en - st) >= 5.0)
                            {
                                aiSkips.push_back(SkipSegment{ st, en, std::move(kind) });
                            }
                        }
                        catch (...)
                        {
                            ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Warn, "AI", L"Malformed SKIP line: " + wline);
                        }
                    }
                }
                else if (line.rfind("WARN:", 0) == 0)
                {
                    ++warnCount;
                    ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Warn, "AI", wline);
                }
                else if (line.rfind("ERROR:", 0) == 0)
                {
                    lastError = toWide(line.substr(6));
                    ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Error, "AI", lastError);
                }
                else
                {
                    ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Info, "AI-raw", wline);
                    if (rawTail.size() >= 10) rawTail.erase(rawTail.begin());
                    rawTail.push_back(wline);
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
                dispatcher.TryEnqueue([weak, runGen, expectedMedia, exitCode, lastSubtitle, loadedLiveSub, lastTranscript, lastError, rawTail = std::move(rawTail), warnCount, aiChapters = std::move(aiChapters), aiSkips = std::move(aiSkips)]()
                {
                    auto strong = weak.get();
                    if (!strong || strong->m_aiRunGeneration.load() != runGen) return;
                    strong->NotificationInfoBar().ActionButton(nullptr);
                    if (strong->m_currentMediaPath != expectedMedia) return;

                    if (exitCode == 0)
                    {
                        if (!lastSubtitle.empty() && lastSubtitle != loadedLiveSub)
                        {
                            if (strong->m_useNativeMediaPlayer) strong->AttachExternalSubtitleToNativePlayer(lastSubtitle);
                            else if (strong->m_backend) strong->m_backend->LoadExternalSubtitle(lastSubtitle);
                        }
                        if (!aiChapters.empty())
                        {
                            strong->UpdateChaptersUi(aiChapters);
                        }
                        if (!aiSkips.empty())
                        {
                            strong->m_skipSegments = aiSkips;
                            strong->m_activeSkipIdx = -1;
                            strong->UpdateSkipButtonForPosition(strong->m_lastPositionSeconds);
                        }
                        std::wstring doneMsg = lastSubtitle.empty() ? ::MpcWin11::Core::L10n("mw_ai_completed") : (::MpcWin11::Core::L10n("mw_ai_loaded_prefix") + std::filesystem::path(lastSubtitle).filename().wstring());
                        if (!lastTranscript.empty()) doneMsg += ::MpcWin11::Core::L10n("mw_ai_transcript_saved");
                        if (!aiChapters.empty()) doneMsg += L" | " + std::to_wstring(aiChapters.size()) + ::MpcWin11::Core::L10n("mw_ai_chapters_suffix");
                        if (!aiSkips.empty()) doneMsg += L" | " + std::to_wstring(aiSkips.size()) + L" skips";
                        if (warnCount > 0) doneMsg += L" | " + std::to_wstring(warnCount) + ::MpcWin11::Core::L10n("mw_ai_warn_suffix");
                        strong->ShowInfoBar(warnCount > 0 ? InfoBarSeverity::Warning : InfoBarSeverity::Success, hstring{ ::MpcWin11::Core::L10n("ai_done") }, hstring{ doneMsg });
                    }
                    else
                    {
                        std::wstring errDetail = lastError;
                        if (errDetail.empty() && !rawTail.empty())
                        {
                            for (size_t i = rawTail.size(); i > 0; --i)
                            {
                                if (!rawTail[i - 1].empty()) { errDetail = rawTail[i - 1]; break; }
                            }
                        }
                        strong->ShowInfoBar(InfoBarSeverity::Error, hstring{ ::MpcWin11::Core::L10n("mw_ai_failed") },
                            errDetail.empty() ? hstring{ ::MpcWin11::Core::L10n("mw_ai_failed_msg") } : hstring{ errDetail });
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
            ? L"Windows Media Foundation (D3D11)"
            : (m_backend ? m_backend->Name() : ::MpcWin11::Core::L10n("mw_none"));

        if (m_currentMediaPath.empty())
        {
            infoBox.Text(hstring{ ::MpcWin11::Core::L10n("mw_no_media_backend") + backendName });
        }
        else
        {
            std::wstring sizeStr = ::MpcWin11::Core::L10n("mw_na");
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

            std::wstring resStr = ::MpcWin11::Core::L10n("mw_na");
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

            std::wstring text =
                ::MpcWin11::Core::L10n("mw_info_path") + m_currentMediaPath +
                ::MpcWin11::Core::L10n("mw_info_size") + sizeStr +
                ::MpcWin11::Core::L10n("mw_info_resolution") + resStr +
                ::MpcWin11::Core::L10n("mw_info_duration") + FormatTime(m_durationSeconds) +
                ::MpcWin11::Core::L10n("mw_info_position") + FormatTime(m_lastPositionSeconds) +
                ::MpcWin11::Core::L10n("mw_info_speed") + rateBuf +
                ::MpcWin11::Core::L10n("mw_info_backend") + backendName;
            infoBox.Text(hstring{ text });
        }

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ ::MpcWin11::Core::L10n("mw_mediainfo_dialog_title") }));
        dialog.Content(infoBox);
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("close") });
        ShowContentDialogSafe(dialog);
    }

    void MainWindow::PrepareWindowEntrance()
    {
        if (!m_appWindow) return;
        bool animEnabled = true;
        try { animEnabled = winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled(); } catch (...) {}
        if (!animEnabled) return;

        if (m_subclassedHwnd)
        {
            BOOL cloak = TRUE;
            DwmSetWindowAttribute(m_subclassedHwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
        }

        auto visual = winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(RootGrid());
        visual.Opacity(0.0f);
        visual.Scale(winrt::Windows::Foundation::Numerics::float3{ 0.975f, 0.975f, 1.0f });

        m_appWindow.Closing({ this, &MainWindow::OnAppWindowClosing });

        auto weak = get_weak();
        RootGrid().Loaded([weak](IInspectable const&, RoutedEventArgs const&)
        {
            if (auto strong = weak.get())
            {
                strong->PlayWindowEntranceAnimation();
            }
        });
    }

    void MainWindow::PlayWindowEntranceAnimation()
    {
        if (m_entrancePlayed) return;
        m_entrancePlayed = true;

        if (m_subclassedHwnd)
        {
            BOOL cloak = FALSE;
            DwmSetWindowAttribute(m_subclassedHwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
        }

        auto visual = winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(RootGrid());
        auto compositor = visual.Compositor();
        const float w = static_cast<float>(RootGrid().ActualWidth());
        const float h = static_cast<float>(RootGrid().ActualHeight());
        if (w > 0.0f && h > 0.0f)
        {
            visual.CenterPoint({ w * 0.5f, h * 0.5f, 0.0f });
        }

        auto easeOut = compositor.CreateCubicBezierEasingFunction({ 0.1f, 0.9f }, { 0.2f, 1.0f });

        auto fade = compositor.CreateScalarKeyFrameAnimation();
        fade.InsertKeyFrame(0.0f, 0.0f);
        fade.InsertKeyFrame(1.0f, 1.0f, easeOut);
        fade.Duration(std::chrono::milliseconds(220));

        auto scale = compositor.CreateVector3KeyFrameAnimation();
        scale.InsertKeyFrame(0.0f, { 0.975f, 0.975f, 1.0f });
        scale.InsertKeyFrame(1.0f, { 1.0f, 1.0f, 1.0f }, easeOut);
        scale.Duration(std::chrono::milliseconds(240));

        visual.StartAnimation(L"Opacity", fade);
        visual.StartAnimation(L"Scale", scale);
    }

    void MainWindow::PlayWindowExitAnimation(std::function<void()> onDone)
    {
        if (m_closeAnimationStarted) return;
        m_closeAnimationStarted = true;

        bool animEnabled = true;
        try { animEnabled = winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled(); } catch (...) {}
        if (!animEnabled)
        {
            m_closeAnimationDone = true;
            if (onDone) onDone();
            return;
        }

        // Mute immediately on exit so audio doesn't trail during the fade-out
        if (m_useNativeMediaPlayer && m_mediaPlayer) m_mediaPlayer.IsMuted(true);
        else if (m_backend) m_backend->SetMuted(true);

        auto visual = winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(RootGrid());
        auto compositor = visual.Compositor();
        const float w = static_cast<float>(RootGrid().ActualWidth());
        const float h = static_cast<float>(RootGrid().ActualHeight());
        if (w > 0.0f && h > 0.0f)
        {
            visual.CenterPoint({ w * 0.5f, h * 0.5f, 0.0f });
        }

        auto easeIn = compositor.CreateCubicBezierEasingFunction({ 0.7f, 0.0f }, { 1.0f, 1.0f });

        auto fade = compositor.CreateScalarKeyFrameAnimation();
        fade.InsertKeyFrame(0.0f, visual.Opacity());
        fade.InsertKeyFrame(1.0f, 0.0f, easeIn);
        fade.Duration(std::chrono::milliseconds(160));

        auto scale = compositor.CreateVector3KeyFrameAnimation();
        scale.InsertKeyFrame(0.0f, visual.Scale());
        scale.InsertKeyFrame(1.0f, { 0.975f, 0.975f, 1.0f }, easeIn);
        scale.Duration(std::chrono::milliseconds(160));

        auto batch = compositor.CreateScopedBatch(winrt::Microsoft::UI::Composition::CompositionBatchTypes::Animation);
        visual.StartAnimation(L"Opacity", fade);
        visual.StartAnimation(L"Scale", scale);

        auto weak = get_weak();
        auto dispatcher = DispatcherQueue();
        batch.Completed([weak, dispatcher, onDone = std::move(onDone)](auto const&, auto const&)
        {
            if (dispatcher)
            {
                dispatcher.TryEnqueue([weak, onDone]()
                {
                    if (auto strong = weak.get())
                    {
                        strong->m_closeAnimationDone = true;
                        if (onDone) onDone();
                    }
                });
            }
        });
        batch.End();
    }

    void MainWindow::OnAppWindowClosing(winrt::Microsoft::UI::Windowing::AppWindow const&, AppWindowClosingEventArgs const& args)
    {
        if (m_closeAnimationDone)
        {
            return;
        }
        args.Cancel(true);
        auto weak = get_weak();
        PlayWindowExitAnimation([weak]()
        {
            if (auto strong = weak.get())
            {
                strong->Close();
            }
        });
    }

    void MainWindow::Exit_Click(IInspectable const&, RoutedEventArgs const&)
    {
        if (m_closeAnimationDone)
        {
            Close();
            return;
        }
        auto weak = get_weak();
        PlayWindowExitAnimation([weak]()
        {
            if (auto strong = weak.get())
            {
                strong->Close();
            }
        });
    }

    void MainWindow::ToggleMenuBar_Click(IInspectable const&, RoutedEventArgs const&)
    {
        bool show = (MainMenuBar().Visibility() != Visibility::Visible);
        ToggleCaptionMenuItem().IsChecked(show);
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
        m_settingsStore.Data().ShowPlaylistPanel = open;
    }

    std::wstring MainWindow::FormatKeyCombo(winrt::Windows::System::VirtualKey key, bool ctrl, bool shift, bool alt)
    {
        using winrt::Windows::System::VirtualKey;
        if (key == VirtualKey::Control || key == VirtualKey::Shift || key == VirtualKey::Menu ||
            key == VirtualKey::LeftControl || key == VirtualKey::RightControl ||
            key == VirtualKey::LeftShift || key == VirtualKey::RightShift ||
            key == VirtualKey::LeftMenu || key == VirtualKey::RightMenu)
        {
            return {};
        }
        std::wstring name;
        int vk = static_cast<int>(key);
        if (vk >= 'A' && vk <= 'Z') name.push_back(static_cast<wchar_t>(vk));
        else if (vk >= '0' && vk <= '9') name.push_back(static_cast<wchar_t>(vk));
        else if (vk >= VK_F1 && vk <= VK_F12) name = L"F" + std::to_wstring(vk - VK_F1 + 1);
        else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) name = L"NumPad" + std::to_wstring(vk - VK_NUMPAD0);
        else
        {
            switch (key)
            {
            case VirtualKey::Space: name = L"Space"; break;
            case VirtualKey::Enter: name = L"Enter"; break;
            case VirtualKey::Back: name = L"Back"; break;
            case VirtualKey::Left: name = L"Left"; break;
            case VirtualKey::Right: name = L"Right"; break;
            case VirtualKey::Up: name = L"Up"; break;
            case VirtualKey::Down: name = L"Down"; break;
            case VirtualKey::PageUp: name = L"PageUp"; break;
            case VirtualKey::PageDown: name = L"PageDown"; break;
            case VirtualKey::Home: name = L"Home"; break;
            case VirtualKey::End: name = L"End"; break;
            case VirtualKey::Add: name = L"Num+"; break;
            case VirtualKey::Subtract: name = L"Num-"; break;
            default:
                if (vk == VK_OEM_4) name = L"[";
                else if (vk == VK_OEM_6) name = L"]";
                else if (vk == VK_OEM_5) name = L"\\";
                else if (vk == VK_OEM_PLUS) name = L"=";
                else if (vk == VK_OEM_MINUS) name = L"-";
                break;
            }
        }
        if (name.empty()) return {};
        std::wstring out;
        if (ctrl) out += L"Ctrl+";
        if (shift) out += L"Shift+";
        if (alt) out += L"Alt+";
        out += name;
        return out;
    }

    bool MainWindow::TryPlayNextFileInFolder()
    {
        if (m_currentMediaPath.empty() || m_currentMediaPath.find(L"://") != std::wstring::npos) return false;
        std::filesystem::path cur(m_currentMediaPath);
        std::error_code ec;
        auto dir = cur.parent_path();
        if (dir.empty() || !std::filesystem::exists(dir, ec)) return false;

        static const std::wstring kMediaExts[] = {
            L".mp4", L".mkv", L".avi", L".mov", L".wmv", L".webm", L".m4v", L".flv", L".ts", L".m2ts",
            L".mp3", L".flac", L".wav", L".aac", L".m4a", L".ogg", L".opus", L".wma"
        };
        std::vector<std::filesystem::path> files;
        for (auto const& entry : std::filesystem::directory_iterator(dir, ec))
        {
            if (ec || !entry.is_regular_file(ec)) continue;
            std::wstring ext = entry.path().extension().wstring();
            for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
            for (auto const& okExt : kMediaExts)
            {
                if (ext == okExt) { files.push_back(entry.path()); break; }
            }
        }
        if (files.size() < 2) return false;
        std::sort(files.begin(), files.end(), [](auto const& a, auto const& b) {
            return _wcsicmp(a.filename().c_str(), b.filename().c_str()) < 0;
        });
        std::wstring curName = cur.filename().wstring();
        for (size_t i = 0; i + 1 < files.size(); ++i)
        {
            if (_wcsicmp(files[i].filename().c_str(), curName.c_str()) == 0)
            {
                OpenMediaUri(files[i + 1].wstring(), true);
                return true;
            }
        }
        return false;
    }

    void MainWindow::HandleAfterPlaybackAction()
    {
        int32_t action = m_settingsStore.Data().AfterPlaybackAction;
        if (action == 1 && TryPlayNextFileInFolder())
        {
            return;
        }
        if (m_isFullscreen && m_settingsStore.Data().ExitFullscreenAtEnd)
        {
            ToggleFullscreen_Click(nullptr, nullptr);
        }
        if (action == 2)
        {
            Stop_Click(nullptr, nullptr);
            m_currentMediaPath.clear();
            m_durationSeconds = 0.0;
            m_lastPositionSeconds = 0.0;
            AppTitleBar().Subtitle(L"");
            UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Idle);
        }
        else if (action == 3)
        {
            Close();
        }
        else if (action == 4)
        {
            UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
            SetSuspendState(FALSE, FALSE, FALSE);
        }
        else if (action == 5)
        {
            UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
            HANDLE token = nullptr;
            if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
            {
                TOKEN_PRIVILEGES tp{};
                LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
                tp.PrivilegeCount = 1;
                tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
                CloseHandle(token);
            }
            InitiateSystemShutdownExW(nullptr, const_cast<LPWSTR>(L"MPC-HC Win11 after playback"), 30, FALSE, FALSE, SHTDN_REASON_MAJOR_APPLICATION);
            ShowInfoBar(InfoBarSeverity::Warning, hstring{ ::MpcWin11::Core::L10n("mw_shutdown_title") }, hstring{ ::MpcWin11::Core::L10n("mw_shutdown_msg") });
        }
        else
        {
            UpdatePlaybackStateUi(::MpcWin11::Playback::PlaybackState::Stopped);
        }
    }

    namespace
    {
        struct MonitorEnumCtx { std::vector<MONITORINFOEXW> List; };
        static BOOL CALLBACK CollectMonitorProc(HMONITOR hMon, HDC, LPRECT, LPARAM lp)
        {
            auto* ctx = reinterpret_cast<MonitorEnumCtx*>(lp);
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hMon, &mi)) ctx->List.push_back(mi);
            return TRUE;
        }
    }

    void MainWindow::ApplyFullscreenRefreshRate()
    {
        if (!m_settingsStore.Data().MatchRefreshRateInFullscreen || !m_backend || !m_subclassedHwnd) return;
        double videoFps = m_backend->GetVideoFps();
        if (videoFps < 15.0 || videoFps > 240.0) return;

        HMONITOR hMon = MonitorFromWindow(m_subclassedHwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(hMon, &mi)) return;

        DEVMODEW cur{};
        cur.dmSize = sizeof(cur);
        if (!EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &cur)) return;

        int bestHz = 0;
        double bestErr = 999.0;
        DEVMODEW bestMode{};
        for (DWORD i = 0; ; ++i)
        {
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (!EnumDisplaySettingsW(mi.szDevice, i, &dm)) break;
            if (dm.dmPelsWidth != cur.dmPelsWidth || dm.dmPelsHeight != cur.dmPelsHeight || dm.dmBitsPerPel != cur.dmBitsPerPel)
                continue;
            int hz = static_cast<int>(dm.dmDisplayFrequency);
            if (hz < 23 || hz > 360) continue;
            for (int mult = 1; mult <= 4; ++mult)
            {
                double target = videoFps * mult;
                double err = std::abs(hz - target);
                if (err < 0.6 && (err < bestErr || (std::abs(err - bestErr) < 0.05 && hz < bestHz)))
                {
                    bestErr = err;
                    bestHz = hz;
                    bestMode = dm;
                }
            }
        }
        if (bestHz > 0 && bestHz != static_cast<int>(cur.dmDisplayFrequency))
        {
            if (!m_refreshRateChanged)
            {
                m_savedDisplayMode = cur;
                m_savedDisplayDevice = mi.szDevice;
            }
            if (ChangeDisplaySettingsExW(mi.szDevice, &bestMode, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL)
            {
                m_refreshRateChanged = true;
                ::MpcWin11::Core::Logger::Log(::MpcWin11::Core::LogLevel::Info, "Display", L"Switched refresh rate to " + std::to_wstring(bestHz) + L" Hz for " + std::to_wstring(videoFps) + L" fps");
            }
        }
    }

    void MainWindow::RestoreDisplayRefreshRate()
    {
        if (!m_refreshRateChanged || m_savedDisplayDevice.empty()) return;
        ChangeDisplaySettingsExW(m_savedDisplayDevice.c_str(), &m_savedDisplayMode, nullptr, 0, nullptr);
        m_refreshRateChanged = false;
        m_savedDisplayDevice.clear();
    }

    void MainWindow::ToggleFullscreen_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_isFullscreen = !m_isFullscreen;
        if (m_appWindow)
        {
            if (m_isFullscreen)
            {
                auto pos = m_appWindow.Position();
                auto sz = m_appWindow.Size();
                m_preFullscreenRect = { pos.X, pos.Y, sz.Width, sz.Height };
                m_hasPreFullscreenRect = true;

                int32_t targetIdx = m_settingsStore.Data().FullscreenMonitorIndex;
                if (targetIdx >= 0)
                {
                    MonitorEnumCtx ctx;
                    EnumDisplayMonitors(nullptr, nullptr, CollectMonitorProc, reinterpret_cast<LPARAM>(&ctx));
                    if (targetIdx < static_cast<int32_t>(ctx.List.size()))
                    {
                        auto const& r = ctx.List[targetIdx].rcMonitor;
                        m_appWindow.MoveAndResize({ r.left, r.top, r.right - r.left, r.bottom - r.top });
                    }
                }
                m_appWindow.SetPresenter(AppWindowPresenterKind::FullScreen);
                ApplyFullscreenRefreshRate();
            }
            else
            {
                RestoreDisplayRefreshRate();
                m_appWindow.SetPresenter(AppWindowPresenterKind::Overlapped);
                if (m_hasPreFullscreenRect)
                {
                    m_appWindow.MoveAndResize(m_preFullscreenRect);
                    m_hasPreFullscreenRect = false;
                }
            }
        }
        if (!m_isFullscreen)
        {
            AppTitleBar().Visibility(Visibility::Visible);
        }
        ToggleFullscreenItem().IsChecked(m_isFullscreen);
        FullscreenToggle().IsChecked(m_isFullscreen);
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
            settingsImpl->SetOwnerWindow(m_subclassedHwnd);
            settingsImpl->SetAudioDevices(m_audioDevices.empty() && m_backend ? m_backend->GetAudioDevices() : m_audioDevices);
            m_settingsAppliedThisSession = false;
            auto weak = get_weak();
            settingsImpl->SetOnSettingsApplied([weak]()
            {
                if (auto strong = weak.get())
                {
                    if (strong->m_isClosing) return;
                    strong->m_settingsAppliedThisSession = true;
                    strong->m_settingsStore.Load();
                    strong->ApplySettings(false);
                }
            });
            m_settingsWindow = *settingsImpl;
            m_settingsClosedToken = m_settingsWindow.Closed([weak](IInspectable const&, WindowEventArgs const&)
            {
                if (auto strong = weak.get())
                {
                    strong->m_settingsWindow = nullptr;
                    strong->m_settingsClosedToken = {};
                    if (strong->m_isClosing) return;
                    if (!strong->m_settingsAppliedThisSession)
                    {
                        return;
                    }
                    strong->m_settingsAppliedThisSession = false;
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
                if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && m_hasPlaybackPosition)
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
            if (m_settingsStore.Data().RememberPosition && !m_currentMediaPath.empty() && m_hasPlaybackPosition)
            {
                m_settingsStore.SetSavedPosition(m_currentMediaPath, m_lastPositionSeconds, m_durationSeconds);
                m_settingsStore.SavePositions();
            }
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
    }

    void MainWindow::Mute_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_isMuted = !m_isMuted;
        MenuMuteItem().IsChecked(m_isMuted);
        MuteToggle().IsChecked(m_isMuted);
        VolumeIcon().Glyph(m_isMuted ? L"\uE74F" : L"\uE767");
        m_settingsStore.Data().Muted = m_isMuted;
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.IsMuted(m_isMuted);
        }
        else if (m_backend)
        {
            m_backend->SetMuted(m_isMuted);
        }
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
        title.Text(hstring{ std::wstring(L"Lightgate Player v") + ::MpcWin11::Core::kAppVersion });
        if (auto obj = Application::Current().Resources().TryLookup(box_value(L"SubtitleTextBlockStyle")))
        {
            if (auto st = obj.try_as<Style>()) title.Style(st);
        }
        panel.Children().Append(title);

        std::wstring backendName = m_useNativeMediaPlayer
            ? L"Windows Media Foundation (D3D11)"
            : (m_backend ? m_backend->Name() : ::MpcWin11::Core::L10n("mw_none"));
        const std::wstring legalNotice =
            L"Copyright (C) 2026 msmr14\n"
            L"Licensed under GNU GPL v3.0 (NO WARRANTY; see LICENSE & THIRD_PARTY_NOTICES.txt).\n"
            L"Corresponding Source: https://github.com/msmr14/lightgate-player/releases/tag/v" +
            std::wstring(::MpcWin11::Core::kAppVersion) +
            L"\nPrivacy Policy: https://raw.githubusercontent.com/msmr14/lightgate-player/main/PRIVACY.md\n\n";
        TextBlock details;
        details.Text(hstring{
            legalNotice +
            L"Backend: " + backendName + L"\n" +
            ::MpcWin11::Core::L10n("mw_about_config_prefix") + m_settingsStore.GetSettingsFilePath() });
        details.TextWrapping(TextWrapping::Wrap);
        details.IsTextSelectionEnabled(true);
        panel.Children().Append(details);

        UINT32 pkgLen = 0;
        const bool isPackagedMsix = (GetCurrentPackageFullName(&pkgLen, nullptr) == ERROR_INSUFFICIENT_BUFFER);

        ContentDialog dialog;
        dialog.XamlRoot(RootGrid().XamlRoot());
        dialog.Title(box_value(hstring{ L"About Lightgate Player" }));
        dialog.Content(panel);
        if (!isPackagedMsix)
        {
            dialog.PrimaryButtonText(hstring{ ::MpcWin11::Core::L10n("set_upd_check_btn") });
            auto weak = get_weak();
            dialog.PrimaryButtonClick([weak](ContentDialog const&, ContentDialogButtonClickEventArgs const&)
            {
                if (auto strong = weak.get()) strong->CheckForUpdatesAsync(true);
            });
        }
        dialog.CloseButtonText(hstring{ ::MpcWin11::Core::L10n("close") });
        ShowContentDialogSafe(dialog);
    }

    void MainWindow::CheckForUpdatesAsync(bool manual)
    {
        auto dispatcher = DispatcherQueue();
        auto weak = get_weak();
        const std::wstring mpvTag = m_settingsStore.Data().InstalledLibMpvTag;
        const std::wstring hcTag = m_settingsStore.Data().TrackedMpcHcTag;
        const bool autoLibMpv = m_settingsStore.Data().AutoUpdateLibMpv;

        if (manual)
        {
            ShowInfoBar(InfoBarSeverity::Informational,
                hstring{ ::MpcWin11::Core::L10n("set_upd_check_title") },
                hstring{ ::MpcWin11::Core::L10n("set_upd_checking") });
        }

        std::thread([weak, dispatcher, mpvTag, hcTag, autoLibMpv, manual]()
        {
            if (!manual)
            {
                Sleep(3000);
                if (!weak.get()) return;
            }
            auto res = ::MpcWin11::Core::Updater::CheckAllUpdates(mpvTag, hcTag);
            const std::wstring today = ::MpcWin11::Core::Updater::TodayIsoDate();
            if (!dispatcher) return;
            dispatcher.TryEnqueue([weak, dispatcher, res = std::move(res), today, autoLibMpv, manual]()
            {
                auto strong = weak.get();
                if (!strong || strong->m_isClosing) return;

                strong->m_settingsStore.Data().LastUpdateCheckDate = today;
                if (res.MpcHc.Valid)
                {
                    strong->m_settingsStore.Data().TrackedMpcHcTag = res.MpcHc.Tag;
                }
                strong->m_settingsStore.Save();

                auto startApply = [weak, dispatcher](::MpcWin11::Core::ReleaseInfo info, std::wstring kind)
                {
                    if (auto s = weak.get())
                    {
                        s->NotificationInfoBar().ActionButton(nullptr);
                        s->ShowInfoBar(InfoBarSeverity::Informational,
                            hstring{ ::MpcWin11::Core::L10n("set_upd_available_title") },
                            hstring{ ::MpcWin11::Core::L10n("set_upd_staging") + L" (" + info.Tag + L")" });
                    }
                    std::thread([weak, dispatcher, info = std::move(info), kind = std::move(kind)]()
                    {
                        std::wstring err;
                        bool ok = ::MpcWin11::Core::Updater::StageAndLaunchUpdate(info, kind, err, nullptr);
                        if (!dispatcher) return;
                        dispatcher.TryEnqueue([weak, ok, err, kind, tag = info.Tag]()
                        {
                            auto s2 = weak.get();
                            if (!s2) return;
                            if (ok)
                            {
                                if (kind == L"libmpv")
                                {
                                    s2->m_settingsStore.Data().InstalledLibMpvTag = tag;
                                    s2->m_settingsStore.Save();
                                }
                                s2->ShowInfoBar(InfoBarSeverity::Success,
                                    hstring{ ::MpcWin11::Core::L10n("set_upd_available_title") },
                                    hstring{ ::MpcWin11::Core::L10n("set_upd_restarting") });
                                s2->Close();
                            }
                            else
                            {
                                s2->ShowInfoBar(InfoBarSeverity::Error,
                                    hstring{ ::MpcWin11::Core::L10n("set_upd_failed") },
                                    hstring{ err });
                            }
                        });
                    }).detach();
                };

                if (res.App.UpdateAvailable)
                {
                    Button btn;
                    btn.Content(box_value(hstring{ ::MpcWin11::Core::L10n("set_upd_apply_btn") }));
                    btn.Click([startApply, info = res.App](IInspectable const&, RoutedEventArgs const&)
                    {
                        startApply(info, L"app");
                    });
                    strong->NotificationInfoBar().ActionButton(btn);
                    strong->ShowInfoBar(InfoBarSeverity::Informational,
                        hstring{ ::MpcWin11::Core::L10n("set_upd_available_title") },
                        hstring{ L"Lightgate Player " + res.App.Tag + L" (SHA256 verified)" });
                }
                else if (res.LibMpv.UpdateAvailable && (autoLibMpv || manual))
                {
                    Button btn;
                    btn.Content(box_value(hstring{ ::MpcWin11::Core::L10n("set_upd_apply_btn") }));
                    btn.Click([startApply, info = res.LibMpv](IInspectable const&, RoutedEventArgs const&)
                    {
                        startApply(info, L"libmpv");
                    });
                    strong->NotificationInfoBar().ActionButton(btn);
                    strong->ShowInfoBar(InfoBarSeverity::Informational,
                        hstring{ ::MpcWin11::Core::L10n("set_upd_available_title") },
                        hstring{ L"libmpv " + res.LibMpv.Tag + L" (SHA256 verified)" });
                }
                else if (res.MpcHc.UpdateAvailable)
                {
                    Button btn;
                    btn.Content(box_value(hstring{ ::MpcWin11::Core::L10n("set_upd_open_btn") }));
                    btn.Click([url = res.MpcHc.HtmlUrl](IInspectable const&, RoutedEventArgs const&)
                    {
                        ::MpcWin11::Core::Updater::OpenReleaseUrl(url);
                    });
                    strong->NotificationInfoBar().ActionButton(btn);
                    strong->ShowInfoBar(InfoBarSeverity::Informational,
                        hstring{ ::MpcWin11::Core::L10n("set_upd_available_title") },
                        hstring{ L"clsid2/mpc-hc " + res.MpcHc.Tag });
                }
                else if (manual)
                {
                    std::wstring summary = L"Lightgate Player " + std::wstring(::MpcWin11::Core::kAppVersion);
                    if (res.LibMpv.Valid) summary += L" | libmpv " + res.LibMpv.Tag;
                    if (res.MpcHc.Valid) summary += L" | mpc-hc " + res.MpcHc.Tag;
                    strong->NotificationInfoBar().ActionButton(nullptr);
                    strong->ShowInfoBar(InfoBarSeverity::Success,
                        hstring{ ::MpcWin11::Core::L10n("set_upd_up_to_date") },
                        hstring{ summary });
                }
            });
        }).detach();
    }

    void MainWindow::SeekSlider_ValueChanged(IInspectable const&, RangeBaseValueChangedEventArgs const& e)
    {
        if (m_isUpdatingSeekSlider)
        {
            return;
        }
        const double value = e.NewValue();
        m_lastPositionSeconds = value;

        // Any non-programmatic change is a user seek gesture (thumb drag,
        // slider keyboard, track click, accessibility set). The thumb
        // swallows PointerPressed/Released, so drag state is inferred here.
        // Time label previews immediately and throttled exact seeks below
        // show live frames; the final seek on CaptureLost/debounce expiry
        // keeps the previous semantics. This keeps time-pos updates from
        // fighting the thumb and avoids a seek per pointer-move pixel.
        m_isSeekDragging = true;
        if (m_seekDebounceTimer)
        {
            m_seekDebounceTimer.Stop();
            m_seekDebounceTimer.Start();
        }
        // Hold playback still while scrubbing so the position cannot run
        // ahead of the thumb between preview seeks. Restored on drag end.
        PauseForScrub();
        const int64_t curSecInt = static_cast<int64_t>(value);
        const int64_t durSecInt = static_cast<int64_t>(m_durationSeconds);
        if (curSecInt != m_lastDisplayedTimeSec || durSecInt != m_lastDisplayedDurSec)
        {
            m_lastDisplayedTimeSec = curSecInt;
            m_lastDisplayedDurSec = durSecInt;
            const bool forceHours = m_settingsStore.Data().TimeAlwaysShowHours || (m_durationSeconds >= 3600.0);
            std::wstring rightTime = m_settingsStore.Data().TimeShowRemaining && m_durationSeconds > 0.0
                ? (L"-" + FormatTime((m_durationSeconds - value) > 0.0 ? (m_durationSeconds - value) : 0.0, forceHours))
                : FormatTime(m_durationSeconds, forceHours);
            TimeTextBlock().Text(hstring{ FormatTime(value, forceHours) + L" / " + rightTime });
        }
        UpdateCurrentChapterLabel(value);
        UpdateChapterTickOcclusion(value);

        // Live scrub preview: fast keyframe seeks throttled to ~16 FPS (60ms) so the
        // video stays snappy and never stalls the decoder queue while scrubbing.
        const uint64_t now = GetTickCount64();
        const double minDelta = std::max(0.5, m_durationSeconds * 0.002);
        if (std::abs(value - m_lastPreviewSeekTarget) >= minDelta &&
            now >= m_lastPreviewSeekTickMs && (now - m_lastPreviewSeekTickMs) >= 60)
        {
            m_lastPreviewSeekTarget = value;
            m_lastPreviewSeekTickMs = now;
            ApplyScrubPreviewSeek(value);
        }
    }

    void MainWindow::VolumeSlider_ValueChanged(IInspectable const&, RangeBaseValueChangedEventArgs const& e)
    {
        if (m_isUpdatingVolumeSlider)
        {
            return;
        }
        m_settingsStore.Data().DefaultVolume = e.NewValue();
        if (m_useNativeMediaPlayer && m_mediaPlayer)
        {
            m_mediaPlayer.Volume(std::clamp(e.NewValue() / 100.0, 0.0, 1.0));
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
        auto items = PlaylistListView().SelectedItems();
        if (items && items.Size() > 1)
        {
            std::vector<uint32_t> indices;
            auto all = PlaylistListView().Items();
            for (uint32_t i = 0; i < items.Size(); ++i)
            {
                uint32_t idx = 0;
                if (all.IndexOf(items.GetAt(i), idx)) indices.push_back(idx);
            }
            std::sort(indices.begin(), indices.end(), std::greater<uint32_t>());
            for (uint32_t idx : indices)
            {
                m_playlistManager.RemoveAt(static_cast<size_t>(idx));
            }
            return;
        }
        int32_t selected = PlaylistListView().SelectedIndex();
        if (selected >= 0)
        {
            m_playlistManager.RemoveAt(static_cast<size_t>(selected));
        }
    }

    void MainWindow::PlaylistClear_Click(IInspectable const&, RoutedEventArgs const&)
    {
        m_playlistManager.Clear();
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
}
