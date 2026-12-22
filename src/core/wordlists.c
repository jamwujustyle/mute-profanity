#include "wordlists.h"

#include <stdlib.h>
#include <string.h>

#include "files.h"
#include "json.h"

typedef struct {
    mute_char *text;
    size_t length, order;
    const mute_match *match;
} term;

typedef struct {
    term *items;
    size_t count, capacity;
} terms;

struct mute_wordlists {
    char *directory;
    char **errors;
    size_t error_count;
    size_t entry_count;
    terms exact, stems;
    size_t *stem_lengths;
    size_t stem_length_count;
    mute_match *matches;      /* two for each file: a whole word, a stem */
    char **languages;
    size_t file_count;
    mute_text normalized, scratch;
};

void mute_wordlists_normalize(const mute_char *text, size_t length, mute_text *scratch, mute_text *out)
{
    mute_nfkc(text, length, out);
    mute_casefold(out->data, out->length, scratch);
    mute_nfkc(scratch->data, scratch->length, out);
}

static void terms_add(terms *list, const mute_char *text, size_t length, const mute_match *match)
{
    if (list->count == list->capacity) {
        list->capacity = list->capacity ? list->capacity * 2 : 64;
        list->items = mute_realloc(list->items, list->capacity * sizeof(term));
    }
    term *added = &list->items[list->count];
    added->text = mute_alloc(length * sizeof(mute_char));
    memcpy(added->text, text, length * sizeof(mute_char));
    added->length = length;
    added->order = list->count++;
    added->match = match;
}

static int term_order(const void *left, const void *right)
{
    const term *a = left, *b = right;
    int order = mute_compare(a->text, a->length, b->text, b->length);
    return order ? order : (a->order < b->order ? -1 : a->order > b->order);
}

/* Sort for lookup; of equal terms the first one read stays. Returns how many are left. */
static size_t terms_finish(terms *list)
{
    if (!list->count)
        return 0;
    qsort(list->items, list->count, sizeof(term), term_order);
    size_t kept = 1;
    for (size_t index = 1; index < list->count; index++) {
        term *item = &list->items[index], *last = &list->items[kept - 1];
        if (mute_equal(last->text, last->length, item->text, item->length))
            free(item->text);
        else
            list->items[kept++] = *item;
    }
    list->count = kept;
    return kept;
}

static const term *terms_find(const terms *list, const mute_char *text, size_t length)
{
    size_t low = 0, high = list->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = mute_compare(list->items[middle].text, list->items[middle].length, text, length);
        if (!order)
            return &list->items[middle];
        if (order < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return NULL;
}

static void terms_free(terms *list)
{
    for (size_t index = 0; index < list->count; index++)
        free(list->items[index].text);
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static void clear(mute_wordlists *lists)
{
    terms_free(&lists->exact);
    terms_free(&lists->stems);
    free(lists->stem_lengths);
    lists->stem_lengths = NULL;
    lists->stem_length_count = 0;
    for (size_t index = 0; index < lists->error_count; index++)
        free(lists->errors[index]);
    free(lists->errors);
    lists->errors = NULL;
    lists->error_count = 0;
    for (size_t index = 0; index < lists->file_count; index++)
        free(lists->languages[index]);
    free(lists->languages);
    free(lists->matches);
    lists->languages = NULL;
    lists->matches = NULL;
    lists->file_count = 0;
    lists->entry_count = 0;
}

mute_wordlists *mute_wordlists_new(const char *directory)
{
    mute_wordlists *lists = mute_alloc(sizeof(*lists));
    memset(lists, 0, sizeof(*lists));
    lists->directory = mute_strdup(directory);
    return lists;
}

void mute_wordlists_free(mute_wordlists *lists)
{
    if (!lists)
        return;
    clear(lists);
    free(lists->directory);
    mute_text_free(&lists->normalized);
    mute_text_free(&lists->scratch);
    free(lists);
}

size_t mute_wordlists_error_count(const mute_wordlists *lists) { return lists->error_count; }
const char *mute_wordlists_error(const mute_wordlists *lists, size_t index)
{
    return index < lists->error_count ? lists->errors[index] : NULL;
}
size_t mute_wordlists_entry_count(const mute_wordlists *lists) { return lists->entry_count; }

static void diagnose(mute_wordlists *lists, char *message)
{
    if (lists->error_count > MUTE_WORDLIST_MAX_DIAGNOSTICS) {
        free(message);
        return;
    }
    if (lists->error_count == MUTE_WORDLIST_MAX_DIAGNOSTICS) {
        free(message);
        message = mute_strdup("Further word-list diagnostics omitted.");
    }
    lists->errors = mute_realloc(lists->errors, (lists->error_count + 1) * sizeof(char *));
    lists->errors[lists->error_count++] = message;
}

static void diagnose_file(mute_wordlists *lists, const char *name, const char *problem)
{
    mute_buffer message = {0};
    mute_buffer_format(&message, "%s: %s", name, problem);
    diagnose(lists, message.data);
}

static void diagnose_line(mute_wordlists *lists, const char *name, size_t line, const char *problem)
{
    mute_buffer message = {0};
    /* Not %zu: the C library of Windows does not know it. */
    mute_buffer_format(&message, "%s:%lu: %s", name, (unsigned long)line, problem);
    diagnose(lists, message.data);
}

/* str.splitlines: the end of the line that starts at `start`, and where the next begins. */
static size_t line_end(const mute_char *text, size_t length, size_t start, size_t *next)
{
    size_t index = start;
    for (; index < length; index++) {
        mute_char c = text[index];
        if (c == '\n' || c == '\r' || c == 0x0B || c == 0x0C || (c >= 0x1C && c <= 0x1E) || c == 0x85
                || c == 0x2028 || c == 0x2029) {
            *next = index + 1 + (c == '\r' && index + 1 < length && text[index + 1] == '\n');
            return index;
        }
    }
    *next = length;
    return length;
}

static const char *validate(const mute_char *value, size_t length)
{
    bool space = false, control = false;
    for (size_t index = 0; index < length; index++) {
        space = space || mute_isspace(value[index]);
        control = control || mute_is_other(value[index]);
    }
    if (space)
        return "use one word per line; phrases are not supported.";
    if (control)
        return "control and invisible formatting characters are not accepted.";
    size_t stripped = length;
    while (stripped && value[stripped - 1] == '*')
        stripped--;
    if (stripped > MUTE_MAX_TOKEN_CHARS)
        return "word exceeds the 128-character limit.";
    for (size_t index = 0; index + 1 < length; index++)
        if (value[index] == '*')
            return "a wildcard is allowed only once, at the end.";
    return NULL;
}

/* Returns false once the entry limit is reached. */
static bool read_file(mute_wordlists *lists, const char *name, const mute_text *content, size_t file, size_t *entries)
{
    mute_text value = {0};
    size_t line = 0, start = 0;
    bool more = true;
    while (start < content->length && more) {
        size_t next, end = line_end(content->data, content->length, start, &next);
        size_t first = start;
        start = next;
        line++;
        while (first < end && mute_isspace(content->data[first]))
            first++;
        while (end > first && mute_isspace(content->data[end - 1]))
            end--;
        if (first == end || content->data[first] == '#')
            continue;
        mute_wordlists_normalize(content->data + first, end - first, &lists->scratch, &value);
        const char *problem = validate(value.data, value.length);
        if (problem) {
            diagnose_line(lists, name, line, problem);
            continue;
        }
        if (*entries >= MUTE_WORDLIST_MAX_ENTRIES) {
            diagnose(lists, mute_strdup("Word-list entry limit (50000) reached; remaining entries skipped."));
            more = false;
            break;
        }
        (*entries)++;
        bool stem = value.data[value.length - 1] == '*';
        /* Permit copied lists with surrounding quotes or punctuation. */
        size_t from = 0, to = value.length - stem;
        while (from < to && mute_is_punctuation_or_symbol(value.data[from]))
            from++;
        while (to > from && mute_is_punctuation_or_symbol(value.data[to - 1]))
            to--;
        bool word = false;
        for (size_t index = from; index < to && !word; index++)
            word = mute_is_word_character(value.data[index]);
        if (!word) {
            diagnose_line(lists, name, line, "entry must contain a letter or number.");
            continue;
        }
        if (stem && to - from < MUTE_MIN_STEM_CHARS) {
            diagnose_line(lists, name, line, "stem must contain at least 3 characters.");
            continue;
        }
        terms_add(stem ? &lists->stems : &lists->exact, value.data + from, to - from,
                  &lists->matches[file * 2 + stem]);
    }
    mute_text_free(&value);
    return more;
}

static int size_order(const void *left, const void *right)
{
    size_t a = *(const size_t *)left, b = *(const size_t *)right;
    return a < b ? -1 : a > b;
}

size_t mute_wordlists_reload(mute_wordlists *lists)
{
    clear(lists);
    char **names;
    size_t name_count;
    if (!mute_directory_list(lists->directory, &names, &name_count)) {
        diagnose(lists, mute_strdup("Cannot read the word-list directory."));
        return lists->error_count;
    }
    /* Matches are handed out by address, so their storage is sized first. */
    lists->matches = mute_alloc((name_count ? name_count : 1) * 2 * sizeof(mute_match));
    lists->languages = mute_alloc((name_count ? name_count : 1) * sizeof(char *));
    mute_text content = {0};
    size_t entries = 0;
    bool more = true;
    for (size_t index = 0; index < name_count && more; index++) {
        const char *name = names[index];
        size_t size = strlen(name);
        if (size <= 4 || strcmp(name + size - 4, ".txt"))
            continue;
        char *path = mute_path_join(lists->directory, name), *data;
        size_t length;
        mute_file_status status = mute_file_read(path, MUTE_WORDLIST_MAX_FILE_BYTES, false, &data, &length);
        free(path);
        if (status != MUTE_FILE_OK) {
            diagnose_file(lists, name, status == MUTE_FILE_SYMLINK ? "symbolic links are skipped."
                          : status == MUTE_FILE_NOT_REGULAR ? "only regular files are accepted."
                          : status == MUTE_FILE_TOO_LARGE ? "file exceeds the 1 MiB limit." : "cannot read file.");
            continue;
        }
        if (!mute_utf8_valid(data, length)) {
            free(data);
            diagnose_file(lists, name, "file is not valid UTF-8.");
            continue;
        }
        bool marked = length >= 3 && !memcmp(data, "\xEF\xBB\xBF", 3);
        mute_utf8_decode(data + (marked ? 3 : 0), length - (marked ? 3 : 0), &content);
        free(data);
        size_t file = lists->file_count++;
        char *language = mute_alloc(size - 3);
        memcpy(language, name, size - 4);
        language[size - 4] = '\0';
        lists->languages[file] = language;
        lists->matches[file * 2] = (mute_match){language, "custom", "dictionary", true, false};
        lists->matches[file * 2 + 1] = (mute_match){language, "custom", "dictionary", true, true};
        more = read_file(lists, name, &content, file, &entries);
    }
    mute_text_free(&content);
    mute_names_free(names, name_count);
    lists->entry_count = terms_finish(&lists->exact) + terms_finish(&lists->stems);
    if (lists->stems.count) {
        lists->stem_lengths = mute_alloc(lists->stems.count * sizeof(size_t));
        for (size_t index = 0; index < lists->stems.count; index++)
            lists->stem_lengths[index] = lists->stems.items[index].length;
        qsort(lists->stem_lengths, lists->stems.count, sizeof(size_t), size_order);
        for (size_t index = 0; index < lists->stems.count; index++)
            if (!index || lists->stem_lengths[index] != lists->stem_lengths[lists->stem_length_count - 1])
                lists->stem_lengths[lists->stem_length_count++] = lists->stem_lengths[index];
    }
    return lists->error_count;
}

static const mute_match *lookup(const mute_wordlists *lists, const mute_char *token, size_t length)
{
    const term *found = terms_find(&lists->exact, token, length);
    /* The shortest stem that begins the token. */
    for (size_t index = 0; !found && index < lists->stem_length_count; index++) {
        if (lists->stem_lengths[index] > length)
            break;
        found = terms_find(&lists->stems, token, lists->stem_lengths[index]);
    }
    return found ? found->match : NULL;
}

/* The normalized text is left in lists->normalized. */
const mute_match *mute_wordlists_detect(mute_wordlists *lists, const mute_char *text, size_t length)
{
    if (!lists->exact.count && !lists->stems.count)
        return NULL;
    mute_wordlists_normalize(text, length, &lists->scratch, &lists->normalized);
    const mute_char *data = lists->normalized.data;
    size_t total = lists->normalized.length;
    for (size_t index = 0; index < total;) {
        if (mute_isspace(data[index])) {
            index++;
            continue;
        }
        size_t start = index;
        while (index < total && !mute_isspace(data[index]))
            index++;
        size_t end = index;
        while (start < end && mute_is_punctuation_or_symbol(data[start]))
            start++;
        while (end > start && mute_is_punctuation_or_symbol(data[end - 1]))
            end--;
        /* Whole chunks support entries with internal punctuation, such as
           hyphenated words. Plain words are then checked between punctuation. */
        const mute_match *match = lookup(lists, data + start, end - start);
        if (match)
            return match;
        size_t run = start;
        bool inside = false;
        for (size_t position = start; position < end; position++) {
            if (mute_is_word_character(data[position])) {
                if (!inside) {
                    inside = true;
                    run = position;
                }
            } else if (inside) {
                match = lookup(lists, data + run, position - run);
                if (match)
                    return match;
                inside = false;
            }
        }
        if (inside && run != start) {
            match = lookup(lists, data + run, end - run);
            if (match)
                return match;
        }
    }
    return NULL;
}

const mute_match *mute_wordlists_typing(mute_wordlists *lists, const mute_char *text, size_t length)
{
    const mute_match *match = mute_wordlists_detect(lists, text, length);
    if (!match)
        return NULL;
    const mute_text *normalized = &lists->normalized;
    if (match->stem || !normalized->length || !mute_is_word_character(normalized->data[normalized->length - 1]))
        return match;
    return NULL;
}
