#include "unicode.h"
#include "unicode_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

enum {
    PROP_CATEGORY = 0x1F,
    PROP_DIGIT = 1 << 5,
    PROP_NUMERIC = 1 << 6,
    PROP_SPACE = 1 << 7,
    PROP_NFKC_INERT = 1 << 8,
    PROP_FOLD_SAME = 1 << 9,
    PROP_BITS = 10
};

enum {
    HANGUL_S = 0xAC00, HANGUL_L = 0x1100, HANGUL_V = 0x1161, HANGUL_T = 0x11A7,
    HANGUL_L_COUNT = 19, HANGUL_V_COUNT = 21, HANGUL_T_COUNT = 28,
    HANGUL_N_COUNT = HANGUL_V_COUNT * HANGUL_T_COUNT,
    HANGUL_S_COUNT = HANGUL_L_COUNT * HANGUL_N_COUNT
};

void *mute_alloc(size_t bytes)
{
    void *pointer = malloc(bytes ? bytes : 1);
    if (!pointer) {
        fputs("mute: out of memory\n", stderr);
        abort();
    }
    return pointer;
}

void *mute_realloc(void *pointer, size_t bytes)
{
    pointer = realloc(pointer, bytes ? bytes : 1);
    if (!pointer) {
        fputs("mute: out of memory\n", stderr);
        abort();
    }
    return pointer;
}

char *mute_strdup(const char *text)
{
    size_t length = strlen(text) + 1;
    return memcpy(mute_alloc(length), text, length);
}

/* ---- properties ---- */

static unsigned properties(mute_char c)
{
    if (c < MUTE_PROP_LOW)
        return mute_prop_low[c];
    if (c > 0x10FFFF)
        return MUTE_CN | PROP_NFKC_INERT | PROP_FOLD_SAME;
    size_t low = 0, high = COUNT(mute_prop_runs);
    while (high - low > 1) {
        size_t middle = low + (high - low) / 2;
        if ((mute_prop_runs[middle] >> PROP_BITS) <= c)
            low = middle;
        else
            high = middle;
    }
    return mute_prop_runs[low] & ((1u << PROP_BITS) - 1);
}

unsigned mute_category(mute_char c) { return properties(c) & PROP_CATEGORY; }

bool mute_isalpha(mute_char c)
{
    unsigned category = properties(c) & PROP_CATEGORY;
    return category >= MUTE_LL && category <= MUTE_LU;
}

bool mute_isdigit(mute_char c) { return (properties(c) & PROP_DIGIT) != 0; }
bool mute_isspace(mute_char c) { return (properties(c) & PROP_SPACE) != 0; }

bool mute_isalnum(mute_char c)
{
    unsigned value = properties(c), category = value & PROP_CATEGORY;
    return (category >= MUTE_LL && category <= MUTE_LU) || (value & PROP_NUMERIC);
}

static unsigned combining_class(mute_char c)
{
    if (c < 0x300 || c > 0x10FFFF)
        return 0;
    size_t low = 0, high = COUNT(mute_ccc_runs);
    while (high - low > 1) {
        size_t middle = low + (high - low) / 2;
        if ((mute_ccc_runs[middle] >> 8) <= c)
            low = middle;
        else
            high = middle;
    }
    return mute_ccc_runs[low] & 0xFF;
}

/* ---- text buffers ---- */

void mute_text_free(mute_text *text)
{
    free(text->data);
    text->data = NULL;
    text->length = text->capacity = 0;
}

void mute_text_clear(mute_text *text) { text->length = 0; }

void mute_text_reserve(mute_text *text, size_t capacity)
{
    if (capacity <= text->capacity)
        return;
    size_t grown = text->capacity ? text->capacity * 2 : 32;
    if (grown < capacity)
        grown = capacity;
    text->data = mute_realloc(text->data, grown * sizeof(mute_char));
    text->capacity = grown;
}

void mute_text_push(mute_text *text, mute_char c)
{
    if (text->length == text->capacity)
        mute_text_reserve(text, text->length + 1);
    text->data[text->length++] = c;
}

void mute_text_append(mute_text *text, const mute_char *source, size_t length)
{
    if (!length)
        return;
    mute_text_reserve(text, text->length + length);
    memcpy(text->data + text->length, source, length * sizeof(mute_char));
    text->length += length;
}

void mute_text_assign(mute_text *text, const mute_char *source, size_t length)
{
    text->length = 0;
    mute_text_append(text, source, length);
}

int mute_compare(const mute_char *a, size_t a_length, const mute_char *b, size_t b_length)
{
    size_t shared = a_length < b_length ? a_length : b_length;
    for (size_t index = 0; index < shared; index++)
        if (a[index] != b[index])
            return a[index] < b[index] ? -1 : 1;
    return a_length == b_length ? 0 : (a_length < b_length ? -1 : 1);
}

bool mute_equal(const mute_char *a, size_t a_length, const mute_char *b, size_t b_length)
{
    return a_length == b_length && (a_length == 0 || memcmp(a, b, a_length * sizeof(mute_char)) == 0);
}

/* ---- UTF-8 ---- */

/* Length of the well-formed sequence at `bytes`, or 0. Sets *out when it is one. */
static size_t utf8_sequence(const unsigned char *bytes, size_t available, mute_char *out)
{
    unsigned char first = bytes[0];
    if (first < 0x80) {
        *out = first;
        return 1;
    }
    size_t length;
    mute_char value, minimum;
    if (first >= 0xC2 && first <= 0xDF) {
        length = 2; value = first & 0x1F; minimum = 0x80;
    } else if (first >= 0xE0 && first <= 0xEF) {
        length = 3; value = first & 0x0F; minimum = 0x800;
    } else if (first >= 0xF0 && first <= 0xF4) {
        length = 4; value = first & 0x07; minimum = 0x10000;
    } else {
        return 0;
    }
    if (available < length)
        return 0;
    for (size_t index = 1; index < length; index++) {
        if ((bytes[index] & 0xC0) != 0x80)
            return 0;
        value = (value << 6) | (bytes[index] & 0x3F);
    }
    if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
        return 0;
    *out = value;
    return length;
}

bool mute_utf8_valid(const char *bytes, size_t length)
{
    const unsigned char *cursor = (const unsigned char *)bytes;
    size_t position = 0;
    while (position < length) {
        mute_char c;
        size_t used = utf8_sequence(cursor + position, length - position, &c);
        if (!used)
            return false;
        position += used;
    }
    return true;
}

void mute_utf8_decode(const char *bytes, size_t length, mute_text *out)
{
    const unsigned char *cursor = (const unsigned char *)bytes;
    size_t position = 0;
    out->length = 0;
    mute_text_reserve(out, length);
    while (position < length) {
        mute_char c;
        size_t used = utf8_sequence(cursor + position, length - position, &c);
        if (!used) {
            c = 0xFFFD;
            used = 1;
        }
        out->data[out->length++] = c;
        position += used;
    }
}

static size_t utf8_width(mute_char c)
{
    return c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
}

size_t mute_utf8_encoded_length(const mute_char *text, size_t length)
{
    size_t bytes = 0;
    for (size_t index = 0; index < length; index++)
        bytes += utf8_width(text[index] > 0x10FFFF ? 0xFFFD : text[index]);
    return bytes;
}

size_t mute_utf8_encode(const mute_char *text, size_t length, char *out)
{
    unsigned char *cursor = (unsigned char *)out;
    for (size_t index = 0; index < length; index++) {
        mute_char c = text[index];
        if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
            c = 0xFFFD;
        if (c < 0x80) {
            *cursor++ = (unsigned char)c;
        } else if (c < 0x800) {
            *cursor++ = (unsigned char)(0xC0 | (c >> 6));
            *cursor++ = (unsigned char)(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            *cursor++ = (unsigned char)(0xE0 | (c >> 12));
            *cursor++ = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
            *cursor++ = (unsigned char)(0x80 | (c & 0x3F));
        } else {
            *cursor++ = (unsigned char)(0xF0 | (c >> 18));
            *cursor++ = (unsigned char)(0x80 | ((c >> 12) & 0x3F));
            *cursor++ = (unsigned char)(0x80 | ((c >> 6) & 0x3F));
            *cursor++ = (unsigned char)(0x80 | (c & 0x3F));
        }
    }
    return (size_t)(cursor - (unsigned char *)out);
}

char *mute_utf8_string(const mute_char *text, size_t length)
{
    char *result = mute_alloc(mute_utf8_encoded_length(text, length) + 1);
    result[mute_utf8_encode(text, length, result)] = '\0';
    return result;
}

/* ---- mappings stored as UTF-16 ---- */

static bool find_key(const uint32_t *keys, size_t count, mute_char c, size_t *found)
{
    size_t low = 0, high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (keys[middle] < c)
            low = middle + 1;
        else
            high = middle;
    }
    *found = low;
    return low < count && keys[low] == c;
}

static void append_utf16(mute_text *out, const uint16_t *units, size_t count)
{
    for (size_t index = 0; index < count; index++) {
        mute_char c = units[index];
        if (c >= 0xD800 && c <= 0xDBFF && index + 1 < count) {
            c = 0x10000 + ((c - 0xD800) << 10) + (units[index + 1] - 0xDC00u);
            index++;
        }
        mute_text_push(out, c);
    }
}

void mute_casefold(const mute_char *source, size_t length, mute_text *out)
{
    out->length = 0;
    mute_text_reserve(out, length);
    for (size_t index = 0; index < length; index++) {
        mute_char c = source[index];
        size_t slot;
        if ((properties(c) & PROP_FOLD_SAME) || !find_key(mute_fold_keys, COUNT(mute_fold_keys), c, &slot))
            mute_text_push(out, c);
        else
            append_utf16(out, mute_fold_pool + mute_fold_offsets[slot],
                         (size_t)(mute_fold_offsets[slot + 1] - mute_fold_offsets[slot]));
    }
}

/* ---- NFKC ---- */

static void decompose(mute_char c, mute_text *out)
{
    /* A character that NFKC leaves alone may still have a decomposition:
       a following mark can then join its base letter instead. */
    if (c < 0xA0) {
        mute_text_push(out, c);
        return;
    }
    if (c >= HANGUL_S && c < HANGUL_S + HANGUL_S_COUNT) {
        mute_char index = c - HANGUL_S;
        mute_text_push(out, HANGUL_L + index / HANGUL_N_COUNT);
        mute_text_push(out, HANGUL_V + (index % HANGUL_N_COUNT) / HANGUL_T_COUNT);
        if (index % HANGUL_T_COUNT)
            mute_text_push(out, HANGUL_T + index % HANGUL_T_COUNT);
        return;
    }
    size_t slot;
    if (find_key(mute_decomp_keys, COUNT(mute_decomp_keys), c, &slot))
        append_utf16(out, mute_decomp_pool + mute_decomp_offsets[slot],
                     (size_t)(mute_decomp_offsets[slot + 1] - mute_decomp_offsets[slot]));
    else
        mute_text_push(out, c);
}

/* Canonical ordering: a stable sort of each run of combining characters. */
static void reorder(mute_text *text)
{
    for (size_t index = 1; index < text->length; index++) {
        unsigned ccc = combining_class(text->data[index]);
        if (!ccc)
            continue;
        mute_char moving = text->data[index];
        size_t position = index;
        while (position > 0 && combining_class(text->data[position - 1]) > ccc) {
            text->data[position] = text->data[position - 1];
            position--;
        }
        text->data[position] = moving;
    }
}

static mute_char compose_pair(mute_char first, mute_char second)
{
    if (first >= HANGUL_L && first < HANGUL_L + HANGUL_L_COUNT
            && second >= HANGUL_V && second < HANGUL_V + HANGUL_V_COUNT)
        return HANGUL_S + ((first - HANGUL_L) * HANGUL_V_COUNT + (second - HANGUL_V)) * HANGUL_T_COUNT;
    if (first >= HANGUL_S && first < HANGUL_S + HANGUL_S_COUNT && (first - HANGUL_S) % HANGUL_T_COUNT == 0
            && second > HANGUL_T && second < HANGUL_T + HANGUL_T_COUNT)
        return first + (second - HANGUL_T);
    size_t low = 0, high = COUNT(mute_compositions) / 3;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        const uint32_t *entry = mute_compositions + middle * 3;
        if (entry[0] < first || (entry[0] == first && entry[1] < second))
            low = middle + 1;
        else
            high = middle;
    }
    if (low < COUNT(mute_compositions) / 3) {
        const uint32_t *entry = mute_compositions + low * 3;
        if (entry[0] == first && entry[1] == second)
            return entry[2];
    }
    return 0;
}

static void compose(mute_text *text)
{
    if (text->length < 2)
        return;
    mute_char *data = text->data;
    size_t starter = 0, written = 1;
    bool has_starter = combining_class(data[0]) == 0;
    /* The class of the last character kept after the starter; 0 means the
       starter itself is the last one kept. */
    unsigned last = has_starter ? 0 : combining_class(data[0]);
    for (size_t index = 1; index < text->length; index++) {
        mute_char c = data[index];
        unsigned ccc = combining_class(c);
        /* Not blocked: next to the starter, or after lower classes only. */
        if (has_starter && (last == 0 || last < ccc)) {
            mute_char composite = compose_pair(data[starter], c);
            if (composite) {
                data[starter] = composite;
                continue;
            }
        }
        if (ccc == 0) {
            starter = written;
            has_starter = true;
            last = 0;
        } else {
            last = ccc;
        }
        data[written++] = c;
    }
    text->length = written;
}

void mute_nfkc(const mute_char *source, size_t length, mute_text *out)
{
    out->length = 0;
    mute_text_reserve(out, length);
    bool inert = true;
    for (size_t index = 0; index < length; index++) {
        if (!(properties(source[index]) & PROP_NFKC_INERT)) {
            inert = false;
            break;
        }
    }
    if (inert) {
        mute_text_append(out, source, length);
        return;
    }
    for (size_t index = 0; index < length; index++)
        decompose(source[index], out);
    reorder(out);
    compose(out);
}
