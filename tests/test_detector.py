import unittest

from mute_profanity.detector import Detector, Match, MAX_SCAN_CHARS, _DEFAULT, detect, stem_of


def _typed_trigger(word):
    """The typed beginning at which the immediate reaction would fire, if any."""
    return next((word[:length] for length in range(1, len(word) + 1)
                 if _DEFAULT.typing(word[:length])), None)


class DetectorTests(unittest.TestCase):
    def assert_detected(self, words, language):
        for word in words:
            with self.subTest(word=word):
                result = detect(word)
                self.assertIsNotNone(result)
                self.assertEqual(language, result.language)

    def test_english_roots_and_controlled_compounds(self):
        self.assert_detected([
            "fuck", "FUCKING", "motherfucker", "clusterfuck", "fucked", "fuk", "fck",
            "shit", "bullshit", "shitty", "bitch", "sonofabitch", "cunt", "cunts",
            "ass", "asses", "asshole", "dumbass", "dick", "dickhead", "cock", "cocksucker",
            "cum", "cumming", "cumshot", "pussy", "pussies", "bastard", "bollocks",
            "wanker", "twat", "arsehole", "bugger", "douchebag", "pricks", "slut", "whore",
        ], "en")

    def test_russian_mat_and_morphology(self):
        self.assert_detected([
            "хуй", "хуя", "хуе", "хуем", "хуями", "хую", "хуёвый", "хуесос", "нахуй",
            "похуй", "похуизм", "нихуя", "дохуя", "охуеть", "ахуенный", "хули", "хуле",
            "пизда", "пиздец", "пиздеть", "пизжу", "пиздёж", "пиздить", "распиздяй",
            "пиздобол", "пиздануть", "спиздили", "пиздюли", "пездец", "ёб", "ебать",
            "ебаный", "ебучий", "ебло", "ебля", "ебусь", "ебёт", "заебал", "заебись",
            "выебать", "съебать", "съебаться", "въебать", "въебался", "подъебать", "разъебать",
            "объебал", "наебал", "ёбаный", "долбоёб", "долбаеб",
            "бля", "блять", "блядь", "блядина", "блядский", "блядство",
        ], "ru")

    def test_russian_vulgarities(self):
        self.assert_detected([
            "сука", "суки", "суку", "сукой", "сучка", "сучки", "сучара", "гондон", "гандон",
            "мудак", "мудила", "залупа", "говно", "говнюк", "дерьмо", "дерьмовый", "жопа",
            "хер", "херня", "нахер", "охереть", "срать", "насрать", "сраный", "срач", "шлюха",
        ], "ru")

    def test_transliteration(self):
        self.assert_detected([
            "huy", "hui", "huj", "xyй", "nahui", "nahuy", "pohuy", "ohuet", "huesos",
            "pizda", "pizdets", "pizdec", "pizdet", "blya", "blyat", "blyad", "bljad",
            "ebat", "ebal", "yebat", "yobnut", "zaebis", "zaebal", "dolboeb", "gavno",
            "govno", "zhopa", "mudak", "suka", "hер", "пizda",
        ], "ru")

    def test_obfuscation_and_punctuation(self):
        self.assert_detected([
            "ｆｕｃｋ", "fuuuuck", "f.u.c.k", "f_u_c_k", "f u c k", "fu-ck", "f*ck",
            "f**k", "f#ck", "$hit", "sh!t", "sh1t", "5hit", "b!tch", "b1tch", "@sshole",
            "сunt", "fuсk", "fu\u200bck", "f\u2060uck", "f\u0301uck", "(fuck!)", "aassss",
        ], "en")
        self.assert_detected([
            "бляяяять", "хууууй", "пиииздец", "х.у.й", "п-и-з-д-а", "бл*дь", "п***а",
            "xуй", "хyй", "хyи", "6лядь", "п1зда", "пизд@", "бляtь", "бля\u200bдь", "(блядь!)",
        ], "ru")

    def test_common_innocent_words_are_safe(self):
        words = [
            "страхуй", "подстрахуй", "страхуем", "страхуется", "хулиган", "хулиганы", "учеба",
            "учёба", "флаг", "флаги", "ребенок", "небо", "небылица", "лебедь", "хлеб", "зебра",
            "дебют", "себя", "себе", "себестоимость", "бляха", "блямба", "рубля", "сучок",
            "Херсон", "херсонский", "херес", "херувим", "гребу", "гребля", "потреба",
            "веб", "вебинар", "вебсайт", "Вебер", "Себастьян", "себорея", "педикюр", "педикулез",
            "ship", "shipping", "class", "classic", "analysis", "Scunthorpe", "cucumber",
            "document", "assembly", "assessment", "assess", "assets", "assassin", "assignment",
            "assistance", "pass", "grass", "cocktail", "cockpit", "cockroach", "cockatoo", "peacock",
            "Dickens", "Dickinson", "shiitake", "shitake", "hue", "hues", "human", "ebay", "ebike",
            "ebitda", "job", "jobs", "jobsite", "jobless", "title", "country", "Saturday", "hello world",
            "her", "other", "usher", "posher", "rasher", "sheer", "Hera", "Heraclitus", "herald",
            "hernia", "dermatology", "dermatitis", "dermatologist", "Fukuoka", "Fukuyama", "spake",
            "who're", "Shi'ite", "Shi'ites", "shiitakes", "niggard", "niggardly", "shtick", "shtik",
            "Huygens", "Huitzilopotchli", "Donahue's", "As's",
        ]
        for word in words:
            with self.subTest(word=word):
                self.assertIsNone(detect(word))

    def test_numbers_and_identifiers_are_never_words(self):
        for text in ("455", "361", "381", "3614", "4551234", "45535", "0361", "5361", "3647", "3605",
                     "a55", "as5", "4ss", "eb1", "EB-1", "5ht", "5-HT", "f49", "fa9", "a55b2c", "A$5",
                     "4 5 5", "3-6-1", "4.5.5", "12345", "1st", "2nd", "360p", "h264", "x86", "i7",
                     "b2b", "k8s", "mp3", "7zip", "+7 455 361 38 11", "2024-12-22", "0x455"):
            with self.subTest(text=text):
                self.assertIsNone(detect(text))
                self.assertIsNone(_typed_trigger(text))
        self.assertTrue(all(detect(str(number)) is None for number in range(20000)))

    def test_digits_still_disguise_letters_inside_real_words(self):
        self.assert_detected(["sh1t", "5hit", "b1tch", "a55hole", "n1gger", "d1ckhead", "fuck1ng"], "en")
        self.assert_detected(["п1зда", "6лядь", "p1zda"], "ru")

    def test_symbol_masks_at_either_edge_of_a_word(self):
        self.assert_detected(["a$$", "@ss", "$hit", "a$$hole", "@$$hole", "sh!t"], "en")
        for text in ("$5", "5$", "100$", "US$", "A$5", "wow!", "cash$", "me@home", "$$$", "@"):
            with self.subTest(text=text):
                self.assertIsNone(detect(text))

    def test_cyrillic_words_are_not_read_as_english_lookalikes(self):
        for word in ("соск", "соска", "соски", "соскучился", "соскочить", "асс", "ассортимент", "кок"):
            with self.subTest(word=word):
                self.assertIsNone(detect(word))
        # A Latin letter in the word is what makes it a disguise.
        self.assert_detected(["сосk", "fuсk", "сunt"], "en")

    def test_cyrillic_words_are_not_respelled_into_transliterated_roots(self):
        for word in ("высшую", "Шуя", "Шуйский", "ошую", "эбби", "Эбигейл", "нашу"):
            with self.subTest(word=word):
                self.assertIsNone(detect(word))

    def test_more_innocent_words_found_by_the_dictionary_audit(self):
        words = [
            "сухую", "всухую", "насухую", "безухую", "всеблагой", "отсебятина", "несебялюбивый",
            "сваебойный", "подебоширить", "подебатировать", "педикеб", "агавный", "саговник",
            "говение", "говенье", "заговенье", "разговение", "Ахернар", "херр", "Херман", "Херцог",
            "Хёрли", "Херберт", "Херст", "сученый", "сучение", "суккулент", "ссуда", "ссудный",
            "Уссурийск", "рассудок", "вассал", "пассат", "ссылка", "ссадина", "хулиганить", "Хулио",
            "барсука", "Сукачёв", "мандарин", "бляшка", "наиболее", "приобрести", "дерматолог",
            "ebbing", "jobbing", "heebie-jeebies", "Zaheer", "Asuka", "Sasuke", "shui", "Shuichi",
            "Shuji", "Huizhou", "Huizinga", "Huynh", "huir", "huida", "huevos", "Donahue", "Nahuatl",
            "sukiyaki", "Fukushima", "Doherty", "Dermot", "dermoid", "xerography", "Kherson",
            "pussycat", "pussyfoot", "retardant", "prickly", "arsenic", "Scunthorpe's", "shittim",
            "Jobim", "EBITDA", "SEBI", "assassination", "cumulonimbus", "cocker", "dickey",
            "сучья", "сучьев", "сучьям", "сучьями", "сучьях", "ссебя",
        ]
        for word in words:
            with self.subTest(word=word):
                self.assertIsNone(detect(word))
                self.assertIsNone(_typed_trigger(word))

    def test_roots_added_or_repaired(self):
        self.assert_detected([
            "ссать", "ссал", "ссаный", "ссыт", "ссыкло", "поссать", "нассал", "обоссать", "зассал",
            "дрочить", "подрочил", "ублюдок", "ублюдки", "выблядок", "пидр", "пидер", "гавно",
            "сьебался", "подьебка", "йобаный", "дермо", "херь", "херовый", "охереть", "похерил",
        ], "ru")
        self.assert_detected(["pidr", "pidor", "pider", "ohuel", "ohuenno", "huilo", "huinya", "sukaaa"], "ru")

    def test_typing_reacts_only_to_settled_matches(self):
        settled = {"fuck": "fuck", "fucking": "fuck", "motherfucker": "motherfuck", "asshole": "asshole",
                   "shitty": "shitty", "bitches": "bitch", "cunts": "cunt", "b1tches": "b1tch",
                   "блядь": "бляд", "пиздец": "пизд", "хуйня": "хуи"[:2] + "й", "ебать": "ебат",
                   "съебался": "съеб", "херня": "херн", "говно": "говн", "мудак": "мудак",
                   "pizdec": "pizd", "blyat": "blyat", "nahuya": "nahuya"}
        for word, trigger in settled.items():
            with self.subTest(word=word):
                self.assertEqual(_typed_trigger(word), trigger)

    def test_boughs_are_ordinary_but_the_adjective_stays_blocked(self):
        for word in ("сучье", "сучьих", "сучьего", "сучка"):
            with self.subTest(word=word):
                self.assertIsNotNone(detect(word))
        self.assertIsNone(_DEFAULT.typing("сучь"))
        self.assertIsNotNone(_DEFAULT.typing("сучьих"))

    def test_typing_waits_while_a_word_could_still_be_innocent(self):
        for word in ("ass", "cock", "dick", "cum", "arse", "prick", "fuk", "sht", "shit", "retard",
                     "nigga", "fag", "сука", "суки", "бля", "хули", "хер", "педик", "еб", "ссать",
                     "suka", "hui", "huy", "blya", "ebi", "xer", "herni", "naher", "f**k"):
            with self.subTest(word=word):
                self.assertIsNotNone(detect(word), "the finished word is still a match")
                self.assertIsNone(_typed_trigger(word))
                for ending in (".", ",", "!", "?", ")"):
                    self.assertIsNotNone(_DEFAULT.typing(word + ending), "punctuation ends the word")

    def test_typing_judges_only_the_unfinished_last_word(self):
        self.assertIsNotNone(_DEFAULT.typing("hello,fuck"))
        self.assertIsNone(_DEFAULT.typing("hello,ass"))
        self.assertIsNotNone(_DEFAULT.typing("ass,hello"))
        self.assertIsNone(_DEFAULT.typing("a.s.s"))
        self.assertIsNotNone(_DEFAULT.typing("f.u.c.k"))
        self.assertIsNone(_DEFAULT.typing(""))
        self.assertIsNone(_DEFAULT.typing("hello"))

    def test_abbreviations_are_optional(self):
        strict = Detector(filter_abbreviations=True)
        for word, language in (("wtf", "en"), ("STFU", "en"), ("omfg", "en"), ("нах", "ru"), ("пох", "ru"),
                               ("хз", "ru"), ("пздц", "ru"), ("ёпт", "ru")):
            with self.subTest(word=word):
                self.assertIsNone(detect(word))
                self.assertEqual(strict.detect(word).language, language)
                self.assertEqual(strict.detect(word).category, "abbreviation")
                self.assertIsNone(strict.typing(word), "a short form waits for the end of the word")
        for word in ("находка", "похож", "wtframe", "mofongo", "hz", "nah"):
            with self.subTest(word=word):
                self.assertIsNone(strict.detect(word))
        self.assertIsNone(Detector(filter_abbreviations=True, filter_en=False).detect("wtf"))
        self.assertIsNone(Detector(filter_abbreviations=True, filter_ru=False).detect("нах"))

    def test_configured_words_with_digits_match_only_as_written(self):
        detector = Detector(extra_words=["a55", "sh1p"], allow_words=["455"])
        self.assertIsNotNone(detector.detect("a55"))
        self.assertIsNotNone(detector.detect("A55"))
        self.assertIsNone(detector.detect("455"))
        self.assertIsNone(detector.detect("a555"))
        self.assertIsNotNone(detector.detect("sh1p"))
        self.assertIsNotNone(detector.detect("ship"), "a word-like entry also covers its plain spelling")
        self.assertIsNone(detector.typing("a55"), "an exact custom word waits for its boundary")
        self.assertIsNotNone(detector.typing("a55 "))

    def test_sentences(self):
        self.assertEqual("ru", detect("Привет, ну блядь, опять!").language)
        self.assertEqual("en", detect("This is bullshit.").language)
        self.assertIsNone(detect("Я изучаю английский, Python и работу со строками."))
        self.assertIsNone(detect("The class assignment is a document about shipping."))

    def test_language_toggles(self):
        english = Detector(filter_ru=False)
        russian = Detector(filter_en=False)
        self.assertIsNone(english.detect("пизда"))
        self.assertIsNone(english.detect("pizda"))
        self.assertIsNotNone(english.detect("fuck"))
        self.assertIsNone(russian.detect("fuck"))
        self.assertIsNotNone(russian.detect("пизда"))
        self.assertIsNone(Detector(filter_ru=False, filter_en=False).detect("fuck пизда"))

    def test_allow_and_extra_words(self):
        detector = Detector(allow_words=["ass", "сука"], extra_words=["darn", "блин"])
        self.assertIsNone(detector.detect("ass"))
        self.assertIsNone(detector.detect("сука"))
        self.assertIsNotNone(detector.detect("asshole"))
        self.assertEqual(Match("en", "custom", "custom"), detector.detect("DARN"))
        self.assertEqual(Match("ru", "custom", "custom"), detector.detect("блин"))
        self.assertIsNone(Detector(extra_words=["блин"], filter_ru=False).detect("блин"))
        self.assertIsNone(Detector(extra_words=[".*"]).detect("anything"))

    def test_no_text_in_result_or_detector_state(self):
        detector = Detector()
        result = detector.detect("private prefix fuck private suffix")
        self.assertEqual({"language", "category", "rule_id"}, set(Match.__dataclass_fields__))
        self.assertNotIn("private", repr(result))
        self.assertNotIn("private", repr(vars(detector)))

    def test_bounded_inputs_and_clipped_word(self):
        self.assertIsNone(detect("a" * 1_000_000))
        self.assertIsNone(detect("a" * 100_000 + "ass"))
        self.assertIsNotNone(detect("a" * 100_000 + " fuck"))
        self.assertIsNone(detect("fuck " + "a " * MAX_SCAN_CHARS))
        self.assertIsNotNone(detect(" " + "fuck" + " " * (MAX_SCAN_CHARS - 4)))
        self.assertIsNone(detect(("a." * 100_000)))
        self.assertIsNone(detect("f" + "\u200b" * 100_000 + "uck"))
        self.assertIsNone(detect(""))
        self.assertRaises(TypeError, detect, None)


class BlockedStemTests(unittest.TestCase):
    def test_blocked_word_with_asterisk_covers_every_word_that_starts_with_it(self):
        detector = Detector(extra_words=["darn*", "\u0431\u043b\u0438\u043d*", "heck"])
        for text in ("darn", "DARNED", "darnit", "d4rned", "oh darnit.", "\u0431\u043b\u0438\u043d",
                     "\u0431\u043b\u0438\u043d\u0447\u0438\u043a", "heck"):
            with self.subTest(text=text):
                self.assertEqual(detector.detect(text).category, "custom")
        for text in ("dar", "darling", "undarned", "hecker", "\u0431\u043b\u0438", "darn*"[:3]):
            with self.subTest(text=text):
                self.assertIsNone(detector.detect(text))

    def test_stem_is_settled_while_typing_and_a_whole_word_waits(self):
        detector = Detector(extra_words=["darn*", "heck"])
        self.assertIsNone(detector.typing("dar"))
        self.assertIsNotNone(detector.typing("darn"))
        self.assertIsNotNone(detector.typing("darne"))
        self.assertIsNone(detector.typing("heck"))
        self.assertIsNotNone(detector.typing("heck "))

    def test_short_or_misplaced_asterisk_is_not_a_stem(self):
        self.assertEqual(stem_of("darn*"), "darn")
        self.assertEqual(stem_of(" Darn* "), "Darn")
        for word in ("da*", "*", "darn", "da*rn*", "*darn"):
            with self.subTest(word=word):
                self.assertIsNone(stem_of(word))
        detector = Detector(extra_words=["da*", "*"])
        for text in ("da", "dab", "day", "x"):
            with self.subTest(text=text):
                self.assertIsNone(detector.detect(text))

    def test_allowed_word_still_wins_over_a_stem_and_language_switch_applies(self):
        detector = Detector(extra_words=["darn*"], allow_words=["darning"])
        self.assertIsNone(detector.detect("darning"))
        self.assertIsNotNone(detector.detect("darned"))
        self.assertIsNone(Detector(extra_words=["darn*"], filter_en=False).detect("darned"))


if __name__ == "__main__":
    unittest.main()
