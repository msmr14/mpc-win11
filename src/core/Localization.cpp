#include "Localization.h"

#include <Windows.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.UserProfile.h>
#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace MpcWin11::Core
{
    UiLang Localization::s_lang = UiLang::En;

    static UiLang ParseLangTag(std::wstring tag)
    {
        for (auto& c : tag) c = static_cast<wchar_t>(std::towlower(c));
        if (tag.rfind(L"ru", 0) == 0) return UiLang::Ru;
        if (tag.rfind(L"uk", 0) == 0) return UiLang::Uk;
        if (tag.rfind(L"de", 0) == 0) return UiLang::De;
        if (tag.rfind(L"fr", 0) == 0) return UiLang::Fr;
        if (tag.rfind(L"es", 0) == 0) return UiLang::Es;
        if (tag.rfind(L"zh", 0) == 0) return UiLang::Zh;
        if (tag.rfind(L"ja", 0) == 0) return UiLang::Ja;
        return UiLang::En;
    }

    UiLang Localization::DetectSystemLanguage()
    {
        try
        {
            auto langs = winrt::Windows::System::UserProfile::GlobalizationPreferences::Languages();
            if (langs && langs.Size() > 0)
            {
                return ParseLangTag(std::wstring{ langs.GetAt(0).c_str() });
            }
        }
        catch (...) {}

        LANGID lid = GetUserDefaultUILanguage();
        switch (PRIMARYLANGID(lid))
        {
        case LANG_RUSSIAN:   return UiLang::Ru;
        case LANG_UKRAINIAN: return UiLang::Uk;
        case LANG_GERMAN:    return UiLang::De;
        case LANG_FRENCH:    return UiLang::Fr;
        case LANG_SPANISH:   return UiLang::Es;
        case LANG_CHINESE:   return UiLang::Zh;
        case LANG_JAPANESE:  return UiLang::Ja;
        default:             return UiLang::En;
        }
    }

    void Localization::SetLanguage(const std::wstring& code)
    {
        if (code.empty() || code == L"auto")
        {
            s_lang = DetectSystemLanguage();
        }
        else
        {
            s_lang = ParseLangTag(code);
        }
    }

    UiLang Localization::CurrentLanguage()
    {
        return s_lang;
    }

    std::wstring Localization::CurrentLanguageCode()
    {
        switch (s_lang)
        {
        case UiLang::Ru: return L"ru";
        case UiLang::Uk: return L"uk";
        case UiLang::De: return L"de";
        case UiLang::Fr: return L"fr";
        case UiLang::Es: return L"es";
        case UiLang::Zh: return L"zh";
        case UiLang::Ja: return L"ja";
        default:         return L"en";
        }
    }

    std::wstring Localization::Get(std::string_view key)
    {
        static const std::unordered_map<std::string_view, std::wstring> kEn = {
            {"options", L"Options"},
            {"ok", L"OK"},
            {"cancel", L"Cancel"},
            {"apply", L"Apply"},
            {"close", L"Close"},
            {"playlist", L"Playlist"},
            {"play_pause", L"Play / Pause"},
            {"stop", L"Stop"},
            {"previous", L"Previous"},
            {"next", L"Next"},
            {"mute", L"Mute"},
            {"fullscreen", L"Fullscreen"},
            {"tracks_subs", L"Audio, Video & Subtitles"},
            {"video_track", L"Video Track"},
            {"audio_track", L"Audio Track"},
            {"subtitles", L"Subtitles"},
            {"chapters", L"Chapters"},
            {"audio_device", L"Audio Output Device"},
            {"load_sub", L"Load External Subtitle..."},
            {"ai_subtitles", L"AI Subtitles, Translate & Chapters..."},
            {"open_file", L"Open File..."},
            {"open_url", L"Open URL..."},
            {"goto_time", L"Go To Timestamp..."},
            {"screenshot", L"Save Screenshot..."},
            {"video_frame", L"Video Frame"},
            {"ab_repeat", L"A-B Repeat"},
            {"display_stats", L"Display Stats (Ctrl+J)"},
            {"toggle_vsr", L"Toggle NVIDIA RTX VSR (V)"},
            {"menu_bar", L"Menu Bar (Ctrl+0)"},
            {"media_info", L"MediaInfo / Properties..."},
            {"nav_player", L"Player"},
            {"nav_general", L"General"},
            {"nav_toolbar", L"Toolbar"},
            {"nav_toolbar_layout", L"Toolbar Layout"},
            {"nav_ui", L"User Interface"},
            {"nav_formats", L"Formats"},
            {"nav_keys", L"Keys"},
            {"nav_mouse", L"Mouse"},
            {"nav_logo", L"Logo"},
            {"nav_web", L"Web Interface"},
            {"nav_playback", L"Playback"},
            {"nav_dvd", L"DVD"},
            {"nav_output", L"Output"},
            {"nav_shaders", L"Shaders"},
            {"nav_fullscreen", L"Fullscreen"},
            {"nav_capture", L"Capture"},
            {"nav_internal", L"Internal Filters"},
            {"nav_audio_switcher", L"Audio Switcher"},
            {"nav_external", L"External Filters"},
            {"nav_subtitles", L"Subtitles"},
            {"nav_sub_style", L"Default Style"},
            {"nav_sub_misc", L"Misc"},
            {"nav_sub_ai", L"AI Subtitles & Chapters"},
            {"nav_tweaks", L"Tweaks"},
            {"nav_misc", L"Miscellaneous"},
            {"nav_advanced", L"Advanced"},
            {"nav_interface", L"Interface"},
            {"nav_appearance", L"Appearance"},
            {"nav_input", L"Input"},
            {"nav_video", L"Video"},
            {"nav_audio", L"Audio"},
            {"nav_tuning", L"Tuning"},
            {"nav_about", L"About"},
            {"settings_search", L"Search settings"},
            {"ai_title", L"AI Subtitles, Translation & Chapters"},
            {"ai_start", L"Start AI Pipeline"},
            {"ai_running", L"AI Pipeline running"},
            {"ai_done", L"AI Pipeline completed"},
            {"ai_no_media", L"Open a local video or audio file first."},
            {"language", L"Language"},
            {"language_desc", L"Auto-detect Windows 11 system language or choose manually"},
            {"add_file", L"Add file"},
            {"add_folder", L"Add folder"},
            {"remove_selected", L"Remove selected"},
            {"shuffle", L"Shuffle"},
            {"more_options", L"More options"},
            {"play_label", L"Play"},
            {"pause_label", L"Pause"},
            {"playback_speed", L"Playback speed"},
            {"volume", L"Volume"},
            {"seek_position", L"Seek position"},
            {"buffering", L"Buffering\u2026"},
            {"loading", L"Loading\u2026"},
            {"seek_help", L"Left/right arrows step the position"},
            {"volume_help", L"Up/down arrows change volume"},
            {"video_viewport", L"Video viewport"},
            {"video_player", L"Video player"},
            {"video_surface", L"Video surface"},
            {"playback_state_name", L"Playback state"},
            {"state_loading", L"Loading"},
            {"state_playing", L"Playing"},
            {"state_paused", L"Paused"},
            {"state_stopped", L"Stopped"},
            {"state_error", L"Error"},
            {"repeat", L"Repeat"},
            {"repeat_off", L"Repeat off"},
            {"repeat_all", L"Repeat all"},
            {"repeat_one", L"Repeat one"},
            {"stats_off", L"Off"},
            {"stats_full", L"Full"},
            {"stats_compact", L"Compact"},
            {"url_header", L"File path or URL"},
            {"url_heading", L"Enter a file path or URL"},
            {"url_empty_error", L"Enter a file path or URL."},
            {"goto_header", L"Timestamp"},
            {"goto_heading", L"Enter a timestamp (HH:MM:SS or seconds)"},
            {"goto_invalid_error", L"Enter a valid timestamp, e.g. 01:23:45 or 90."},
            {"no_media_found", L"No media files found"},
            {"added_files", L"Added files: {0}"},
            {"play_next", L"Play next"},
            {"error_title", L"Playback error"},
            {"err_not_found", L"File not found"},
            {"err_network", L"Could not load the stream (network error)"},
            {"err_unsupported", L"Unsupported format or codec"},
            {"err_generic", L"Playback failed"},
            {"err_backend_hint", L"Try a different backend in Options \u2192 Video."},
            {"err_all_failed", L"All playlist items failed to play"},
            {"empty_title", L"No file opened"},
            {"empty_hint", L"Open a file or folder, or drop it here"},
            {"empty_open_file", L"Open file"},
            {"empty_open_folder", L"Open folder"},
            {"empty_open_url", L"Open URL"},
            {"no_recent_files", L"(No Recent Files)"},
            {"open_recent", L"Open Recent"},
            {"clear_recent", L"Clear Recent Files"},
            {"playlist_no_selection", L"No playlist item selected"},
            {"clear_playlist_title", L"Clear playlist?"},
            {"clear_playlist_message", L"All playlist items will be removed."},
            {"clear", L"Clear"},
            {"volume_percent", L"Volume {0}%"},
            {"mini_player", L"Mini player"},
        };

        static const std::unordered_map<std::string_view, std::wstring> kRu = {
            {"options", L"Настройки"},
            {"ok", L"ОК"},
            {"cancel", L"Отмена"},
            {"apply", L"Применить"},
            {"close", L"Закрыть"},
            {"playlist", L"Плейлист"},
            {"play_pause", L"Воспроизведение / Пауза"},
            {"stop", L"Стоп"},
            {"previous", L"Предыдущий"},
            {"next", L"Следующий"},
            {"mute", L"Без звука"},
            {"fullscreen", L"На весь экран"},
            {"tracks_subs", L"Аудио, видео и субтитры"},
            {"video_track", L"Видеодорожка"},
            {"audio_track", L"Аудиодорожка"},
            {"subtitles", L"Субтитры"},
            {"chapters", L"Главы"},
            {"audio_device", L"Устройство вывода звука"},
            {"load_sub", L"Загрузить субтитры..."},
            {"ai_subtitles", L"ИИ субтитры, перевод и главы..."},
            {"open_file", L"Открыть файл..."},
            {"open_url", L"Открыть URL..."},
            {"goto_time", L"Перейти ко времени..."},
            {"screenshot", L"Сохранить скриншот..."},
            {"video_frame", L"Видеокадр"},
            {"ab_repeat", L"Повтор A-B"},
            {"display_stats", L"Статистика (Ctrl+J)"},
            {"toggle_vsr", L"Вкл/выкл NVIDIA RTX VSR (V)"},
            {"menu_bar", L"Панель меню (Ctrl+0)"},
            {"media_info", L"Свойства / MediaInfo..."},
            {"nav_player", L"Проигрыватель"},
            {"nav_general", L"Общие"},
            {"nav_toolbar", L"Панель управления"},
            {"nav_toolbar_layout", L"Макет панели"},
            {"nav_ui", L"Интерфейс"},
            {"nav_formats", L"Форматы"},
            {"nav_keys", L"Клавиши"},
            {"nav_mouse", L"Мышь"},
            {"nav_logo", L"Логотип"},
            {"nav_web", L"Веб-интерфейс / IPC"},
            {"nav_playback", L"Воспроизведение"},
            {"nav_dvd", L"DVD"},
            {"nav_output", L"Вывод"},
            {"nav_shaders", L"Шейдеры"},
            {"nav_fullscreen", L"Полный экран"},
            {"nav_capture", L"Захват / Скриншоты"},
            {"nav_internal", L"Встроенные фильтры"},
            {"nav_audio_switcher", L"Аудиопереключатель"},
            {"nav_external", L"Внешние фильтры"},
            {"nav_subtitles", L"Субтитры"},
            {"nav_sub_style", L"Стиль по умолчанию"},
            {"nav_sub_misc", L"Разное"},
            {"nav_sub_ai", L"ИИ субтитры и главы"},
            {"nav_tweaks", L"Тонкая настройка"},
            {"nav_misc", L"Прочее"},
            {"nav_advanced", L"Дополнительно"},
            {"nav_interface", L"Интерфейс"},
            {"nav_appearance", L"Внешний вид"},
            {"nav_input", L"Ввод"},
            {"nav_video", L"Видео"},
            {"nav_audio", L"Аудио"},
            {"nav_tuning", L"Тонкая настройка"},
            {"nav_about", L"О программе"},
            {"settings_search", L"Поиск настроек"},
            {"ai_title", L"ИИ субтитры, перевод и таймкоды"},
            {"ai_start", L"Запустить ИИ-обработку"},
            {"ai_running", L"Идет ИИ-обработка"},
            {"ai_done", L"ИИ-обработка завершена"},
            {"ai_no_media", L"Сначала откройте локальный видео или аудиофайл."},
            {"language", L"Язык интерфейса"},
            {"language_desc", L"Автоопределение системного языка Windows 11 или ручной выбор"},
            {"add_file", L"Добавить файл"},
            {"add_folder", L"Добавить папку"},
            {"remove_selected", L"Удалить выбранные"},
            {"shuffle", L"Перемешать"},
            {"more_options", L"Ещё"},
            {"play_label", L"Воспроизвести"},
            {"pause_label", L"Пауза"},
            {"playback_speed", L"Скорость воспроизведения"},
            {"volume", L"Громкость"},
            {"seek_position", L"Позиция воспроизведения"},
            {"buffering", L"Буферизация\u2026"},
            {"loading", L"Загрузка\u2026"},
            {"seek_help", L"Стрелки влево/вправо — шаг перемотки"},
            {"volume_help", L"Стрелки вверх/вниз — громкость"},
            {"video_viewport", L"Область видео"},
            {"video_player", L"Видеоплеер"},
            {"video_surface", L"Видеоповерхность"},
            {"playback_state_name", L"Состояние воспроизведения"},
            {"state_loading", L"Загрузка"},
            {"state_playing", L"Воспроизведение"},
            {"state_paused", L"Пауза"},
            {"state_stopped", L"Остановлено"},
            {"state_error", L"Ошибка"},
            {"repeat", L"Повтор"},
            {"repeat_off", L"Повтор выключен"},
            {"repeat_all", L"Повтор всего плейлиста"},
            {"repeat_one", L"Повтор текущего"},
            {"stats_off", L"Выкл."},
            {"stats_full", L"Полная"},
            {"stats_compact", L"Компактная"},
            {"url_header", L"Путь к файлу или URL"},
            {"url_heading", L"Введите путь к файлу или URL"},
            {"url_empty_error", L"Введите путь к файлу или URL."},
            {"goto_header", L"Метка времени"},
            {"goto_heading", L"Введите метку времени (ЧЧ:ММ:СС или секунды)"},
            {"goto_invalid_error", L"Введите корректную метку времени, например 01:23:45 или 90."},
            {"no_media_found", L"Медиафайлы не найдены"},
            {"added_files", L"Добавлено файлов: {0}"},
            {"play_next", L"Следующий"},
            {"error_title", L"Ошибка воспроизведения"},
            {"err_not_found", L"Файл не найден"},
            {"err_network", L"Не удалось загрузить поток (сетевая ошибка)"},
            {"err_unsupported", L"Неподдерживаемый формат или кодек"},
            {"err_generic", L"Не удалось воспроизвести"},
            {"err_backend_hint", L"Попробуйте другой бэкенд в разделе Настройки \u2192 Видео."},
            {"err_all_failed", L"Не удалось воспроизвести ни один элемент плейлиста"},
            {"empty_title", L"Файл не открыт"},
            {"empty_hint", L"Откройте файл или папку либо перетащите сюда"},
            {"empty_open_file", L"Открыть файл"},
            {"empty_open_folder", L"Открыть папку"},
            {"empty_open_url", L"Открыть URL"},
            {"no_recent_files", L"(Нет недавних файлов)"},
            {"open_recent", L"Недавние"},
            {"clear_recent", L"Очистить список недавних"},
            {"playlist_no_selection", L"Элемент плейлиста не выбран"},
            {"clear_playlist_title", L"Очистить плейлист?"},
            {"clear_playlist_message", L"Все элементы плейлиста будут удалены."},
            {"clear", L"Очистить"},
            {"volume_percent", L"Громкость {0}%"},
            {"mini_player", L"Мини-плеер"},
        };

        static const std::unordered_map<std::string_view, std::wstring> kDe = {
            {"options", L"Optionen"}, {"ok", L"OK"}, {"cancel", L"Abbrechen"}, {"apply", L"Anwenden"},
            {"playlist", L"Wiedergabeliste"}, {"nav_player", L"Player"}, {"nav_general", L"Allgemein"},
            {"nav_ui", L"Benutzeroberfläche"}, {"nav_playback", L"Wiedergabe"}, {"nav_output", L"Ausgabe"},
            {"nav_subtitles", L"Untertitel"}, {"nav_sub_ai", L"KI-Untertitel & Kapitel"},
            {"nav_advanced", L"Erweitert"}, {"ai_subtitles", L"KI-Untertitel, Übersetzung & Kapitel..."},
            {"language", L"Sprache"},
        };

        static const std::unordered_map<std::string_view, std::wstring> kFr = {
            {"options", L"Options"}, {"ok", L"OK"}, {"cancel", L"Annuler"}, {"apply", L"Appliquer"},
            {"playlist", L"Liste de lecture"}, {"nav_player", L"Lecteur"}, {"nav_general", L"Général"},
            {"nav_ui", L"Interface"}, {"nav_playback", L"Lecture"}, {"nav_output", L"Sortie"},
            {"nav_subtitles", L"Sous-titres"}, {"nav_sub_ai", L"Sous-titres IA & Chapitres"},
            {"nav_advanced", L"Avancé"}, {"ai_subtitles", L"Sous-titres IA, Traduction & Chapitres..."},
            {"language", L"Langue"},
        };

        static const std::unordered_map<std::string_view, std::wstring> kEs = {
            {"options", L"Opciones"}, {"ok", L"Aceptar"}, {"cancel", L"Cancelar"}, {"apply", L"Aplicar"},
            {"playlist", L"Lista de reproducción"}, {"nav_player", L"Reproductor"}, {"nav_general", L"General"},
            {"nav_ui", L"Interfaz"}, {"nav_playback", L"Reproducción"}, {"nav_output", L"Salida"},
            {"nav_subtitles", L"Subtítulos"}, {"nav_sub_ai", L"Subtítulos IA y Capítulos"},
            {"nav_advanced", L"Avanzado"}, {"ai_subtitles", L"Subtítulos IA, Traducción y Capítulos..."},
            {"language", L"Idioma"},
        };

        static const std::unordered_map<std::string_view, std::wstring> kUk = {
            {"options", L"Налаштування"}, {"ok", L"ОК"}, {"cancel", L"Скасувати"}, {"apply", L"Застосувати"},
            {"playlist", L"Плейлист"}, {"nav_player", L"Плеєр"}, {"nav_general", L"Загальні"},
            {"nav_ui", L"Інтерфейс"}, {"nav_playback", L"Відтворення"}, {"nav_output", L"Вивід"},
            {"nav_subtitles", L"Субтитри"}, {"nav_sub_ai", L"ШІ субтитри та глави"},
            {"nav_advanced", L"Додатково"}, {"ai_subtitles", L"ШІ субтитри, переклад та глави..."},
            {"language", L"Мова інтерфейсу"},
        };

        static const std::unordered_map<std::string_view, std::wstring> kZh = {
            {"options", L"选项"}, {"ok", L"确定"}, {"cancel", L"取消"}, {"apply", L"应用"},
            {"playlist", L"播放列表"}, {"nav_player", L"播放器"}, {"nav_general", L"常规"},
            {"nav_ui", L"界面"}, {"nav_playback", L"播放"}, {"nav_output", L"输出"},
            {"nav_subtitles", L"字幕"}, {"nav_sub_ai", L"AI 字幕与章节"},
            {"nav_advanced", L"高级"}, {"ai_subtitles", L"AI 字幕、翻译与章节..."},
            {"language", L"界面语言"},
        };

        static const std::unordered_map<std::string_view, std::wstring> kJa = {
            {"options", L"オプション"}, {"ok", L"OK"}, {"cancel", L"キャンセル"}, {"apply", L"適用"},
            {"playlist", L"プレイリスト"}, {"nav_player", L"プレーヤー"}, {"nav_general", L"全般"},
            {"nav_ui", L"ユーザーインターフェース"}, {"nav_playback", L"再生"}, {"nav_output", L"出力"},
            {"nav_subtitles", L"字幕"}, {"nav_sub_ai", L"AI 字幕・チャプター"},
            {"nav_advanced", L"詳細設定"}, {"ai_subtitles", L"AI 字幕・翻訳・チャプター..."},
            {"language", L"言語"},
        };

        const std::unordered_map<std::string_view, std::wstring>* table = &kEn;
        switch (s_lang)
        {
        case UiLang::Ru: table = &kRu; break;
        case UiLang::Uk: table = &kUk; break;
        case UiLang::De: table = &kDe; break;
        case UiLang::Fr: table = &kFr; break;
        case UiLang::Es: table = &kEs; break;
        case UiLang::Zh: table = &kZh; break;
        case UiLang::Ja: table = &kJa; break;
        default:         table = &kEn; break;
        }

        if (auto it = table->find(key); it != table->end())
        {
            return it->second;
        }
        if (auto it = kEn.find(key); it != kEn.end())
        {
            return it->second;
        }
        return std::wstring(key.begin(), key.end());
    }
}
