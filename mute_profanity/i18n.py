"""Interface texts in English and Russian.

``Texts(language)`` returns a function that looks a text up by key and fills
in its values. The language comes from the ``ui_language`` setting; "auto"
follows the system language. The cooldown screen stays English on purpose.
"""

from __future__ import annotations

import os
import sys

LANGUAGES = ("en", "ru")

# key: (English, Russian)
_TEXTS = {
    # Shared by the Linux and Windows settings windows.
    "subtitle": ("Less swearing. More meaning.", "Меньше брани. Больше смысла."),
    "enabled": ("Filter enabled", "Фильтр включён"),
    "instant": ("React immediately", "Мгновенная реакция"),
    "instant_hint": (
        "Reacts as soon as a word can no longer become an ordinary one. A short word that also "
        "begins ordinary words (ass → assume) is checked when the word ends. When off, every "
        "word is checked after a space or Enter.",
        "Срабатывает, как только слово уже не может стать обычным. Короткое слово, с которого "
        "начинаются и обычные (себ → себя), проверяется в конце. Если выключено — всегда после "
        "пробела или Enter."),
    "erase": ("Erase the blocked word", "Стирать заблокированное слово"),
    "erase_hint": ("Removes the letters already typed, where the application allows it.",
                   "Убирает уже набранные буквы там, где приложение это позволяет."),
    "cooldown": ("Pause after a swear word, s", "Пауза после ругательства, с"),
    "escalate": ("Lengthen the pause on repeats", "Увеличивать паузу при повторах"),
    "escalate_hint": ("Quick repeated attempts lead to a longer pause.",
                      "Быстрые повторные попытки приводят к более долгой паузе."),
    "beep": ("Warning sound", "Звуковой сигнал"),
    "filter_ru": ("Russian profanity", "Русская брань"),
    "filter_en": ("English profanity", "Английская брань"),
    "abbreviations": ("Abbreviations", "Сокращения"),
    "abbreviations_hint": ("wtf, stfu, omfg; нах, пох, хз.", "wtf, stfu, omfg; нах, пох, хз."),
    "allow_title": ("Allowed words", "Разрешённые слова"),
    "allow_hint": ("Whole words, one per line. They are never blocked.",
                   "Полные слова, по одному на строке. Они никогда не блокируются."),
    "extra_title": ("My blocked words", "Мои запрещённые слова"),
    "extra_hint": (
        "One word per line. An asterisk at the end blocks every word that starts this way "
        "(darn*, at least 3 letters).",
        "По одному слову на строке. Звёздочка в конце блокирует все слова с таким началом "
        "(блин*, минимум 3 буквы)."),
    "dictionaries_title": ("Add a language or your own dictionary", "Добавить язык или свой словарь"),
    "dictionaries_text": (
        "Put a .txt file into the dictionary folder. Any language: UTF-8, one word per line. "
        "Lines with # are comments. Add * at the end for a word stem of at least 3 letters.",
        "Поместите текстовый файл .txt в папку словарей. Любой язык: UTF-8, одно слово на строке. "
        "Строки с # — комментарии. Для корня слова добавьте * в конце; корень должен содержать "
        "минимум 3 буквы."),
    "dictionaries_note": (
        "New files and changes are picked up automatically. You can check the result below.",
        "Новые файлы и изменения подхватываются автоматически. Проверить результат можно ниже."),
    "open_dictionaries": ("Open dictionaries", "Открыть словари"),
    "dictionary_folder": ("Dictionary folder: {path}", "Папка словарей: {path}"),
    "tester_title": ("Check a word", "Проверить слово"),
    "tester_placeholder": ("Type a word to check locally", "Введите слово для локальной проверки"),
    "tester_button": ("Check", "Проверить"),
    "tester_note": ("The check uses the settings shown here and saves nothing.",
                    "Проверка использует текущие настройки и ничего не сохраняет."),
    "tester_empty": ("Type a word to check.", "Введите слово для проверки."),
    "tester_allowed": ("Allowed by the current rules.", "Разрешено текущими правилами."),
    "tester_blocked_now": ("Blocked immediately · {rule}.", "Будет заблокировано сразу · {rule}."),
    "tester_blocked_end": ("Blocked when the word ends · {rule}.",
                           "Будет заблокировано в конце слова · {rule}."),
    "tester_failed": ("Could not check: {error}", "Не удалось проверить: {error}"),
    "rule_dictionary": ("dictionary {name}.txt", "словарь {name}.txt"),
    "rule_custom": ("your blocked words", "мои запрещённые слова"),
    "rule_en_profanity": ("English profanity", "английская брань"),
    "rule_ru_profanity": ("Russian profanity", "русская брань"),
    "rule_en_slur": ("English slur", "английское оскорбление"),
    "rule_ru_slur": ("Russian slur", "русское оскорбление"),
    "rule_en_abbreviation": ("English abbreviation", "английское сокращение"),
    "rule_ru_abbreviation": ("Russian abbreviation", "русское сокращение"),
    "stats_title": ("Progress", "Прогресс"),
    "track_stats": ("Count reactions", "Считать срабатывания"),
    "track_stats_hint": ("Only dates and counts are stored: no words, no applications.",
                         "Сохраняются только даты и количество — без слов и приложений."),
    "stats_none": ("No reactions have been counted yet.", "Срабатываний пока не было."),
    "stats_counts": ("Today: {today} · Last 7 days: {week} · Total: {total}",
                     "Сегодня: {today} · За 7 дней: {week} · Всего: {total}"),
    "stats_clean": ("Days without a reaction: {clean} · Longest clean run: {best}",
                    "Дней без брани: {clean} · Рекорд: {best}"),
    "stats_reset": ("Reset counters", "Сбросить счётчики"),
    "stats_reset_done": ("Counters were reset.", "Счётчики сброшены."),
    "pause_minutes": ("Pause length, min", "Длительность паузы, мин"),
    "pause_minutes_hint": ("For the Pause button and Ctrl+Shift+F12.",
                           "Для кнопки «Пауза» и Ctrl+Shift+F12."),
    "ui_language": ("Interface language", "Язык интерфейса"),
    "ui_language_hint": ("Changes the next time Settings opens.",
                         "Изменится при следующем открытии настроек."),
    "language_auto": ("Automatic", "Авто"),
    "language_en": ("English", "English"),
    "language_ru": ("Русский", "Русский"),
    "pause_button": ("Pause {minutes} min", "Пауза {minutes} мин"),
    "resume_button": ("Resume", "Продолжить"),
    "save_button": ("Save", "Сохранить"),
    "saved": ("Settings saved.", "Настройки сохранены."),
    "save_failed": ("Could not save: {error}", "Не удалось сохранить: {error}"),
    "paused": ("Paused for {minutes} min.", "Пауза включена на {minutes} мин."),
    "resumed": ("The pause has ended.", "Пауза снята."),
    "word_too_many": ("Each list can hold at most 1000 words.",
                      "В каждом списке может быть не больше 1000 слов."),
    "word_too_long": ("A word cannot be longer than 128 characters.",
                      "Слово не должно быть длиннее 128 символов."),
    "word_spaces": ("Use one word per line, without spaces inside.",
                    "Укажите по одному слову на строке, без пробелов внутри."),
    "word_allow_star": ("An allowed word is a whole word, without an asterisk.",
                        "Разрешённое слово — целое слово, без звёздочки."),
    "word_stem": ("Put the asterisk at the end, after at least 3 characters (darn*).",
                  "Звёздочка ставится в конце, после минимум 3 символов (блин*)."),
    "word_no_letters": ("A word needs at least one letter or digit.",
                        "В слове должна быть хотя бы одна буква или цифра."),
    "privacy": (
        "Fully offline · No AI, no subscriptions\nTyped text is never logged. Only the word "
        "being typed is kept in memory.",
        "Полностью офлайн · Без ИИ и подписок\nТекст не записывается в журнал. В памяти хранится "
        "только текущее набираемое слово."),

    # Linux settings window.
    "heading": ("A habit can be changed", "Привычку можно изменить"),
    "intro": ("A local profanity filter with a pause after each reaction.",
              "Локальный фильтр брани с паузой после срабатывания."),
    "intro_detail": (
        "Ordinary typing stays the same. On a match the key is blocked and the word you started "
        "is erased where the application allows it.",
        "Обычный набор остаётся привычным. При совпадении клавиша блокируется, а начатое слово "
        "стирается там, где приложение это позволяет."),
    "start_button": ("Start the filter in the background", "Запустить фильтр в фоне"),
    "where_title": ("Where the filter works and how to switch language",
                    "Где работает фильтр и как переключать язык"),
    "where_text": (
        "Works only with the «Тише EN» / «Тише RU» input sources, in applications that use IBus. "
        "Super+Space switches language. Ctrl+Shift+F12 pauses the filter.",
        "Работает только с источниками ввода «Тише EN» / «Тише RU» в приложениях с IBus. "
        "Super+Space — сменить язык. Ctrl+Shift+F12 — пауза."),
    "where_note": (
        "The start button loads the input method and replaces the ordinary US/RU sources with "
        "Тише EN/RU. Other layouts are kept. After that this window can be closed: IBus starts "
        "the filter by itself when you type.",
        "Кнопка «Запустить фильтр в фоне» загружает метод ввода и заменяет обычные US/RU на "
        "Тише EN/RU. Другие раскладки сохраняются. После активации окно можно закрыть: IBus "
        "запускает фильтр самостоятельно при наборе."),
    "keyboard_settings": ("Keyboard settings", "Настройки клавиатуры"),
    "keyboard_fallback": ("Open system settings → Keyboard → Input Sources.",
                          "Откройте настройки системы → Клавиатура → Источники ввода."),
    "status_loading": ("Loading the input method. This takes a few seconds…",
                       "Загружаем метод ввода. Это займёт несколько секунд…"),
    "status_disabled": ("The filter is off. Turn it on and save the settings.",
                        "Фильтр выключен. Включите его и сохраните настройки."),
    "status_paused": ("Paused until {time}. Then the filter continues.",
                      "Пауза до {time}. Затем фильтр продолжит работу."),
    "status_active": (
        "A Тише source is active. The filter works in the background; this window can be closed.",
        "Активен источник Тише. Фильтр работает в фоне; окно настроек можно закрыть."),
    "status_modal_pending": (
        "The full-desktop GNOME lock turns on after you sign in again.",
        "Блокировка всего рабочего стола GNOME включится после нового входа в сеанс."),
    "activation_done": (
        "Sources are set up. The current status is shown above. Super+Space switches language.",
        "Источники настроены. Текущий статус показан выше. Super+Space — сменить язык."),
    "activation_failed": ("Could not turn the filter on.", "Не удалось включить фильтр."),

    # Windows settings window.
    "win_heading": ("Watch your language.", "Следите за речью."),
    "win_intro": ("An offline Russian / English profanity filter. No AI, accounts or subscriptions.",
                  "Офлайн-фильтр русской и английской брани. Без ИИ, учётных записей и подписок."),
    "win_start": ("Start in background", "Запустить в фоне"),
    "win_stop": ("Stop filtering", "Остановить фильтр"),
    "win_behavior": ("Behavior", "Поведение"),
    "win_filter": ("What to filter", "Что фильтровать"),
    "win_other": ("Pause and interface", "Пауза и интерфейс"),
    "win_extra_note": ("Pause filtering before entering a blocked word here.",
                       "Перед вводом запрещённого слова сюда поставьте фильтр на паузу."),
    "win_dictionaries_note": ("Files reload automatically.", "Файлы подхватываются автоматически."),
    "win_privacy": (
        "Typed text is never logged. The background filter keeps only the current word in "
        "memory. Ctrl+Shift+F12 pauses filtering.",
        "Текст не записывается в журнал. Фоновый фильтр хранит в памяти только текущее слово. "
        "Ctrl+Shift+F12 — пауза."),
    "win_cooldown_invalid": ("The pause after a swear word must be a whole number from 3 to 60 seconds.",
                             "Пауза после ругательства — целое число от 3 до 60 секунд."),
    "win_pause_invalid": ("The pause length must be a whole number from 1 to 120 minutes.",
                          "Длительность паузы — целое число от 1 до 120 минут."),
    "win_resumed": ("Filtering resumed if the background process is running.",
                    "Пауза снята; фильтр работает, если запущен фоновый процесс."),
    "win_updating": ("Updating the background filter…", "Обновляем фоновый фильтр…"),
    "win_timeout": ("The background command timed out. Run Doctor from the launcher for details.",
                    "Фоновая команда не ответила вовремя. Запустите Doctor для диагностики."),
    "win_update_failed": ("Could not update the background filter.",
                          "Не удалось обновить фоновый фильтр."),
    "win_not_running": ("The background process is not running. Click Start in background.",
                        "Фоновый процесс не запущен. Нажмите «Запустить в фоне»."),
    "win_unavailable": (
        "Background status is unavailable. Start the filter, then use Doctor to verify it.",
        "Состояние фонового процесса недоступно. Запустите фильтр и проверьте его через Doctor."),
    "win_disabled": ("The background process is running; filtering is disabled.",
                     "Фоновый процесс запущен; фильтр выключен."),
    "win_paused": ("Filtering paused until {time}.", "Пауза до {time}."),
    "win_running": ("The background filter is running. You can close this settings window.",
                    "Фильтр работает в фоне. Окно настроек можно закрыть."),
}


def system_language() -> str:
    """"ru" when the system interface is Russian, otherwise "en"."""
    for name in ("LC_ALL", "LC_MESSAGES", "LANGUAGE", "LANG"):
        value = os.environ.get(name, "").strip().casefold()
        if value and value not in ("c", "posix") and not value.startswith(("c.", "posix.")):
            return "ru" if value.startswith("ru") else "en"
    if sys.platform == "win32":
        try:
            import ctypes

            # The primary language is the low ten bits; 0x19 is Russian.
            return "ru" if ctypes.windll.kernel32.GetUserDefaultUILanguage() & 0x3FF == 0x19 else "en"
        except (AttributeError, OSError):
            pass
    return "en"


def resolve(choice: str) -> str:
    return choice if choice in LANGUAGES else system_language()


class Texts:
    """Look a text up by key in one language: ``text("paused", minutes=5)``."""

    def __init__(self, choice: str = "auto"):
        self.language = resolve(choice)
        self._column = LANGUAGES.index(self.language)

    def __call__(self, key: str, **values) -> str:
        text = _TEXTS[key][self._column]
        return text.format(**values) if values else text

    def rule(self, match) -> str:
        """Name the rule behind a match without repeating the typed text."""
        if hasattr(match, "stem"):
            return self("rule_dictionary", name=match.language)
        category = getattr(match, "category", "profanity")
        if category == "custom":
            return self("rule_custom")
        key = f"rule_{getattr(match, 'language', 'en')}_{category}"
        return self(key if key in _TEXTS else "rule_custom")

    def word_error(self, error) -> str:
        return self(f"word_{error.code}")
