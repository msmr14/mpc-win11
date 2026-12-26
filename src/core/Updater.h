#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace MpcWin11::Core
{
    struct ReleaseInfo
    {
        bool Valid{ false };
        bool UpdateAvailable{ false };
        std::wstring Tag;
        std::wstring HtmlUrl;
        std::wstring AssetName;
        std::wstring AssetUrl;
        std::wstring AssetSha256; // Lowercase 64-char hex, required for auto-apply
        uint64_t AssetSize{ 0 };
        std::wstring Error;
    };

    struct UpdateCheckResult
    {
        ReleaseInfo App;       // msmr14/lightgate-player self-update
        ReleaseInfo LibMpv;    // shinchiro/mpv-winbuild-cmake engine update (replaces LAV/MPC-VR)
        ReleaseInfo MpcHc;     // clsid2/mpc-hc upstream release tracker
    };

    class Updater
    {
    public:
        // Compares dotted version strings like "v1.0.2" vs "1.0.10" or dates "20261210".
        // Returns <0 if a<b, 0 if equal, >0 if a>b.
        static int CompareVersions(const std::wstring& a, const std::wstring& b);

        // Returns today's UTC date as YYYY-MM-DD.
        static std::wstring TodayIsoDate();

        // Checks all three upstream GitHub release endpoints synchronously (call on worker thread).
        static UpdateCheckResult CheckAllUpdates(
            const std::wstring& installedLibMpvTag,
            const std::wstring& trackedMpcHcTag);

        // Downloads assetUrl to destPath over HTTPS (WinHTTP), verifies exact SHA256 (BCrypt).
        // Returns false and deletes destPath on missing/mismatched SHA256 or network error.
        static bool DownloadAndVerifySha256(
            const std::wstring& url,
            const std::wstring& destPath,
            const std::wstring& expectedSha256,
            std::wstring& outError,
            std::function<void(int32_t pct)> onProgress = nullptr);

        // Downloads, verifies SHA256, and launches detached apply-update.ps1 to replace
        // MpcWin11 files (kind=L"app") or libmpv-2.dll (kind=L"libmpv") after this process exits.
        static bool StageAndLaunchUpdate(
            const ReleaseInfo& info,
            const std::wstring& kind,
            std::wstring& outError,
            std::function<void(int32_t pct)> onProgress = nullptr);

        // Opens a URL in the default browser via ShellExecuteW (HTTPS only).
        static bool OpenReleaseUrl(const std::wstring& url);
    };
}
