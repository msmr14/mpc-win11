#include "SettingsStore.h"

#include <Windows.h>
#include <ShlObj.h>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace MpcWin11::Config
{
    SettingsStore::SettingsStore(bool forcePortable)
    {
        std::wstring exeDir = GetExecutableDirectory();
        std::wstring flagPath = exeDir + L"\\portable.flag";
        m_portable = forcePortable || FileExists(flagPath);

        if (m_portable)
        {
            m_dataDir = exeDir;
        }
        else
        {
            m_dataDir = GetLocalAppDataDirectory() + L"\\MpcWin11";
            CreateDirectoryW(m_dataDir.c_str(), nullptr);
        }

        m_settingsPath = m_dataDir + L"\\settings.json";
    }

    bool SettingsStore::IsPortable() const
    {
        return m_portable;
    }

    std::wstring SettingsStore::GetSettingsFilePath() const
    {
        return m_settingsPath;
    }

    std::wstring SettingsStore::GetDataDirectory() const
    {
        return m_dataDir;
    }

    AppSettings& SettingsStore::Data()
    {
        return m_settings;
    }

    const AppSettings& SettingsStore::Data() const
    {
        return m_settings;
    }

    std::wstring SettingsStore::GetExecutableDirectory()
    {
        wchar_t buffer[MAX_PATH] = {};
        DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        std::wstring full(buffer, len);
        size_t pos = full.find_last_of(L"\\/");
        return (pos == std::wstring::npos) ? full : full.substr(0, pos);
    }

    std::wstring SettingsStore::GetLocalAppDataDirectory()
    {
        PWSTR path = nullptr;
        std::wstring result;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path)) && path)
        {
            result = path;
            CoTaskMemFree(path);
        }
        return result;
    }

    bool SettingsStore::FileExists(const std::wstring& path)
    {
        DWORD attrs = GetFileAttributesW(path.c_str());
        return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
    }

    std::string SettingsStore::WideToUtf8(const std::wstring& wide)
    {
        if (wide.empty())
        {
            return {};
        }
        int required = WideCharToMultiByte(
            CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
            nullptr, 0, nullptr, nullptr);
        if (required <= 0)
        {
            return {};
        }
        std::string utf8(static_cast<size_t>(required), '\0');
        WideCharToMultiByte(
            CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
            utf8.data(), required, nullptr, nullptr);
        return utf8;
    }

    std::wstring SettingsStore::Utf8ToWide(const std::string& utf8)
    {
        if (utf8.empty())
        {
            return {};
        }
        int required = MultiByteToWideChar(
            CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
            nullptr, 0);
        if (required <= 0)
        {
            return {};
        }
        std::wstring wide(static_cast<size_t>(required), L'\0');
        MultiByteToWideChar(
            CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
            wide.data(), required);
        return wide;
    }

    std::string SettingsStore::EscapeJson(const std::string& raw)
    {
        std::string out;
        out.reserve(raw.size() + 8);
        for (char c : raw)
        {
            switch (c)
            {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
            }
        }
        return out;
    }

    bool SettingsStore::Load()
    {
        std::ifstream file(m_settingsPath, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }

        // Deterministic flat key/value parser for settings.json.
        std::string line;
        std::unordered_map<std::string, std::string> kv;
        while (std::getline(file, line))
        {
            size_t k1 = line.find('\"');
            if (k1 == std::string::npos)
            {
                continue;
            }
            size_t k2 = line.find('\"', k1 + 1);
            if (k2 == std::string::npos)
            {
                continue;
            }
            size_t colon = line.find(':', k2 + 1);
            if (colon == std::string::npos)
            {
                continue;
            }
            std::string key = line.substr(k1 + 1, k2 - k1 - 1);
            std::string val = line.substr(colon + 1);

            while (!val.empty() && (val.front() == ' ' || val.front() == '\t'))
            {
                val.erase(val.begin());
            }
            while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ',' || val.back() == ' '))
            {
                val.pop_back();
            }

            if (val.size() >= 2 && val.front() == '\"' && val.back() == '\"')
            {
                std::string inner = val.substr(1, val.size() - 2);
                std::string unescaped;
                for (size_t i = 0; i < inner.size(); ++i)
                {
                    if (inner[i] == '\\' && i + 1 < inner.size())
                    {
                        char n = inner[++i];
                        switch (n)
                        {
                        case '\"': unescaped.push_back('\"'); break;
                        case '\\': unescaped.push_back('\\'); break;
                        case 'n': unescaped.push_back('\n'); break;
                        case 'r': unescaped.push_back('\r'); break;
                        case 't': unescaped.push_back('\t'); break;
                        default: unescaped.push_back(n); break;
                        }
                    }
                    else
                    {
                        unescaped.push_back(inner[i]);
                    }
                }
                kv[key] = unescaped;
            }
            else
            {
                kv[key] = val;
            }
        }

        auto getBool = [&](const char* key, bool& target) {
            if (auto it = kv.find(key); it != kv.end())
            {
                target = (it->second == "true");
            }
        };
        auto getInt = [&](const char* key, int32_t& target) {
            if (auto it = kv.find(key); it != kv.end())
            {
                try { target = std::stoi(it->second); } catch (...) {}
            }
        };
        auto getDouble = [&](const char* key, double& target) {
            if (auto it = kv.find(key); it != kv.end())
            {
                try { target = std::stod(it->second); } catch (...) {}
            }
        };
        auto getString = [&](const char* key, std::wstring& target) {
            if (auto it = kv.find(key); it != kv.end())
            {
                target = Utf8ToWide(it->second);
            }
        };

        getInt("schemaVersion", m_settings.SchemaVersion);
        getString("preferredBackend", m_settings.PreferredBackend);
        getDouble("defaultVolume", m_settings.DefaultVolume);
        getBool("muted", m_settings.Muted);
        getBool("rememberPosition", m_settings.RememberPosition);
        getBool("autoPlayOnOpen", m_settings.AutoPlayOnOpen);
        getString("hardwareDecoding", m_settings.HardwareDecoding);
        getString("activeShaderPreset", m_settings.ActiveShaderPreset);
        getBool("alwaysOnTop", m_settings.AlwaysOnTop);
        getBool("useMicaBackdrop", m_settings.UseMicaBackdrop);
        getBool("showSeekBar", m_settings.ShowSeekBar);
        getBool("showControls", m_settings.ShowControls);
        getBool("showPlaylistPanel", m_settings.ShowPlaylistPanel);
        getBool("showLegacyMenuBar", m_settings.ShowLegacyMenuBar);
        getInt("windowWidth", m_settings.WindowWidth);
        getInt("windowHeight", m_settings.WindowHeight);
        getString("lastOpenDirectory", m_settings.LastOpenDirectory);

        return true;
    }

    bool SettingsStore::Save() const
    {
        if (!m_portable)
        {
            CreateDirectoryW(m_dataDir.c_str(), nullptr);
        }

        std::ostringstream out;
        out << "{\n";
        out << "  \"schemaVersion\": " << m_settings.SchemaVersion << ",\n";
        out << "  \"preferredBackend\": \"" << EscapeJson(WideToUtf8(m_settings.PreferredBackend)) << "\",\n";
        out << "  \"defaultVolume\": " << m_settings.DefaultVolume << ",\n";
        out << "  \"muted\": " << (m_settings.Muted ? "true" : "false") << ",\n";
        out << "  \"rememberPosition\": " << (m_settings.RememberPosition ? "true" : "false") << ",\n";
        out << "  \"autoPlayOnOpen\": " << (m_settings.AutoPlayOnOpen ? "true" : "false") << ",\n";
        out << "  \"hardwareDecoding\": \"" << EscapeJson(WideToUtf8(m_settings.HardwareDecoding)) << "\",\n";
        out << "  \"activeShaderPreset\": \"" << EscapeJson(WideToUtf8(m_settings.ActiveShaderPreset)) << "\",\n";
        out << "  \"alwaysOnTop\": " << (m_settings.AlwaysOnTop ? "true" : "false") << ",\n";
        out << "  \"useMicaBackdrop\": " << (m_settings.UseMicaBackdrop ? "true" : "false") << ",\n";
        out << "  \"showSeekBar\": " << (m_settings.ShowSeekBar ? "true" : "false") << ",\n";
        out << "  \"showControls\": " << (m_settings.ShowControls ? "true" : "false") << ",\n";
        out << "  \"showPlaylistPanel\": " << (m_settings.ShowPlaylistPanel ? "true" : "false") << ",\n";
        out << "  \"showLegacyMenuBar\": " << (m_settings.ShowLegacyMenuBar ? "true" : "false") << ",\n";
        out << "  \"windowWidth\": " << m_settings.WindowWidth << ",\n";
        out << "  \"windowHeight\": " << m_settings.WindowHeight << ",\n";
        out << "  \"lastOpenDirectory\": \"" << EscapeJson(WideToUtf8(m_settings.LastOpenDirectory)) << "\"\n";
        out << "}\n";

        std::wstring tmpPath = m_settingsPath + L".tmp";
        {
            std::ofstream file(tmpPath, std::ios::binary | std::ios::trunc);
            if (!file.is_open())
            {
                return false;
            }
            std::string body = out.str();
            file.write(body.data(), static_cast<std::streamsize>(body.size()));
            file.flush();
            if (!file.good())
            {
                return false;
            }
        }

        return MoveFileExW(tmpPath.c_str(), m_settingsPath.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    }
}
