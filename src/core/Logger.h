#pragma once

#include <string>
#include <string_view>

namespace MpcWin11::Core
{
    enum class LogLevel
    {
        Info,
        Warn,
        Error,
        Fatal
    };

    namespace Logger
    {
        void Initialize(std::wstring const& dataDir);
        std::wstring GetLogDirectory();
        std::wstring GetLogFilePath();
        std::wstring GetLastErrorSummary();
        void Log(LogLevel level, std::string_view tag, std::wstring const& message);
        void LogUtf8(LogLevel level, std::string_view tag, std::string_view message);
        void LogWin32Error(std::string_view tag, std::wstring const& context, unsigned long errorCode);
        std::wstring WriteCrashMinidump(void* exceptionPointers);
        bool ExportDiagnosticsBundle(std::wstring const& settingsPath, std::wstring const& outputZipPath);
    }
}
