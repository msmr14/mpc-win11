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
            {"main_menu_file", L"File"},
            {"main_menu_view", L"View"},
            {"main_menu_play", L"Play"},
            {"main_menu_navigate", L"Navigate"},
            {"main_menu_help", L"Help"},
            {"main_options_dots", L"Options..."},
            {"main_quick_open_file", L"Quick Open File..."},
            {"main_open_file_url_dots", L"Open File / URL..."},
            {"main_open_directory", L"Open Directory..."},
            {"main_save_image_dots", L"Save Image..."},
            {"main_exit", L"Exit"},
            {"main_caption_menu", L"Caption & Menu"},
            {"main_seek_bar", L"Seek Bar"},
            {"main_controls", L"Controls"},
            {"main_always_on_top", L"Always on Top"},
            {"main_playback_rate", L"Playback Rate"},
            {"main_rate_normal", L"1.0x (Normal)"},
            {"main_repeat_one_item", L"Repeat One"},
            {"main_repeat_all_item", L"Repeat All"},
            {"main_step_backward", L"Step Backward"},
            {"main_step_forward", L"Step Forward"},
            {"main_subtitle_track", L"Subtitle Track"},
            {"main_load_subtitle_file", L"Load Subtitle File..."},
            {"main_goto_dots", L"Go To..."},
            {"main_about_menu", L"About MPC-HC Win11..."},
            {"main_goto_timestamp_ctrlg", L"Go To Timestamp... (Ctrl+G)"},
            {"main_save_screenshot_alt", L"Save Screenshot... (Alt+I)"},
            {"main_aspect_ratio", L"Aspect Ratio"},
            {"main_aspect_auto", L"Auto (Default)"},
            {"main_rotate", L"Rotate"},
            {"main_deg_template", L"{0} deg"},
            {"main_zoom_in", L"Zoom In (+10%)"},
            {"main_zoom_out", L"Zoom Out (-10%)"},
            {"main_zoom_reset", L"Reset Zoom"},
            {"main_color_eq_menu", L"Color / EQ..."},
            {"main_set_point_a", L"Set Point A ([)"},
            {"main_set_point_b", L"Set Point B (])"},
            {"main_clear_ab_loop", L"Clear A-B Loop (\\)"},
            {"main_vsr_toggle", L"NVIDIA RTX VSR (V)"},
            {"main_no_tracks", L"(No Tracks)"},
            {"main_no_subtitles", L"(No Subtitles)"},
            {"main_no_chapters", L"(No Chapters)"},
            {"main_no_video_tracks", L"(No Video Tracks)"},
            {"main_no_audio_tracks", L"(No Audio Tracks)"},
            {"main_default_only", L"(Default)"},
            {"main_none", L"(None)"},
            {"main_remove", L"Remove"},
            {"main_clear_playlist", L"Clear Playlist"},
            {"main_libmpv_unavailable_title", L"libmpv unavailable"},
            {"main_libmpv_unavailable_msg", L"Switched automatically to Windows native MediaPlayer fallback."},
            {"main_unsupported_unreadable", L"Unsupported format or unreadable file."},
            {"main_subtitle_loaded", L"Subtitle loaded"},
            {"main_subtitle_not_supported", L"Subtitle not supported"},
            {"main_reset_title", L"Reset"},
            {"main_reset_message", L"Zoom, rotation, aspect ratio, speed, and A-B loop reset."},
            {"main_subtitle_delay", L"Subtitle delay"},
            {"main_audio_delay", L"Audio delay"},
            {"main_ms_template", L"{0} ms"},
            {"main_open_file_url_title", L"Open File / URL"},
            {"main_open_button", L"Open"},
            {"main_snapshot_title", L"Snapshot"},
            {"main_snapshot_hint", L"Switch backend to libmpv in Options \u2192 Video to save screenshots."},
            {"main_screenshot_saved", L"Screenshot saved"},
            {"main_screenshot_failed", L"Screenshot failed"},
            {"main_screenshot_no_frame", L"No active video frame to capture."},
            {"main_goto_placeholder", L"HH:MM:SS or seconds (e.g. 01:23:45 or 90)"},
            {"main_goto_title", L"Go To Timestamp"},
            {"main_go_button", L"Go"},
            {"main_brightness", L"Brightness"},
            {"main_contrast", L"Contrast"},
            {"main_saturation", L"Saturation"},
            {"main_gamma", L"Gamma"},
            {"main_color_eq_title", L"Color / Video Equalizer"},
            {"main_ab_loop_title", L"A-B Loop"},
            {"main_ab_point_a", L"Point A set at {0}"},
            {"main_ab_loop_active", L"Loop active: {0} -> {1}"},
            {"main_ab_loop_cleared", L"A-B loop cleared."},
            {"main_display_stats_mf", L"Display Stats: Media Foundation active"},
            {"main_vsr_title", L"NVIDIA RTX VSR"},
            {"main_vsr_enabled", L"RTX Video Super Resolution enabled (@vsr d3d11vpp BGRA)."},
            {"main_vsr_disabled", L"RTX Video Super Resolution disabled."},
            {"main_ai_asr", L"Subtitles ASR (Parakeet TDT 0.6B v3 INT8 + Silero VAD)"},
            {"main_ai_translate_opt", L"Translate subtitles (Hy-MT2-1.8B Q4_K_M GGUF)"},
            {"main_ai_chapters_opt", L"Generate chapters / timecodes (Qwen3.5-4B GGUF)"},
            {"main_ai_transcript_opt", L"Export timestamped transcript (.transcript.txt)"},
            {"main_ai_target_lang", L"Target language"},
            {"main_ai_auto_lang", L"Auto ({0})"},
            {"main_ai_already_running", L"AI Pipeline already running"},
            {"main_ai_already_running_msg", L"Wait for the active AI job to finish."},
            {"main_ai_starting", L"Starting local Windows AI pipeline..."},
            {"main_ai_error_title", L"AI Pipeline error"},
            {"main_ai_launch_failed", L"Failed to launch python scripts/ai_pipeline.py."},
            {"main_ai_completed", L"Completed."},
            {"main_ai_loaded", L"Loaded: {0}"},
            {"main_ai_transcript_saved_suffix", L" | Transcript saved"},
            {"main_ai_chapters_suffix", L" | Chapters: {0}"},
            {"main_ai_failed_title", L"AI Pipeline failed"},
            {"main_ai_failed_hint", L"Check Python / ffmpeg / network availability."},
            {"main_backend_mf", L"Windows Media Foundation (D3D11)"},
            {"main_backend_none", L"None"},
            {"main_no_media_loaded", L"No media loaded.\nBackend: {0}"},
            {"main_mi_path", L"Path: {0}"},
            {"main_mi_size", L"\nSize: {0}"},
            {"main_mi_resolution", L"\nResolution: {0}"},
            {"main_mi_duration", L"\nDuration: {0}"},
            {"main_mi_position", L"\nPosition: {0}"},
            {"main_mi_speed", L"\nSpeed: {0}"},
            {"main_mi_backend", L"\nBackend: {0}"},
            {"main_media_info_title", L"MediaInfo / Properties"},
            {"main_mini_unavailable", L"Mini player unavailable"},
            {"main_mini_unavailable_msg", L"Compact overlay presenter rejected the request."},
            {"main_about_details", L"100% Native WinUI 3 shell (Windows App SDK)\nLicense: GPL-3.0\nActive backend: {0}\nConfig: {1}"},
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
            {"main_menu_file", L"Файл"},
            {"main_menu_view", L"Вид"},
            {"main_menu_play", L"Воспроизведение"},
            {"main_menu_navigate", L"Навигация"},
            {"main_menu_help", L"Справка"},
            {"main_options_dots", L"Настройки..."},
            {"main_quick_open_file", L"Быстрое открытие файла..."},
            {"main_open_file_url_dots", L"Открыть файл / URL..."},
            {"main_open_directory", L"Открыть папку..."},
            {"main_save_image_dots", L"Сохранить изображение..."},
            {"main_exit", L"Выход"},
            {"main_caption_menu", L"Заголовок и меню"},
            {"main_seek_bar", L"Полоса перемотки"},
            {"main_controls", L"Элементы управления"},
            {"main_always_on_top", L"Поверх всех окон"},
            {"main_playback_rate", L"Скорость воспроизведения"},
            {"main_rate_normal", L"1.0x (обычная)"},
            {"main_repeat_one_item", L"Повторять один"},
            {"main_repeat_all_item", L"Повторять всё"},
            {"main_step_backward", L"Шаг назад"},
            {"main_step_forward", L"Шаг вперёд"},
            {"main_subtitle_track", L"Дорожка субтитров"},
            {"main_load_subtitle_file", L"Загрузить файл субтитров..."},
            {"main_goto_dots", L"Перейти ко времени..."},
            {"main_about_menu", L"О программе MPC-HC Win11..."},
            {"main_goto_timestamp_ctrlg", L"Перейти ко времени... (Ctrl+G)"},
            {"main_save_screenshot_alt", L"Сохранить скриншот... (Alt+I)"},
            {"main_aspect_ratio", L"Соотношение сторон"},
            {"main_aspect_auto", L"Авто (по умолчанию)"},
            {"main_rotate", L"Поворот"},
            {"main_deg_template", L"{0}°"},
            {"main_zoom_in", L"Увеличить (+10%)"},
            {"main_zoom_out", L"Уменьшить (-10%)"},
            {"main_zoom_reset", L"Сбросить масштаб"},
            {"main_color_eq_menu", L"Цвет / эквалайзер..."},
            {"main_set_point_a", L"Установить точку A ([)"},
            {"main_set_point_b", L"Установить точку B (])"},
            {"main_clear_ab_loop", L"Очистить цикл A-B (\\)"},
            {"main_vsr_toggle", L"NVIDIA RTX VSR (V)"},
            {"main_no_tracks", L"(Нет дорожек)"},
            {"main_no_subtitles", L"(Нет субтитров)"},
            {"main_no_chapters", L"(Нет глав)"},
            {"main_no_video_tracks", L"(Нет видеодорожек)"},
            {"main_no_audio_tracks", L"(Нет аудиодорожек)"},
            {"main_default_only", L"(По умолчанию)"},
            {"main_none", L"(Нет)"},
            {"main_remove", L"Удалить"},
            {"main_clear_playlist", L"Очистить плейлист"},
            {"main_libmpv_unavailable_title", L"libmpv недоступен"},
            {"main_libmpv_unavailable_msg", L"Автоматически переключено на встроенный MediaPlayer Windows."},
            {"main_unsupported_unreadable", L"Неподдерживаемый формат или нечитаемый файл."},
            {"main_subtitle_loaded", L"Субтитры загружены"},
            {"main_subtitle_not_supported", L"Субтитры не поддерживаются"},
            {"main_reset_title", L"Сброс"},
            {"main_reset_message", L"Масштаб, поворот, соотношение сторон, скорость и цикл A-B сброшены."},
            {"main_subtitle_delay", L"Задержка субтитров"},
            {"main_audio_delay", L"Задержка звука"},
            {"main_ms_template", L"{0} мс"},
            {"main_open_file_url_title", L"Открыть файл / URL"},
            {"main_open_button", L"Открыть"},
            {"main_snapshot_title", L"Снимок"},
            {"main_snapshot_hint", L"Переключите бэкенд на libmpv в разделе Настройки \u2192 Видео, чтобы сохранять снимки."},
            {"main_screenshot_saved", L"Скриншот сохранён"},
            {"main_screenshot_failed", L"Не удалось сохранить скриншот"},
            {"main_screenshot_no_frame", L"Нет активного видеокадра для захвата."},
            {"main_goto_placeholder", L"ЧЧ:ММ:СС или секунды (например, 01:23:45 или 90)"},
            {"main_goto_title", L"Перейти ко времени"},
            {"main_go_button", L"Перейти"},
            {"main_brightness", L"Яркость"},
            {"main_contrast", L"Контраст"},
            {"main_saturation", L"Насыщенность"},
            {"main_gamma", L"Гамма"},
            {"main_color_eq_title", L"Цвет / видеоэквалайзер"},
            {"main_ab_loop_title", L"Цикл A-B"},
            {"main_ab_point_a", L"Точка A установлена на {0}"},
            {"main_ab_loop_active", L"Цикл активен: {0} -> {1}"},
            {"main_ab_loop_cleared", L"Цикл A-B очищен."},
            {"main_display_stats_mf", L"Статистика: активен Media Foundation"},
            {"main_vsr_title", L"NVIDIA RTX VSR"},
            {"main_vsr_enabled", L"RTX Video Super Resolution включена (@vsr d3d11vpp BGRA)."},
            {"main_vsr_disabled", L"RTX Video Super Resolution отключена."},
            {"main_ai_asr", L"Распознавание субтитров (Parakeet TDT 0.6B v3 INT8 + Silero VAD)"},
            {"main_ai_translate_opt", L"Перевод субтитров (Hy-MT2-1.8B Q4_K_M GGUF)"},
            {"main_ai_chapters_opt", L"Генерация глав и таймкодов (Qwen3.5-4B GGUF)"},
            {"main_ai_transcript_opt", L"Экспорт расшифровки с таймкодами (.transcript.txt)"},
            {"main_ai_target_lang", L"Целевой язык"},
            {"main_ai_auto_lang", L"Авто ({0})"},
            {"main_ai_already_running", L"ИИ-обработка уже запущена"},
            {"main_ai_already_running_msg", L"Дождитесь завершения текущей задачи ИИ."},
            {"main_ai_starting", L"Запуск локального ИИ-конвейера Windows..."},
            {"main_ai_error_title", L"Ошибка ИИ-конвейера"},
            {"main_ai_launch_failed", L"Не удалось запустить python scripts/ai_pipeline.py."},
            {"main_ai_completed", L"Завершено."},
            {"main_ai_loaded", L"Загружено: {0}"},
            {"main_ai_transcript_saved_suffix", L" | Расшифровка сохранена"},
            {"main_ai_chapters_suffix", L" | Глав: {0}"},
            {"main_ai_failed_title", L"ИИ-обработка завершилась с ошибкой"},
            {"main_ai_failed_hint", L"Проверьте доступность Python, ffmpeg и сети."},
            {"main_backend_mf", L"Windows Media Foundation (D3D11)"},
            {"main_backend_none", L"Не задан"},
            {"main_no_media_loaded", L"Медиа не загружено.\nБэкенд: {0}"},
            {"main_mi_path", L"Путь: {0}"},
            {"main_mi_size", L"\nРазмер: {0}"},
            {"main_mi_resolution", L"\nРазрешение: {0}"},
            {"main_mi_duration", L"\nДлительность: {0}"},
            {"main_mi_position", L"\nПозиция: {0}"},
            {"main_mi_speed", L"\nСкорость: {0}"},
            {"main_mi_backend", L"\nБэкенд: {0}"},
            {"main_media_info_title", L"MediaInfo / Свойства"},
            {"main_mini_unavailable", L"Мини-плеер недоступен"},
            {"main_mini_unavailable_msg", L"Компактный режим отклонил запрос."},
            {"main_about_details", L"100% родная оболочка WinUI 3 (Windows App SDK)\nЛицензия: GPL-3.0\nАктивный бэкенд: {0}\nКонфиг: {1}"},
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
