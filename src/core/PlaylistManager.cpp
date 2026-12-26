#include "PlaylistManager.h"

#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>

namespace MpcWin11::Core
{
    namespace
    {
        std::string WideToUtf8(const std::wstring& wide)
        {
            if (wide.empty())
            {
                return {};
            }
            int size = WideCharToMultiByte(
                CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                nullptr, 0, nullptr, nullptr);
            if (size <= 0)
            {
                return {};
            }
            std::string utf8(static_cast<size_t>(size), '\0');
            WideCharToMultiByte(
                CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                utf8.data(), size, nullptr, nullptr);
            return utf8;
        }

        std::wstring Utf8ToWide(const std::string& utf8)
        {
            if (utf8.empty())
            {
                return {};
            }
            int size = MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, utf8.c_str(), static_cast<int>(utf8.size()),
                nullptr, 0);
            UINT cp = CP_UTF8;
            if (size <= 0)
            {
                // Fallback for legacy Windows-1251 / ACP .m3u/.pls playlists
                cp = CP_ACP;
                size = MultiByteToWideChar(
                    cp, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                    nullptr, 0);
            }
            if (size <= 0)
            {
                return {};
            }
            std::wstring wide(static_cast<size_t>(size), L'\0');
            MultiByteToWideChar(
                cp, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                wide.data(), size);
            return wide;
        }

        std::string ReadFileAsUtf8(const std::wstring& filePath)
        {
            std::ifstream file(std::filesystem::path(filePath), std::ios::binary);
            if (!file.is_open()) return {};
            std::string raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            if (raw.size() >= 2 &&
                static_cast<unsigned char>(raw[0]) == 0xFF &&
                static_cast<unsigned char>(raw[1]) == 0xFE)
            {
                // UTF-16 LE BOM
                size_t wcCount = (raw.size() - 2) / 2;
                std::wstring ws(wcCount, L'\0');
                std::copy_n(raw.data() + 2, wcCount * 2, reinterpret_cast<char*>(ws.data()));
                return WideToUtf8(ws);
            }
            if (raw.size() >= 2 &&
                static_cast<unsigned char>(raw[0]) == 0xFE &&
                static_cast<unsigned char>(raw[1]) == 0xFF)
            {
                // UTF-16 BE BOM
                size_t wcCount = (raw.size() - 2) / 2;
                std::wstring ws(wcCount, L'\0');
                for (size_t i = 0; i < wcCount; ++i)
                {
                    unsigned char hi = static_cast<unsigned char>(raw[2 + i * 2]);
                    unsigned char lo = static_cast<unsigned char>(raw[2 + i * 2 + 1]);
                    ws[i] = static_cast<wchar_t>((hi << 8) | lo);
                }
                return WideToUtf8(ws);
            }
            if (raw.size() >= 3 &&
                static_cast<unsigned char>(raw[0]) == 0xEF &&
                static_cast<unsigned char>(raw[1]) == 0xBB &&
                static_cast<unsigned char>(raw[2]) == 0xBF)
            {
                raw.erase(0, 3);
            }
            return raw;
        }

        std::wstring ResolvePlaylistEntryPath(const std::wstring& playlistDir, const std::wstring& rawEntry)
        {
            std::wstring entry = rawEntry;
            // Decode simple file:/// URI
            if (entry.size() > 8 && entry.rfind(L"file:///", 0) == 0)
            {
                entry = entry.substr(8);
                std::wstring decoded;
                decoded.reserve(entry.size());
                for (size_t i = 0; i < entry.size(); ++i)
                {
                    if (entry[i] == L'%' && i + 2 < entry.size())
                    {
                        auto hex = [](wchar_t c) -> int {
                            if (c >= L'0' && c <= L'9') return c - L'0';
                            if (c >= L'a' && c <= L'f') return c - L'a' + 10;
                            if (c >= L'A' && c <= L'F') return c - L'A' + 10;
                            return -1;
                        };
                        int h1 = hex(entry[i + 1]);
                        int h2 = hex(entry[i + 2]);
                        if (h1 >= 0 && h2 >= 0)
                        {
                            decoded.push_back(static_cast<wchar_t>((h1 << 4) | h2));
                            i += 2;
                            continue;
                        }
                    }
                    decoded.push_back(entry[i] == L'/' ? L'\\' : entry[i]);
                }
                return decoded;
            }
            if (entry.find(L"://") != std::wstring::npos)
            {
                return entry;
            }
            std::filesystem::path ep(entry);
            if (ep.is_relative() && !playlistDir.empty())
            {
                return (std::filesystem::path(playlistDir) / ep).lexically_normal().wstring();
            }
            return entry;
        }

        std::string XmlUnescape(std::string s)
        {
            auto replaceAll = [&](const std::string& from, const std::string& to) {
                size_t pos = 0;
                while ((pos = s.find(from, pos)) != std::string::npos)
                {
                    s.replace(pos, from.size(), to);
                    pos += to.size();
                }
            };
            replaceAll("&amp;", "&");
            replaceAll("&lt;", "<");
            replaceAll("&gt;", ">");
            replaceAll("&quot;", "\"");
            replaceAll("&apos;", "'");
            return s;
        }

        std::string Trim(const std::string& s)
        {
            size_t start = 0;
            while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n'))
            {
                ++start;
            }
            size_t end = s.size();
            while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n'))
            {
                --end;
            }
            return s.substr(start, end - start);
        }
    }

    void PlaylistManager::SetOnChanged(ChangeCallback callback)
    {
        m_onChanged = std::move(callback);
    }

    void PlaylistManager::NotifyChanged()
    {
        if (m_onChanged)
        {
            m_onChanged();
        }
    }

    std::wstring PlaylistManager::ExtractDisplayTitle(const std::wstring& pathOrUri)
    {
        size_t pos = pathOrUri.find_last_of(L"\\/");
        if (pos == std::wstring::npos || pos + 1 >= pathOrUri.size())
        {
            return pathOrUri;
        }
        return pathOrUri.substr(pos + 1);
    }

    bool PlaylistManager::EndsWithInsensitive(const std::wstring& str, const std::wstring& suffix)
    {
        if (suffix.size() > str.size())
        {
            return false;
        }
        return std::equal(
            suffix.rbegin(), suffix.rend(), str.rbegin(),
            [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
    }

    void PlaylistManager::Clear()
    {
        m_items.clear();
        m_currentIndex.reset();
        m_shuffleHistory.clear();
        NotifyChanged();
    }

    void PlaylistManager::Add(const std::wstring& pathOrUri, const std::wstring& displayTitle)
    {
        if (pathOrUri.empty())
        {
            return;
        }
        PlaylistItem item;
        item.PathOrUri = pathOrUri;
        item.DisplayTitle = displayTitle.empty() ? ExtractDisplayTitle(pathOrUri) : displayTitle;
        m_items.push_back(std::move(item));
        if (!m_currentIndex.has_value())
        {
            m_currentIndex = 0;
        }
        NotifyChanged();
    }

    bool PlaylistManager::RemoveAt(size_t index)
    {
        if (index >= m_items.size())
        {
            return false;
        }
        m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(index));
        if (m_items.empty())
        {
            m_currentIndex.reset();
        }
        else if (m_currentIndex.has_value())
        {
            if (*m_currentIndex >= m_items.size())
            {
                m_currentIndex = m_items.size() - 1;
            }
            else if (index < *m_currentIndex)
            {
                --(*m_currentIndex);
            }
        }
        NotifyChanged();
        return true;
    }

    bool PlaylistManager::Move(size_t fromIndex, size_t toIndex)
    {
        if (fromIndex >= m_items.size() || toIndex >= m_items.size() || fromIndex == toIndex)
        {
            return false;
        }
        PlaylistItem item = std::move(m_items[fromIndex]);
        m_items.erase(m_items.begin() + static_cast<std::ptrdiff_t>(fromIndex));
        m_items.insert(m_items.begin() + static_cast<std::ptrdiff_t>(toIndex), std::move(item));

        if (m_currentIndex.has_value())
        {
            if (*m_currentIndex == fromIndex)
            {
                m_currentIndex = toIndex;
            }
            else if (fromIndex < *m_currentIndex && toIndex >= *m_currentIndex)
            {
                --(*m_currentIndex);
            }
            else if (fromIndex > *m_currentIndex && toIndex <= *m_currentIndex)
            {
                ++(*m_currentIndex);
            }
        }

        NotifyChanged();
        return true;
    }

    bool PlaylistManager::ApplyPermutation(const std::vector<size_t>& newOrder)
    {
        if (newOrder.size() != m_items.size())
        {
            return false;
        }
        std::vector<bool> seen(m_items.size(), false);
        std::vector<PlaylistItem> reordered;
        reordered.reserve(m_items.size());
        std::optional<size_t> newCurrent;
        for (size_t i = 0; i < newOrder.size(); ++i)
        {
            size_t oldIdx = newOrder[i];
            if (oldIdx >= m_items.size() || seen[oldIdx])
            {
                return false;
            }
            seen[oldIdx] = true;
            if (m_currentIndex.has_value() && *m_currentIndex == oldIdx)
            {
                newCurrent = i;
            }
            reordered.push_back(std::move(m_items[oldIdx]));
        }
        m_items = std::move(reordered);
        m_currentIndex = newCurrent;
        m_shuffleHistory.clear();
        NotifyChanged();
        return true;
    }

    const std::vector<PlaylistItem>& PlaylistManager::Items() const
    {
        return m_items;
    }

    size_t PlaylistManager::Count() const
    {
        return m_items.size();
    }

    bool PlaylistManager::Empty() const
    {
        return m_items.empty();
    }

    std::optional<size_t> PlaylistManager::CurrentIndex() const
    {
        return m_currentIndex;
    }

    const PlaylistItem* PlaylistManager::CurrentItem() const
    {
        if (!m_currentIndex.has_value() || *m_currentIndex >= m_items.size())
        {
            return nullptr;
        }
        return &m_items[*m_currentIndex];
    }

    const PlaylistItem* PlaylistManager::SelectAt(size_t index)
    {
        if (index >= m_items.size())
        {
            return nullptr;
        }
        m_currentIndex = index;
        NotifyChanged();
        return &m_items[index];
    }

    const PlaylistItem* PlaylistManager::Next()
    {
        if (m_items.empty())
        {
            return nullptr;
        }

        if (!m_currentIndex.has_value())
        {
            return SelectAt(0);
        }

        if (m_repeatMode == RepeatMode::One)
        {
            return &m_items[*m_currentIndex];
        }

        if (m_shuffle && m_items.size() > 1)
        {
            m_shuffleHistory.push_back(*m_currentIndex);
            if (m_shuffleHistory.size() > 64)
            {
                m_shuffleHistory.erase(m_shuffleHistory.begin());
            }
            thread_local std::mt19937 rng{ std::random_device{}() };
            std::uniform_int_distribution<size_t> dist(0, m_items.size() - 2);
            size_t next = dist(rng);
            if (next >= *m_currentIndex)
            {
                ++next;
            }
            return SelectAt(next);
        }

        if (*m_currentIndex + 1 < m_items.size())
        {
            return SelectAt(*m_currentIndex + 1);
        }

        if (m_repeatMode == RepeatMode::All)
        {
            return SelectAt(0);
        }

        return nullptr;
    }

    const PlaylistItem* PlaylistManager::Previous()
    {
        if (m_items.empty())
        {
            return nullptr;
        }

        if (!m_currentIndex.has_value())
        {
            return SelectAt(0);
        }

        if (m_shuffle && !m_shuffleHistory.empty())
        {
            while (!m_shuffleHistory.empty())
            {
                size_t prev = m_shuffleHistory.back();
                m_shuffleHistory.pop_back();
                if (prev < m_items.size() && prev != *m_currentIndex)
                {
                    return SelectAt(prev);
                }
            }
        }

        if (*m_currentIndex > 0)
        {
            return SelectAt(*m_currentIndex - 1);
        }

        if (m_repeatMode == RepeatMode::All)
        {
            return SelectAt(m_items.size() - 1);
        }

        return &m_items[0];
    }

    RepeatMode PlaylistManager::GetRepeatMode() const
    {
        return m_repeatMode;
    }

    void PlaylistManager::SetRepeatMode(RepeatMode mode)
    {
        m_repeatMode = mode;
        NotifyChanged();
    }

    bool PlaylistManager::IsShuffleEnabled() const
    {
        return m_shuffle;
    }

    void PlaylistManager::SetShuffleEnabled(bool enabled)
    {
        m_shuffle = enabled;
        NotifyChanged();
    }

    bool PlaylistManager::LoadFromFile(const std::wstring& filePath)
    {
        if (!std::filesystem::exists(std::filesystem::path(filePath)))
        {
            return false;
        }
        std::string content = ReadFileAsUtf8(filePath);
        std::wstring baseDir = std::filesystem::path(filePath).parent_path().wstring();
        std::istringstream stream(content);

        std::vector<PlaylistItem> loaded;
        std::string line;
        bool isMpcpl = EndsWithInsensitive(filePath, L".mpcpl");
        bool isPls = EndsWithInsensitive(filePath, L".pls");
        bool isXspf = EndsWithInsensitive(filePath, L".xspf");

        if (isMpcpl)
        {
            // Classic MPC-HC format: "<index>,filename,<path>"
            while (std::getline(stream, line))
            {
                std::string trimmed = Trim(line);
                if (trimmed.empty() || trimmed == "MPCPLAYLIST")
                {
                    continue;
                }
                size_t firstComma = trimmed.find(',');
                if (firstComma == std::string::npos)
                {
                    continue;
                }
                size_t secondComma = trimmed.find(',', firstComma + 1);
                if (secondComma == std::string::npos)
                {
                    continue;
                }
                std::string key = trimmed.substr(firstComma + 1, secondComma - firstComma - 1);
                if (key == "filename")
                {
                    std::wstring path = ResolvePlaylistEntryPath(baseDir, Utf8ToWide(trimmed.substr(secondComma + 1)));
                    loaded.push_back({ path, ExtractDisplayTitle(path), 0.0 });
                }
            }
        }
        else if (isPls)
        {
            // Shoutcast / VLC PLS format: FileN=..., TitleN=..., LengthN=...
            std::map<int, std::wstring> files;
            std::map<int, std::wstring> titles;
            std::map<int, double> lengths;
            while (std::getline(stream, line))
            {
                std::string trimmed = Trim(line);
                if (trimmed.empty() || trimmed[0] == '[' || trimmed[0] == ';' || trimmed[0] == '#')
                {
                    continue;
                }
                size_t eq = trimmed.find('=');
                if (eq == std::string::npos || eq == 0) continue;
                std::string key = trimmed.substr(0, eq);
                std::string val = Trim(trimmed.substr(eq + 1));
                for (auto& ch : key) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (key.rfind("file", 0) == 0 && key.size() > 4)
                {
                    try { int idx = std::stoi(key.substr(4)); files[idx] = ResolvePlaylistEntryPath(baseDir, Utf8ToWide(val)); } catch (...) {}
                }
                else if (key.rfind("title", 0) == 0 && key.size() > 5)
                {
                    try { int idx = std::stoi(key.substr(5)); titles[idx] = Utf8ToWide(val); } catch (...) {}
                }
                else if (key.rfind("length", 0) == 0 && key.size() > 6)
                {
                    try { int idx = std::stoi(key.substr(6)); double d = std::stod(val); lengths[idx] = (d > 0.0) ? d : 0.0; } catch (...) {}
                }
            }
            for (const auto& [idx, path] : files)
            {
                auto tIt = titles.find(idx);
                auto lIt = lengths.find(idx);
                std::wstring title = (tIt != titles.end() && !tIt->second.empty()) ? tIt->second : ExtractDisplayTitle(path);
                double dur = (lIt != lengths.end()) ? lIt->second : 0.0;
                loaded.push_back({ path, title, dur });
            }
        }
        else if (isXspf)
        {
            // Minimal XSPF XML parser: extract <location> and optional <title> per <track>
            size_t pos = 0;
            while (true)
            {
                size_t tStart = content.find("<track", pos);
                if (tStart == std::string::npos) break;
                size_t tTagEnd = content.find('>', tStart);
                if (tTagEnd == std::string::npos) break;
                size_t tEnd = content.find("</track>", tTagEnd);
                if (tEnd == std::string::npos) break;
                std::string block = content.substr(tTagEnd + 1, tEnd - (tTagEnd + 1));
                pos = tEnd + 8;

                auto extractTag = [&](const std::string& tag) -> std::string {
                    std::string open = "<" + tag + ">";
                    std::string close = "</" + tag + ">";
                    size_t a = block.find(open);
                    if (a == std::string::npos) return {};
                    a += open.size();
                    size_t b = block.find(close, a);
                    if (b == std::string::npos) return {};
                    return Trim(XmlUnescape(block.substr(a, b - a)));
                };
                std::string loc = extractTag("location");
                if (loc.empty()) continue;
                std::wstring path = ResolvePlaylistEntryPath(baseDir, Utf8ToWide(loc));
                std::string titleUtf8 = extractTag("title");
                std::wstring title = titleUtf8.empty() ? ExtractDisplayTitle(path) : Utf8ToWide(titleUtf8);
                loaded.push_back({ path, title, 0.0 });
            }
        }
        else
        {
            // M3U / M3U8
            std::wstring pendingTitle;
            while (std::getline(stream, line))
            {
                std::string trimmed = Trim(line);
                if (trimmed.empty())
                {
                    continue;
                }
                if (trimmed.rfind("#EXTINF:", 0) == 0)
                {
                    size_t comma = trimmed.find(',');
                    if (comma != std::string::npos)
                    {
                        pendingTitle = Utf8ToWide(trimmed.substr(comma + 1));
                    }
                    continue;
                }
                if (trimmed[0] == '#')
                {
                    continue;
                }
                std::wstring path = ResolvePlaylistEntryPath(baseDir, Utf8ToWide(trimmed));
                std::wstring title = pendingTitle.empty() ? ExtractDisplayTitle(path) : pendingTitle;
                loaded.push_back({ path, title, 0.0 });
                pendingTitle.clear();
            }
        }

        m_items = std::move(loaded);
        m_currentIndex = m_items.empty() ? std::nullopt : std::optional<size_t>(0);
        m_shuffleHistory.clear();
        NotifyChanged();
        return true;
    }

    bool PlaylistManager::SaveToFile(const std::wstring& filePath) const
    {
        std::ofstream file(filePath, std::ios::binary | std::ios::trunc);
        if (!file.is_open())
        {
            return false;
        }

        if (EndsWithInsensitive(filePath, L".mpcpl"))
        {
            file << "MPCPLAYLIST\r\n";
            for (size_t i = 0; i < m_items.size(); ++i)
            {
                size_t idx = i + 1;
                file << idx << ",type,0\r\n";
                file << idx << ",filename," << WideToUtf8(m_items[i].PathOrUri) << "\r\n";
            }
        }
        else
        {
            file << "#EXTM3U\r\n";
            for (const auto& item : m_items)
            {
                file << "#EXTINF:-1," << WideToUtf8(item.DisplayTitle) << "\r\n";
                file << WideToUtf8(item.PathOrUri) << "\r\n";
            }
        }

        return file.good();
    }
}
