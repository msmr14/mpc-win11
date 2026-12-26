#include "Updater.h"
#include "AppVersion.h"
#include "Logger.h"

#include <Windows.h>
#include <appmodel.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace MpcWin11::Core
{
    namespace
    {
        std::wstring Utf8ToWideLocal(const std::string& s)
        {
            if (s.empty()) return {};
            int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
            if (n <= 0) return {};
            std::wstring w(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
            return w;
        }

        std::wstring ToLowerHex(const uint8_t* data, size_t len)
        {
            static constexpr wchar_t kHex[] = L"0123456789abcdef";
            std::wstring out;
            out.reserve(len * 2);
            for (size_t i = 0; i < len; ++i)
            {
                out.push_back(kHex[(data[i] >> 4) & 0xF]);
                out.push_back(kHex[data[i] & 0xF]);
            }
            return out;
        }

        std::wstring ToLower(std::wstring s)
        {
            for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
            return s;
        }

        std::wstring StripSha256Prefix(std::wstring digest)
        {
            digest = ToLower(std::move(digest));
            if (digest.rfind(L"sha256:", 0) == 0)
            {
                digest = digest.substr(7);
            }
            return digest;
        }

        std::vector<uint64_t> ParseNumericParts(const std::wstring& ver)
        {
            std::vector<uint64_t> parts;
            uint64_t cur = 0;
            bool inNum = false;
            for (wchar_t ch : ver)
            {
                if (ch >= L'0' && ch <= L'9')
                {
                    cur = cur * 10 + static_cast<uint64_t>(ch - L'0');
                    inNum = true;
                }
                else if (inNum)
                {
                    parts.push_back(cur);
                    cur = 0;
                    inNum = false;
                    if (ch == L'-' || ch == L'+') break;
                }
                else if (ch != L'v' && ch != L'V' && ch != L' ' && !parts.empty())
                {
                    break;
                }
            }
            if (inNum) parts.push_back(cur);
            return parts;
        }

        bool ParseHttpsUrl(const std::wstring& url, std::wstring& host, INTERNET_PORT& port, std::wstring& pathAndQuery)
        {
            URL_COMPONENTS uc{};
            uc.dwStructSize = sizeof(uc);
            wchar_t hostBuf[256]{};
            wchar_t pathBuf[2048]{};
            uc.lpszHostName = hostBuf;
            uc.dwHostNameLength = 256;
            uc.lpszUrlPath = pathBuf;
            uc.dwUrlPathLength = 2048;
            wchar_t extraBuf[1024]{};
            uc.lpszExtraInfo = extraBuf;
            uc.dwExtraInfoLength = 1024;
            if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc))
            {
                return false;
            }
            if (uc.nScheme != INTERNET_SCHEME_HTTPS)
            {
                return false;
            }
            host = hostBuf;
            port = uc.nPort ? uc.nPort : INTERNET_DEFAULT_HTTPS_PORT;
            pathAndQuery = std::wstring(pathBuf) + extraBuf;
            if (pathAndQuery.empty()) pathAndQuery = L"/";
            return !host.empty();
        }

        bool IsPackagedAppRuntime()
        {
            UINT32 len = 0;
            LONG rc = GetCurrentPackageFullName(&len, nullptr);
            return rc == ERROR_INSUFFICIENT_BUFFER;
        }

        bool IsAllowedDownloadHost(const std::wstring& host)
        {
            const std::wstring h = ToLower(host);
            return h == L"github.com" || h == L"api.github.com" || h == L"objects.githubusercontent.com" || h == L"release-assets.githubusercontent.com";
        }

        bool WinHttpGetString(const std::wstring& url, std::string& outBody, std::wstring& outError)
        {
            std::wstring host, path;
            INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
            if (!ParseHttpsUrl(url, host, port, path) || !IsAllowedDownloadHost(host))
            {
                outError = L"Invalid or disallowed HTTPS URL";
                return false;
            }

            HINTERNET hSession = WinHttpOpen(L"LightgatePlayer-updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!hSession)
            {
                outError = L"WinHttpOpen failed";
                return false;
            }
            WinHttpSetTimeouts(hSession, 8000, 8000, 10000, 15000);
            DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
            WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
            DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
            WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

            HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
            HINTERNET hRequest = hConnect ? WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
            bool ok = false;
            if (hRequest)
            {
                const wchar_t* headers = L"Accept: application/vnd.github+json\r\n";
                if (WinHttpSendRequest(hRequest, headers, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                    WinHttpReceiveResponse(hRequest, nullptr))
                {
                    DWORD status = 0;
                    DWORD statusLen = sizeof(status);
                    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusLen, WINHTTP_NO_HEADER_INDEX);
                    if (status == 200)
                    {
                        outBody.clear();
                        DWORD avail = 0;
                        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0)
                        {
                            if (outBody.size() + avail > 2 * 1024 * 1024)
                            {
                                outError = L"Response exceeded 2 MB limit";
                                break;
                            }
                            size_t off = outBody.size();
                            outBody.resize(off + avail);
                            DWORD read = 0;
                            if (!WinHttpReadData(hRequest, outBody.data() + off, avail, &read))
                            {
                                break;
                            }
                            outBody.resize(off + read);
                        }
                        ok = outError.empty() && !outBody.empty();
                    }
                    else
                    {
                        outError = L"HTTP " + std::to_wstring(status);
                    }
                }
                else
                {
                    outError = L"WinHTTP request failed (err " + std::to_wstring(GetLastError()) + L")";
                }
            }
            if (hRequest) WinHttpCloseHandle(hRequest);
            if (hConnect) WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return ok;
        }

        std::wstring GetStringField(winrt::Windows::Data::Json::JsonObject const& obj, const wchar_t* key)
        {
            if (obj.HasKey(key))
            {
                auto val = obj.Lookup(key);
                if (val.ValueType() == winrt::Windows::Data::Json::JsonValueType::String)
                {
                    return std::wstring{ val.GetString().c_str() };
                }
            }
            return {};
        }

        uint64_t GetUintField(winrt::Windows::Data::Json::JsonObject const& obj, const wchar_t* key)
        {
            if (obj.HasKey(key))
            {
                auto val = obj.Lookup(key);
                if (val.ValueType() == winrt::Windows::Data::Json::JsonValueType::Number)
                {
                    double d = val.GetNumber();
                    if (d > 0.0) return static_cast<uint64_t>(d);
                }
            }
            return 0;
        }

        ReleaseInfo FetchLatestRelease(const wchar_t* repo, std::function<bool(std::wstring const&)> assetMatcher)
        {
            ReleaseInfo info{};
            std::string body;
            std::wstring url = std::wstring(L"https://api.github.com/repos/") + repo + L"/releases/latest";
            if (!WinHttpGetString(url, body, info.Error))
            {
                return info;
            }
            winrt::Windows::Data::Json::JsonObject root{ nullptr };
            if (!winrt::Windows::Data::Json::JsonObject::TryParse(Utf8ToWideLocal(body), root) || !root)
            {
                info.Error = L"Failed to parse GitHub release JSON";
                return info;
            }
            info.Tag = GetStringField(root, L"tag_name");
            info.HtmlUrl = GetStringField(root, L"html_url");
            info.Valid = !info.Tag.empty();

            if (assetMatcher && root.HasKey(L"assets"))
            {
                auto assetsVal = root.Lookup(L"assets");
                if (assetsVal.ValueType() == winrt::Windows::Data::Json::JsonValueType::Array)
                {
                    auto arr = assetsVal.GetArray();
                    for (auto const& item : arr)
                    {
                        if (item.ValueType() != winrt::Windows::Data::Json::JsonValueType::Object) continue;
                        auto a = item.GetObject();
                        std::wstring name = GetStringField(a, L"name");
                        if (assetMatcher(name))
                        {
                            info.AssetName = name;
                            info.AssetUrl = GetStringField(a, L"browser_download_url");
                            info.AssetSha256 = StripSha256Prefix(GetStringField(a, L"digest"));
                            info.AssetSize = GetUintField(a, L"size");
                            break;
                        }
                    }
                }
            }
            return info;
        }

        std::wstring GetUpdateStagingDir()
        {
            wchar_t localApp[MAX_PATH]{};
            DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
            std::filesystem::path root = (n > 0 && n < MAX_PATH)
                ? (std::filesystem::path(localApp) / L"MpcWin11" / L"update")
                : (std::filesystem::temp_directory_path() / L"MpcWin11" / L"update");
            std::error_code ec;
            std::filesystem::create_directories(root, ec);
            return root.wstring();
        }
    }

    int Updater::CompareVersions(const std::wstring& a, const std::wstring& b)
    {
        auto pa = ParseNumericParts(a);
        auto pb = ParseNumericParts(b);
        const size_t n = std::max(pa.size(), pb.size());
        for (size_t i = 0; i < n; ++i)
        {
            const uint64_t va = i < pa.size() ? pa[i] : 0;
            const uint64_t vb = i < pb.size() ? pb[i] : 0;
            if (va < vb) return -1;
            if (va > vb) return 1;
        }
        return 0;
    }

    std::wstring Updater::TodayIsoDate()
    {
        SYSTEMTIME st{};
        GetSystemTime(&st);
        wchar_t buf[16]{};
        swprintf_s(buf, L"%04u-%02u-%02u", st.wYear, st.wMonth, st.wDay);
        return buf;
    }

    UpdateCheckResult Updater::CheckAllUpdates(
        const std::wstring& installedLibMpvTag,
        const std::wstring& trackedMpcHcTag)
    {
        UpdateCheckResult res{};

        // 1. Self-update (msmr14/lightgate-player)
        res.App = FetchLatestRelease(kAppRepo, [](std::wstring const& name)
        {
            auto l = ToLower(name);
#if defined(_M_ARM64)
            return l.find(L"win-arm64") != std::wstring::npos && l.ends_with(L".zip");
#else
            return l.find(L"win-x64") != std::wstring::npos && l.ends_with(L".zip");
#endif
        });
        if (res.App.Valid)
        {
            res.App.UpdateAvailable = (CompareVersions(res.App.Tag, kAppVersion) > 0) && !res.App.AssetUrl.empty();
        }

        // 2. libmpv engine update (architecture-matched; generic x86_64 avoids AVX2 requirement)
        res.LibMpv = FetchLatestRelease(kLibMpvRepo, [](std::wstring const& name)
        {
            auto l = ToLower(name);
#if defined(_M_ARM64)
            return l.rfind(L"mpv-dev-aarch64-", 0) == 0 && l.ends_with(L".7z");
#else
            return l.rfind(L"mpv-dev-x86_64-", 0) == 0 &&
                   l.find(L"-v3-") == std::wstring::npos &&
                   l.ends_with(L".7z");
#endif
        });
        if (res.LibMpv.Valid && !res.LibMpv.AssetUrl.empty())
        {
            const std::wstring effectiveTag = installedLibMpvTag.empty() ? L"20261210" : installedLibMpvTag;
            res.LibMpv.UpdateAvailable = (CompareVersions(res.LibMpv.Tag, effectiveTag) > 0);
        }

        // 3. Upstream clsid2/mpc-hc tracker
        res.MpcHc = FetchLatestRelease(kUpstreamMpcHcRepo, nullptr);
        if (res.MpcHc.Valid)
        {
            const std::wstring baseline = trackedMpcHcTag.empty() ? kUpstreamMpcHcBaseline : trackedMpcHcTag;
            res.MpcHc.UpdateAvailable = (CompareVersions(res.MpcHc.Tag, baseline) > 0);
        }

        Logger::Log(LogLevel::Info, "Updater",
            L"Check done: app=" + res.App.Tag + (res.App.UpdateAvailable ? L"(NEW)" : L"") +
            L" libmpv=" + res.LibMpv.Tag + (res.LibMpv.UpdateAvailable ? L"(NEW)" : L"") +
            L" mpchc=" + res.MpcHc.Tag + (res.MpcHc.UpdateAvailable ? L"(NEW)" : L""));
        return res;
    }

    bool Updater::DownloadAndVerifySha256(
        const std::wstring& url,
        const std::wstring& destPath,
        const std::wstring& expectedSha256,
        std::wstring& outError,
        std::function<void(int32_t pct)> onProgress)
    {
        const std::wstring expected = StripSha256Prefix(expectedSha256);
        if (expected.size() != 64)
        {
            outError = L"Missing or invalid SHA256 digest from GitHub release";
            return false;
        }
        std::wstring host, path;
        INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
        if (!ParseHttpsUrl(url, host, port, path))
        {
            outError = L"Invalid HTTPS download URL";
            return false;
        }

        std::filesystem::path dst{ destPath };
        std::error_code ec;
        std::filesystem::create_directories(dst.parent_path(), ec);
        std::filesystem::path partPath = dst.wstring() + L".part";

        HINTERNET hSession = WinHttpOpen(L"LightgatePlayer-updater/1.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) { outError = L"WinHttpOpen failed"; return false; }
        WinHttpSetTimeouts(hSession, 10000, 10000, 15000, 60000);
        DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));

        HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
        HINTERNET hRequest = hConnect ? WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        if (hRequest)
        {
            WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));
        }

        bool ok = false;
        BCRYPT_ALG_HANDLE hAlg = nullptr;
        BCRYPT_HASH_HANDLE hHash = nullptr;
        HANDLE hFile = INVALID_HANDLE_VALUE;

        do
        {
            if (!hRequest ||
                !WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                !WinHttpReceiveResponse(hRequest, nullptr))
            {
                outError = L"Download request failed";
                break;
            }
            DWORD status = 0, statusLen = sizeof(status);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusLen, WINHTTP_NO_HEADER_INDEX);
            if (status != 200)
            {
                outError = L"Download HTTP " + std::to_wstring(status);
                break;
            }

            uint64_t totalBytes = 0;
            wchar_t clBuf[64]{};
            DWORD clLen = sizeof(clBuf);
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH,
                    WINHTTP_HEADER_NAME_BY_INDEX, clBuf, &clLen, WINHTTP_NO_HEADER_INDEX))
            {
                totalBytes = _wcstoui64(clBuf, nullptr, 10);
            }
            if (totalBytes > 512ULL * 1024 * 1024)
            {
                outError = L"Download exceeds 512 MB safety limit";
                break;
            }

            if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0 ||
                BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) != 0)
            {
                outError = L"Failed to initialize SHA256 verifier";
                break;
            }

            hFile = CreateFileW(partPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile == INVALID_HANDLE_VALUE)
            {
                outError = L"Failed to create staging file";
                break;
            }

            std::vector<uint8_t> buf(64 * 1024);
            uint64_t done = 0;
            int32_t lastPct = -1;
            bool ioOk = true;
            DWORD read = 0;
            while (WinHttpReadData(hRequest, buf.data(), static_cast<DWORD>(buf.size()), &read) && read > 0)
            {
                if (done + read > 512ULL * 1024 * 1024) { outError = L"Download exceeded safety limit"; ioOk = false; break; }
                DWORD written = 0;
                if (!WriteFile(hFile, buf.data(), read, &written, nullptr) || written != read)
                {
                    outError = L"Disk write failed during download";
                    ioOk = false;
                    break;
                }
                BCryptHashData(hHash, buf.data(), read, 0);
                done += read;
                if (onProgress && totalBytes > 0)
                {
                    int32_t pct = static_cast<int32_t>(std::min<uint64_t>(99, (done * 100) / totalBytes));
                    if (pct != lastPct) { lastPct = pct; onProgress(pct); }
                }
            }
            CloseHandle(hFile);
            hFile = INVALID_HANDLE_VALUE;
            if (!ioOk) break;

            uint8_t digest[32]{};
            if (BCryptFinishHash(hHash, digest, 32, 0) != 0)
            {
                outError = L"SHA256 finalization failed";
                break;
            }
            const std::wstring actual = ToLowerHex(digest, 32);
            if (actual != expected)
            {
                outError = L"SHA256 mismatch (expected " + expected.substr(0, 12) + L"..., got " + actual.substr(0, 12) + L"...)";
                Logger::Log(LogLevel::Error, "Updater", outError);
                break;
            }

            if (!MoveFileExW(partPath.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            {
                outError = L"Failed to finalize downloaded archive";
                break;
            }
            if (onProgress) onProgress(100);
            ok = true;
        } while (false);

        if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
        if (hHash) BCryptDestroyHash(hHash);
        if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
        if (hRequest) WinHttpCloseHandle(hRequest);
        if (hConnect) WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);

        if (!ok)
        {
            std::filesystem::remove(partPath, ec);
            std::filesystem::remove(dst, ec);
        }
        return ok;
    }

    bool Updater::StageAndLaunchUpdate(
        const ReleaseInfo& info,
        const std::wstring& kind,
        std::wstring& outError,
        std::function<void(int32_t pct)> onProgress)
    {
        if (IsPackagedAppRuntime())
        {
            outError = L"Self-update is disabled in Microsoft Store builds (updates arrive via Microsoft Store).";
            return false;
        }
        if (!info.Valid || info.AssetUrl.empty() || info.AssetName.empty())
        {
            outError = L"No valid release asset to download";
            return false;
        }
        std::wstring exeBuf(32768, L'\0');
        DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf.data(), static_cast<DWORD>(exeBuf.size()));
        exeBuf.resize(exeLen);
        std::filesystem::path appDir = std::filesystem::path(exeBuf).parent_path();
        std::filesystem::path helperScript = appDir / L"scripts" / L"apply-update.ps1";
        std::error_code ec;
        if (!std::filesystem::is_regular_file(helperScript, ec))
        {
            outError = L"Missing update helper script: " + helperScript.wstring();
            return false;
        }

        std::filesystem::path stagingDir = GetUpdateStagingDir();
        std::filesystem::path archivePath = stagingDir / info.AssetName;
        if (!DownloadAndVerifySha256(info.AssetUrl, archivePath.wstring(), info.AssetSha256, outError, onProgress))
        {
            return false;
        }

        std::wstring sysDir(MAX_PATH, L'\0');
        UINT sysLen = GetSystemDirectoryW(sysDir.data(), MAX_PATH);
        std::wstring psExe = (sysLen > 0) ? (std::wstring(sysDir.data(), sysLen) + L"\\WindowsPowerShell\\v1.0\\powershell.exe") : L"powershell.exe";
        std::wstring cmd =
            L"\"" + psExe + L"\" -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" +
            helperScript.wstring() + L"\" -PidToWait " + std::to_wstring(GetCurrentProcessId()) +
            L" -Kind \"" + kind + L"\" -Archive \"" + archivePath.wstring() +
            L"\" -TargetDir \"" + appDir.wstring() + L"\" -RelaunchExe \"" + exeBuf + L"\"";

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::wstring mutCmd = cmd;
        if (!CreateProcessW(nullptr, mutCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi))
        {
            outError = L"Failed to start update applier (Win32 " + std::to_wstring(GetLastError()) + L")";
            return false;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Logger::Log(LogLevel::Info, "Updater", L"Launched update swapper: kind=" + kind + L" tag=" + info.Tag);
        return true;
    }

    bool Updater::OpenReleaseUrl(const std::wstring& url)
    {
        if (url.rfind(L"https://", 0) != 0)
        {
            return false;
        }
        auto rc = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        return rc > 32;
    }
}
