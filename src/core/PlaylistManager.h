#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace MpcWin11::Core
{
    enum class RepeatMode
    {
        None,
        One,
        All
    };

    struct PlaylistItem
    {
        std::wstring PathOrUri;
        std::wstring DisplayTitle;
        double DurationSeconds = 0.0;
    };

    class PlaylistManager
    {
    public:
        using ChangeCallback = std::function<void()>;

        void SetOnChanged(ChangeCallback callback);

        void Clear();
        void Add(const std::wstring& pathOrUri, const std::wstring& displayTitle = L"");
        bool RemoveAt(size_t index);
        bool Move(size_t fromIndex, size_t toIndex);
        bool ApplyPermutation(const std::vector<size_t>& newOrder);

        const std::vector<PlaylistItem>& Items() const;
        size_t Count() const;
        bool Empty() const;

        std::optional<size_t> CurrentIndex() const;
        const PlaylistItem* CurrentItem() const;
        const PlaylistItem* SelectAt(size_t index);
        const PlaylistItem* Next();
        const PlaylistItem* Previous();

        RepeatMode GetRepeatMode() const;
        void SetRepeatMode(RepeatMode mode);
        bool IsShuffleEnabled() const;
        void SetShuffleEnabled(bool enabled);

        // Supports .m3u, .m3u8 (UTF-8), .pls, .xspf, and classic .mpcpl files.
        bool LoadFromFile(const std::wstring& filePath);
        bool SaveToFile(const std::wstring& filePath) const;

    private:
        void NotifyChanged();
        static std::wstring ExtractDisplayTitle(const std::wstring& pathOrUri);
        static bool EndsWithInsensitive(const std::wstring& str, const std::wstring& suffix);

        std::vector<PlaylistItem> m_items;
        std::optional<size_t> m_currentIndex;
        std::vector<size_t> m_shuffleHistory;
        RepeatMode m_repeatMode = RepeatMode::None;
        bool m_shuffle = false;
        ChangeCallback m_onChanged;
    };
}
