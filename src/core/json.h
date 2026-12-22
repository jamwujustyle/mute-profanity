/* A small JSON reader and writer for the settings and counter files.

   The reader accepts what Python's json module accepts, so files written by
   earlier versions load the same way: duplicate keys (the last one wins),
   NaN and Infinity, and numbers of any size. Two deliberate differences: an
   escaped NUL or a lone surrogate in a string becomes U+FFFD, and nesting
   deeper than 64 levels is an error. */
#ifndef MUTE_JSON_H
#define MUTE_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    MUTE_JSON_NULL, MUTE_JSON_BOOL, MUTE_JSON_NUMBER, MUTE_JSON_STRING, MUTE_JSON_ARRAY, MUTE_JSON_OBJECT
} mute_json_type;

typedef struct mute_json mute_json;
struct mute_json {
    mute_json_type type;
    bool boolean;
    /* A number written without a fraction or an exponent. `whole` holds it,
       limited to the 64-bit range; `number` is the nearest double. */
    bool integer;
    int64_t whole;
    double number;
    char *string;          /* UTF-8 */
    size_t count;          /* elements of an array or members of an object */
    mute_json **items;     /* array elements, or object values */
    char **keys;           /* object keys */
};

/* NULL unless `text` is valid UTF-8 holding exactly one JSON value. */
mute_json *mute_json_parse(const char *text, size_t length);
void mute_json_free(mute_json *value);
/* The member of an object, or NULL. */
const mute_json *mute_json_get(const mute_json *object, const char *key);

/* A growing byte string for building output. */
typedef struct {
    char *data;
    size_t length, capacity;
} mute_buffer;

void mute_buffer_free(mute_buffer *buffer);
void mute_buffer_append(mute_buffer *buffer, const char *bytes, size_t length);
void mute_buffer_text(mute_buffer *buffer, const char *text);
void mute_buffer_format(mute_buffer *buffer, const char *format, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
/* A quoted JSON string; characters above ASCII are written as they are. */
void mute_buffer_json_string(mute_buffer *buffer, const char *text);
/* A double the way Python writes it: the shortest text that reads back equal. */
void mute_buffer_json_double(mute_buffer *buffer, double value);

#endif
