#include "Logger.h"
#include "AppVersion.h"

#include <Windows.h>
#include <DbgHelp.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>
#pragma comment(lib, "dbghelp.lib")

namespace MpcWin11::Core::Logger
{
    namespace
    {
        std::mutex s_mutex;
        std::wstring s_logDir;
        std::wstring s_logPath;
        std::wstring s_lastError;
        // Lock-free copy for SEH WriteCrashMinidump (must never lock std::mutex or allocate).
        wchar_t s_logDirRaw[1024]{};
        std::atomic<bool> s_logDirReady{ false };
        constexpr ULONGLONG kMaxLogBytes = 5ULL * 1024ULL * 1024ULL;

        std::string WideToUtf8(std::wstring_view wide)
        {
            if (wide.empty()) return {};
            int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
            if (n <= 0) return {};
            std::string out(static_cast<size_t>(n), '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
            return out;
        }

        std::wstring Utf8ToWide(std::string_view utf8)
        {
            if (utf8.empty()) return {};
            int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
            UINT cp = CP_UTF8;
            if (n <= 0)
            {
                cp = CP_ACP;
                n = MultiByteToWideChar(cp, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
            }
            if (n <= 0) return {};
            std::wstring out(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(cp, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
            return out;
        }

        const char* LevelName(LogLevel level)
        {
            switch (level)
            {
            case LogLevel::Info:  return "INFO";
            case LogLevel::Warn:  return "WARN";
            case LogLevel::Error: return "ERROR";
            case LogLevel::Fatal: return "FATAL";
            default:              return "INFO";
            }
        }

        void RotateIfNeededLocked()
        {
            if (s_logPath.empty()) return;
            WIN32_FILE_ATTRIBUTE_DATA data{};
            if (!GetFileAttributesExW(s_logPath.c_str(), GetFileExInfoStandard, &data))
            {
                return;
            }
            ULARGE_INTEGER sz{};
            sz.LowPart = data.nFileSizeLow;
            sz.HighPart = data.nFileSizeHigh;
            if (sz.QuadPart < kMaxLogBytes)
            {
                return;
            }
            std::wstring bak2 = s_logPath + L".2";
            std::wstring bak1 = s_logPath + L".1";
            DeleteFileW(bak2.c_str());
            MoveFileExW(bak1.c_str(), bak2.c_str(), MOVEFILE_REPLACE_EXISTING);
            MoveFileExW(s_logPath.c_str(), bak1.c_str(), MOVEFILE_REPLACE_EXISTING);
        }

        void WriteLineLocked(LogLevel level, std::string_view tag, std::string_view msgUtf8)
        {
            if (s_logPath.empty()) return;
            RotateIfNeededLocked();

            SYSTEMTIME st{};
            GetSystemTime(&st);
            char header[160]{};
            int hlen = std::snprintf(
                header, sizeof(header),
                "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ [%s] [%.*s] [T%lu] ",
                st.wYear, st.wMonth, st.wDay,
                st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                LevelName(level),
                static_cast<int>(tag.size()), tag.data(),
                GetCurrentThreadId());

            HANDLE h = CreateFileW(
                s_logPath.c_str(),
                FILE_APPEND_DATA,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                OPEN_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return;
            }

            DWORD written = 0;
            if (hlen > 0)
            {
                WriteFile(h, header, static_cast<DWORD>(hlen), &written, nullptr);
            }
            if (!msgUtf8.empty())
            {
                WriteFile(h, msgUtf8.data(), static_cast<DWORD>(msgUtf8.size()), &written, nullptr);
            }
            const char nl[] = "\r\n";
            WriteFile(h, nl, 2, &written, nullptr);
            CloseHandle(h);
        }
    }

    void Initialize(std::wstring const& dataDir)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (dataDir.empty()) return;
        s_logDir = dataDir + L"\\logs";
        wcsncpy_s(s_logDirRaw, s_logDir.c_str(), _TRUNCATE);
        s_logDirReady.store(true, std::memory_order_release);
        CreateDirectoryW(dataDir.c_str(), nullptr);
        CreateDirectoryW(s_logDir.c_str(), nullptr);
        s_logPath = s_logDir + L"\\mpc-win11.log";
    }

    std::wstring GetLogDirectory()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_logDir;
    }

    std::wstring GetLogFilePath()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_logPath;
    }

    std::wstring GetLastErrorSummary()
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        return s_lastError;
    }

    void Log(LogLevel level, std::string_view tag, std::wstring const& message)
    {
        std::string u8 = WideToUtf8(message);
        std::lock_guard<std::mutex> lock(s_mutex);
        if (level == LogLevel::Error || level == LogLevel::Fatal)
        {
            s_lastError = L"[" + Utf8ToWide(tag) + L"] " + message;
        }
        WriteLineLocked(level, tag, u8);
    }

    void LogUtf8(LogLevel level, std::string_view tag, std::string_view message)
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        if (level == LogLevel::Error || level == LogLevel::Fatal)
        {
            s_lastError = L"[" + Utf8ToWide(tag) + L"] " + Utf8ToWide(message);
        }
        WriteLineLocked(level, tag, message);
    }

    void LogWin32Error(std::string_view tag, std::wstring const& context, unsigned long errorCode)
    {
        wchar_t buf[512]{};
        DWORD len = FormatMessageW(
            FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr,
            errorCode,
            MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
            buf,
            static_cast<DWORD>(_countof(buf)),
            nullptr);
        std::wstring detail = (len > 0) ? std::wstring(buf, len) : L"Unknown Win32 error";
        while (!detail.empty() && (detail.back() == L'\r' || detail.back() == L'\n' || detail.back() == L' '))
        {
            detail.pop_back();
        }
        Log(LogLevel::Error, tag, context + L" (Win32 " + std::to_wstring(errorCode) + L": " + detail + L")");
    }

    std::wstring WriteCrashMinidump(void* exceptionPointers)
    {
        // Lock-free path: safe to call from an SEH unhandled-exception filter without risking deadlock.
        if (!s_logDirReady.load(std::memory_order_acquire) || s_logDirRaw[0] == L'\0')
        {
            return {};
        }
        CreateDirectoryW(s_logDirRaw, nullptr);

        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t dmpPath[1152]{};
        std::swprintf(dmpPath, _countof(dmpPath), L"%ls\\crash_%04u%02u%02u_%02u%02u%02u.dmp",
            s_logDirRaw, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

        HANDLE hFile = CreateFileW(dmpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return {};
        }
        MINIDUMP_EXCEPTION_INFORMATION mei{};
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = static_cast<PEXCEPTION_POINTERS>(exceptionPointers);
        mei.ClientPointers = FALSE;
        BOOL ok = MiniDumpWriteDump(
            GetCurrentProcess(),
            GetCurrentProcessId(),
            hFile,
            static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo),
            exceptionPointers ? &mei : nullptr,
            nullptr,
            nullptr);
        CloseHandle(hFile);
        if (!ok)
        {
            DeleteFileW(dmpPath);
            return {};
        }
        return std::wstring(dmpPath);
    }

    bool ExportDiagnosticsBundle(std::wstring const& settingsPath, std::wstring const& outputZipPath)
    {
        if (outputZipPath.empty()) return false;
        std::error_code ec;
        std::wstring logDir = GetLogDirectory();
        if (logDir.empty())
        {
            logDir = std::filesystem::path(settingsPath).parent_path().wstring() + L"\\logs";
        }
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t stamp[64]{};
        std::swprintf(stamp, _countof(stamp), L"diag_%04u%02u%02u_%02u%02u%02u",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

        std::filesystem::path tempRoot = std::filesystem::temp_directory_path(ec) / stamp;
        if (ec) return false;
        std::filesystem::create_directories(tempRoot, ec);
        if (ec) return false;

        // 1. Write system_info.txt
        {
            SYSTEM_INFO si{};
            GetNativeSystemInfo(&si);
            MEMORYSTATUSEX mem{};
            mem.dwLength = sizeof(mem);
            GlobalMemoryStatusEx(&mem);

            std::ofstream out(tempRoot / "system_info.txt", std::ios::binary);
            if (out.is_open())
            {
                out << "App: Lightgate Player v" << WideToUtf8(kAppVersion) << "\n";
                out << "CPU Cores: " << si.dwNumberOfProcessors << "\n";
                out << "RAM Total MB: " << (mem.ullTotalPhys / (1024ULL * 1024ULL)) << "\n";
                out << "RAM Free MB: " << (mem.ullAvailPhys / (1024ULL * 1024ULL)) << "\n";
                out << "Settings Path: " << WideToUtf8(settingsPath) << "\n";
                out << "Log Dir: " << WideToUtf8(logDir) << "\n";
                out << "Last Error: " << WideToUtf8(GetLastErrorSummary()) << "\n";
            }
        }

        // 2. Copy player logs + up to 3 most recent crash minidumps
        auto copyIfExists = [&](std::filesystem::path const& src) {
            if (std::filesystem::exists(src, ec) && std::filesystem::is_regular_file(src, ec))
            {
                std::filesystem::copy_file(src, tempRoot / src.filename(), std::filesystem::copy_options::overwrite_existing, ec);
            }
        };
        copyIfExists(std::filesystem::path(logDir) / L"mpc-win11.log");
        copyIfExists(std::filesystem::path(logDir) / L"mpc-win11.log.1");
        copyIfExists(std::filesystem::path(settingsPath).parent_path() / L"ai" / L"logs" / L"ai_pipeline.log");

        // Copy sanitized settings.json (strip proxy URL, IPC pipe, and user directory/filter paths)
        if (std::filesystem::exists(settingsPath, ec))
        {
            std::ifstream in(settingsPath, std::ios::binary);
            std::ofstream out(tempRoot / "settings_sanitized.json", std::ios::binary);
            std::string line;
            while (std::getline(in, line))
            {
                if (line.find("\"ytDlpProxy\"") != std::string::npos ||
                    line.find("\"ipcPipeName\"") != std::string::npos ||
                    line.find("\"lastOpenDirectory\"") != std::string::npos ||
                    line.find("\"screenshotDirectory\"") != std::string::npos ||
                    line.find("\"aiTranscriptDirectory\"") != std::string::npos ||
                    line.find("\"activeShaderPreset\"") != std::string::npos ||
                    line.find("\"customVideoFilter\"") != std::string::npos ||
                    line.find("\"customAudioFilter\"") != std::string::npos)
                {
                    continue;
                }
                out << line << "\n";
            }
        }

        // Copy up to 3 most recent crash_*.dmp files
        if (std::filesystem::exists(logDir, ec))
        {
            std::vector<std::filesystem::path> dumps;
            for (auto const& entry : std::filesystem::directory_iterator(logDir, ec))
            {
                if (!entry.is_regular_file(ec)) continue;
                if (entry.path().extension() == L".dmp")
                {
                    dumps.push_back(entry.path());
                }
            }
            std::sort(dumps.begin(), dumps.end(), [&](auto const& a, auto const& b) {
                return std::filesystem::last_write_time(a, ec) > std::filesystem::last_write_time(b, ec);
            });
            for (size_t i = 0; i < dumps.size() && i < 3; ++i)
            {
                copyIfExists(dumps[i]);
            }
        }

        // 3. Zip using Windows 11 built-in System32\tar.exe (absolute path prevents PATH hijacking)
        wchar_t sysDir[MAX_PATH]{};
        UINT sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);
        std::wstring tarExe = (sysLen > 0) ? (std::wstring(sysDir, sysLen) + L"\\tar.exe") : L"tar.exe";
        std::wstring cmd = L"\"" + tarExe + L"\" -a -c -f \"" + outputZipPath + L"\" -C \"" + tempRoot.wstring() + L"\" .";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        BOOL started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
        bool ok = false;
        if (started)
        {
            if (WaitForSingleObject(pi.hProcess, 15000) == WAIT_TIMEOUT)
            {
                TerminateProcess(pi.hProcess, 1);
            }
            DWORD exitCode = 1;
            GetExitCodeProcess(pi.hProcess, &exitCode);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            ok = (exitCode == 0) && std::filesystem::exists(outputZipPath, ec);
        }
        std::filesystem::remove_all(tempRoot, ec);
        return ok;
    }
}
