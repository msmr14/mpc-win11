#include "Logger.h"

#include <Windows.h>
#include <cstdio>
#include <mutex>

namespace MpcWin11::Core::Logger
{
    namespace
    {
        std::mutex s_mutex;
        std::wstring s_logDir;
        std::wstring s_logPath;
        std::wstring s_lastError;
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
}
