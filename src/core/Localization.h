#pragma once

#include <string>
#include <string_view>

namespace MpcWin11::Core
{
    enum class UiLang
    {
        En,
        Ru,
        Uk,
        De,
        Fr,
        Es,
        Zh,
        Ja
    };

    class Localization
    {
    public:
        // Detects Windows 11 system UI language via WinRT GlobalizationPreferences::Languages()
        static UiLang DetectSystemLanguage();

        // Resolves L"auto" or explicit code (L"en", L"ru", L"uk", L"de", L"fr", L"es", L"zh", L"ja")
        static void SetLanguage(const std::wstring& code);
        static UiLang CurrentLanguage();
        static std::wstring CurrentLanguageCode();

        // Returns localized UI string (falls back to English if key not translated)
        static std::wstring Get(std::string_view key);

    private:
        static UiLang s_lang;
    };

    inline std::wstring L10n(std::string_view key)
    {
        return Localization::Get(key);
    }
}
