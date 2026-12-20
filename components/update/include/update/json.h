/* JSON over a stream of bytes, with fixed limits and no allocation.
 *
 * Bytes go in as they arrive, in pieces of any size. Every value comes out once through a function,
 * with its place: the key or the index at each level above it. Strings arrive decoded, escapes and
 * all, and end with a zero. Anything that is not JSON or passes a limit stops the reader for good.
 * It knows nothing of what the document means. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    JSON_DEPTH = 8,      /* Objects and arrays inside each other. */
    JSON_KEY_MAX = 31,   /* Bytes of a key, decoded. */
    JSON_TEXT_MAX = 255, /* Bytes of a string or a number, decoded. */
};

typedef enum {
    JSON_STRING,
    JSON_NUMBER, /* As written, checked against the grammar. */
    JSON_TRUE,
    JSON_FALSE,
    JSON_NULL,
    JSON_OBJECT, /* Begins. What it holds comes at the next level, then JSON_CLOSE at this one. */
    JSON_ARRAY,
    JSON_CLOSE,
} json_kind_t;

typedef struct json json_t;

/* `text` is set for strings and numbers, NULL for the others. False stops the reader. */
typedef bool json_event_t(void *context, const json_t *j, json_kind_t kind, const char *text,
                          size_t size);

struct json {
    json_event_t *event;
    void *context;
    /* While `event` runs: the level of the value, 0 for the document itself, and its place in what
     * holds it. key[d] is valid where level d - 1 is an object, index[d] where it is an array. */
    uint8_t depth;
    char key[JSON_DEPTH + 1][JSON_KEY_MAX + 1];
    uint16_t index[JSON_DEPTH + 1];

    uint8_t state, part;
    uint16_t arrays; /* Bit d: level d is an array. */
    bool first;      /* Nothing in the object or array yet. */
    bool is_key;
    /* API readers may clip long strings and ignore oversized keys. Signed
     * catalogs and settings retain the strict defaults from json_start. */
    bool clip_strings;
    uint16_t size;
    uint32_t code, high; /* Of a \u escape, and a first half waiting for its second. */
    const char *rest;    /* Of true, false or null. */
    char text[JSON_TEXT_MAX + 1];
    /* Optional external value buffer, set after json_start. Keys retain their usual limit. */
    char *value;
    uint16_t capacity; /* Including the terminator. */
};

void json_start(json_t *j, json_event_t *event, void *context);

/* False once the reader has stopped, now or before. */
bool json_feed(json_t *j, const void *bytes, size_t size);

/* After the last piece: true when it was one whole document. */
bool json_end(json_t *j);

/* The key of the value at the level of the event. */
static inline const char *json_key(const json_t *j)
{
    return j->key[j->depth];
}

/* A number that is a whole number from 0 to `max`, written without sign, fraction or exponent. */
bool json_whole(const char *text, uint32_t max, uint32_t *out);
