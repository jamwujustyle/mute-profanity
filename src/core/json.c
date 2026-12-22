#include "json.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "unicode.h"

enum { MAX_DEPTH = 64 };

/* ---- output ---- */

void mute_buffer_free(mute_buffer *buffer)
{
    free(buffer->data);
    buffer->data = NULL;
    buffer->length = buffer->capacity = 0;
}

void mute_buffer_append(mute_buffer *buffer, const char *bytes, size_t length)
{
    if (buffer->length + length + 1 > buffer->capacity) {
        size_t grown = buffer->capacity ? buffer->capacity * 2 : 128;
        while (grown < buffer->length + length + 1)
            grown *= 2;
        buffer->data = mute_realloc(buffer->data, grown);
        buffer->capacity = grown;
    }
    if (length)
        memcpy(buffer->data + buffer->length, bytes, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
}

void mute_buffer_text(mute_buffer *buffer, const char *text) { mute_buffer_append(buffer, text, strlen(text)); }

void mute_buffer_format(mute_buffer *buffer, const char *format, ...)
{
    char small[256];
    va_list arguments;
    va_start(arguments, format);
    int needed = vsnprintf(small, sizeof(small), format, arguments);
    va_end(arguments);
    if (needed < 0)
        return;
    if ((size_t)needed < sizeof(small)) {
        mute_buffer_append(buffer, small, (size_t)needed);
        return;
    }
    char *large = mute_alloc((size_t)needed + 1);
    va_start(arguments, format);
    vsnprintf(large, (size_t)needed + 1, format, arguments);
    va_end(arguments);
    mute_buffer_append(buffer, large, (size_t)needed);
    free(large);
}

void mute_buffer_json_string(mute_buffer *buffer, const char *text)
{
    mute_buffer_append(buffer, "\"", 1);
    for (const unsigned char *cursor = (const unsigned char *)text; *cursor; cursor++) {
        switch (*cursor) {
        case '"': mute_buffer_append(buffer, "\\\"", 2); break;
        case '\\': mute_buffer_append(buffer, "\\\\", 2); break;
        case '\n': mute_buffer_append(buffer, "\\n", 2); break;
        case '\r': mute_buffer_append(buffer, "\\r", 2); break;
        case '\t': mute_buffer_append(buffer, "\\t", 2); break;
        case '\b': mute_buffer_append(buffer, "\\b", 2); break;
        case '\f': mute_buffer_append(buffer, "\\f", 2); break;
        default:
            if (*cursor < 0x20)
                mute_buffer_format(buffer, "\\u%04x", *cursor);
            else
                mute_buffer_append(buffer, (const char *)cursor, 1);
        }
    }
    mute_buffer_append(buffer, "\"", 1);
}

void mute_buffer_json_double(mute_buffer *buffer, double value)
{
    if (isnan(value)) {
        mute_buffer_text(buffer, "NaN");
        return;
    }
    if (isinf(value)) {
        mute_buffer_text(buffer, value < 0 ? "-Infinity" : "Infinity");
        return;
    }
    char text[40];
    for (int precision = 1; precision <= 17; precision++) {
        snprintf(text, sizeof(text), "%.*g", precision, value);
        if (strtod(text, NULL) == value)
            break;
    }
    mute_buffer_text(buffer, text);
    if (!strpbrk(text, ".e"))
        mute_buffer_text(buffer, ".0");
}

/* ---- input ---- */

typedef struct {
    const char *text;
    size_t length, position;
    bool failed;
} reader;

static void skip_space(reader *r)
{
    while (r->position < r->length) {
        char c = r->text[r->position];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
            break;
        r->position++;
    }
}

static bool take(reader *r, const char *word)
{
    size_t size = strlen(word);
    if (r->length - r->position >= size && !memcmp(r->text + r->position, word, size)) {
        r->position += size;
        return true;
    }
    return false;
}

static mute_json *new_value(mute_json_type type)
{
    mute_json *value = mute_alloc(sizeof(*value));
    memset(value, 0, sizeof(*value));
    value->type = type;
    return value;
}

static int hex4(reader *r)
{
    if (r->length - r->position < 4)
        return -1;
    int value = 0;
    for (int index = 0; index < 4; index++) {
        char c = r->text[r->position + (size_t)index];
        int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0)
            return -1;
        value = value * 16 + digit;
    }
    r->position += 4;
    return value;
}

static char *parse_string(reader *r)
{
    mute_buffer out = {0};
    mute_buffer_append(&out, "", 0);
    r->position++;   /* the opening quote */
    for (;;) {
        if (r->position >= r->length)
            goto fail;
        unsigned char c = (unsigned char)r->text[r->position++];
        if (c == '"')
            return out.data;
        if (c < 0x20)
            goto fail;
        if (c != '\\') {
            mute_buffer_append(&out, (const char *)&c, 1);
            continue;
        }
        if (r->position >= r->length)
            goto fail;
        char escape = r->text[r->position++];
        const char *plain = NULL;
        switch (escape) {
        case '"': plain = "\""; break;
        case '\\': plain = "\\"; break;
        case '/': plain = "/"; break;
        case 'b': plain = "\b"; break;
        case 'f': plain = "\f"; break;
        case 'n': plain = "\n"; break;
        case 'r': plain = "\r"; break;
        case 't': plain = "\t"; break;
        case 'u': break;
        default: goto fail;
        }
        if (plain) {
            mute_buffer_append(&out, plain, 1);
            continue;
        }
        int unit = hex4(r);
        if (unit < 0)
            goto fail;
        mute_char c32 = (mute_char)unit;
        if (unit >= 0xD800 && unit <= 0xDBFF && r->length - r->position >= 6
                && r->text[r->position] == '\\' && r->text[r->position + 1] == 'u') {
            size_t saved = r->position;
            r->position += 2;
            int low = hex4(r);
            if (low >= 0xDC00 && low <= 0xDFFF)
                c32 = 0x10000 + (((mute_char)unit - 0xD800) << 10) + ((mute_char)low - 0xDC00);
            else
                r->position = saved;
        }
        if (c32 == 0 || (c32 >= 0xD800 && c32 <= 0xDFFF))
            c32 = 0xFFFD;
        char encoded[4];
        mute_buffer_append(&out, encoded, mute_utf8_encode(&c32, 1, encoded));
    }
fail:
    mute_buffer_free(&out);
    r->failed = true;
    return NULL;
}

static bool is_digit(reader *r) { return r->position < r->length && r->text[r->position] >= '0' && r->text[r->position] <= '9'; }

static mute_json *parse_number(reader *r)
{
    size_t start = r->position;
    bool integer = true, negative = false;
    if (r->position < r->length && r->text[r->position] == '-') {
        negative = true;
        r->position++;
    }
    if (!is_digit(r)) {
        r->failed = true;
        return NULL;
    }
    size_t digits = r->position;
    if (r->text[r->position] == '0')
        r->position++;
    else
        while (is_digit(r))
            r->position++;
    size_t digits_end = r->position;
    if (r->position + 1 < r->length && r->text[r->position] == '.'
            && r->text[r->position + 1] >= '0' && r->text[r->position + 1] <= '9') {
        integer = false;
        r->position++;
        while (is_digit(r))
            r->position++;
    }
    if (r->position < r->length && (r->text[r->position] == 'e' || r->text[r->position] == 'E')) {
        size_t mark = r->position + 1;
        if (mark < r->length && (r->text[mark] == '+' || r->text[mark] == '-'))
            mark++;
        if (mark < r->length && r->text[mark] >= '0' && r->text[mark] <= '9') {
            integer = false;
            r->position = mark;
            while (is_digit(r))
                r->position++;
        }
    }
    size_t size = r->position - start;
    char *copy = mute_alloc(size + 1);
    memcpy(copy, r->text + start, size);
    copy[size] = '\0';
    mute_json *value = new_value(MUTE_JSON_NUMBER);
    value->integer = integer;
    value->number = strtod(copy, NULL);
    free(copy);
    if (integer) {
        /* Limit to 64 bits; every bound this program applies is far inside. */
        uint64_t magnitude = 0;
        bool overflow = false;
        for (size_t index = digits; index < digits_end; index++) {
            unsigned digit = (unsigned)(r->text[index] - '0');
            if (magnitude > (UINT64_MAX - digit) / 10) {
                overflow = true;
                break;
            }
            magnitude = magnitude * 10 + digit;
        }
        if (overflow || magnitude > (uint64_t)INT64_MAX)
            value->whole = negative ? INT64_MIN : INT64_MAX;
        else
            value->whole = negative ? -(int64_t)magnitude : (int64_t)magnitude;
    }
    return value;
}

static mute_json *parse_value(reader *r, int depth);

static void push(mute_json *container, char *key, mute_json *item)
{
    if ((container->count & (container->count + 1)) == 0) {   /* grow at 0, 1, 3, 7, ... */
        size_t capacity = (container->count + 1) * 2;
        container->items = mute_realloc(container->items, capacity * sizeof(mute_json *));
        if (container->type == MUTE_JSON_OBJECT)
            container->keys = mute_realloc(container->keys, capacity * sizeof(char *));
    }
    if (container->type == MUTE_JSON_OBJECT)
        container->keys[container->count] = key;
    container->items[container->count++] = item;
}

static mute_json *parse_container(reader *r, int depth, bool object)
{
    mute_json *container = new_value(object ? MUTE_JSON_OBJECT : MUTE_JSON_ARRAY);
    char closing = object ? '}' : ']';
    r->position++;
    skip_space(r);
    if (r->position < r->length && r->text[r->position] == closing) {
        r->position++;
        return container;
    }
    for (;;) {
        char *key = NULL;
        skip_space(r);
        if (object) {
            if (r->position >= r->length || r->text[r->position] != '"')
                break;
            key = parse_string(r);
            if (!key)
                break;
            skip_space(r);
            if (r->position >= r->length || r->text[r->position] != ':') {
                free(key);
                break;
            }
            r->position++;
        }
        mute_json *item = parse_value(r, depth + 1);
        if (!item) {
            free(key);
            break;
        }
        push(container, key, item);
        skip_space(r);
        if (r->position < r->length && r->text[r->position] == ',') {
            r->position++;
            continue;
        }
        if (r->position < r->length && r->text[r->position] == closing) {
            r->position++;
            return container;
        }
        break;
    }
    r->failed = true;
    mute_json_free(container);
    return NULL;
}

static mute_json *parse_value(reader *r, int depth)
{
    skip_space(r);
    if (depth > MAX_DEPTH || r->position >= r->length) {
        r->failed = true;
        return NULL;
    }
    char c = r->text[r->position];
    if (c == '{' || c == '[')
        return parse_container(r, depth, c == '{');
    if (c == '"') {
        char *string = parse_string(r);
        if (!string)
            return NULL;
        mute_json *value = new_value(MUTE_JSON_STRING);
        value->string = string;
        return value;
    }
    mute_json *value = NULL;
    if (take(r, "true")) {
        value = new_value(MUTE_JSON_BOOL);
        value->boolean = true;
    } else if (take(r, "false")) {
        value = new_value(MUTE_JSON_BOOL);
    } else if (take(r, "null")) {
        value = new_value(MUTE_JSON_NULL);
    } else if (take(r, "NaN")) {
        value = new_value(MUTE_JSON_NUMBER);
        value->number = NAN;
    } else if (take(r, "Infinity")) {
        value = new_value(MUTE_JSON_NUMBER);
        value->number = INFINITY;
    } else if (take(r, "-Infinity")) {
        value = new_value(MUTE_JSON_NUMBER);
        value->number = -INFINITY;
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        value = parse_number(r);
    } else {
        r->failed = true;
    }
    return value;
}

mute_json *mute_json_parse(const char *text, size_t length)
{
    if (!mute_utf8_valid(text, length) || memchr(text, '\0', length))
        return NULL;
    reader r = {.text = text, .length = length};
    mute_json *value = parse_value(&r, 0);
    skip_space(&r);
    if (value && (r.failed || r.position != r.length)) {
        mute_json_free(value);
        value = NULL;
    }
    return value;
}

void mute_json_free(mute_json *value)
{
    if (!value)
        return;
    for (size_t index = 0; index < value->count; index++) {
        mute_json_free(value->items[index]);
        if (value->keys)
            free(value->keys[index]);
    }
    free(value->items);
    free(value->keys);
    free(value->string);
    free(value);
}

const mute_json *mute_json_get(const mute_json *object, const char *key)
{
    if (!object || object->type != MUTE_JSON_OBJECT)
        return NULL;
    for (size_t index = object->count; index-- > 0;)
        if (!strcmp(object->keys[index], key))
            return object->items[index];
    return NULL;
}
