#include "PlaylistManager.h"

#include <Windows.h>
#include <algorithm>
#include <cwctype>
#include <fstream>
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
                CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                nullptr, 0);
            if (size <= 0)
            {
                return {};
            }
            std::wstring wide(static_cast<size_t>(size), L'\0');
            MultiByteToWideChar(
                CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                wide.data(), size);
            return wide;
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
        std::ifstream file(filePath, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }

        std::vector<PlaylistItem> loaded;
        std::string line;
        bool isMpcpl = EndsWithInsensitive(filePath, L".mpcpl");

        if (isMpcpl)
        {
            // Classic MPC-HC format: "<index>,filename,<path>"
            while (std::getline(file, line))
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
                    std::wstring path = Utf8ToWide(trimmed.substr(secondComma + 1));
                    loaded.push_back({ path, ExtractDisplayTitle(path), 0.0 });
                }
            }
        }
        else
        {
            // M3U / M3U8
            std::wstring pendingTitle;
            while (std::getline(file, line))
            {
                std::string trimmed = Trim(line);
                if (trimmed.empty())
                {
                    continue;
                }
                // Strip UTF-8 BOM if present on first line.
                if (trimmed.size() >= 3 &&
                    static_cast<unsigned char>(trimmed[0]) == 0xEF &&
                    static_cast<unsigned char>(trimmed[1]) == 0xBB &&
                    static_cast<unsigned char>(trimmed[2]) == 0xBF)
                {
                    trimmed.erase(0, 3);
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
                std::wstring path = Utf8ToWide(trimmed);
                std::wstring title = pendingTitle.empty() ? ExtractDisplayTitle(path) : pendingTitle;
                loaded.push_back({ path, title, 0.0 });
                pendingTitle.clear();
            }
        }

        m_items = std::move(loaded);
        m_currentIndex = m_items.empty() ? std::nullopt : std::optional<size_t>(0);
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
