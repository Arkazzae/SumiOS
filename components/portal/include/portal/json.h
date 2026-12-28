/* JSON for the portal: a writer into a buffer of the caller, and readers for the tiny messages a
 * browser sends. The readers use the stream reader of components/update. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PORTAL_JSON_DEPTH = 8,
    PORTAL_CODE_MAX = 15, /* Bytes of a code as portal_read_code gives it. */
};

/* Writes values one after another, with commas, quotes and escapes where they belong. Anything that
 * does not fit, or is out of place, such as a value in an object without its key, fails the whole
 * document; the bytes never go past the buffer. */
typedef struct {
    uint8_t *out;
    size_t size, at;
    bool failed;
    bool key;      /* A key is written and waits for its value. */
    bool done;     /* The document has its value. */
    uint8_t depth; /* Of objects and arrays that are open. */
    uint8_t arrays; /* Bit d: level d is an array. */
    uint8_t some;   /* Bit d: level d has something in it already. */
} portal_json_t;

void portal_json_start(portal_json_t *w, void *out, size_t size);
void portal_json_object(portal_json_t *w);
void portal_json_array(portal_json_t *w);
void portal_json_close(portal_json_t *w);
void portal_json_key(portal_json_t *w, const char *key);

/* Any bytes. Bytes that are not UTF-8 become U+FFFD, control characters are escaped. */
void portal_json_string(portal_json_t *w, const char *text);
void portal_json_bytes(portal_json_t *w, const void *text, size_t size);
void portal_json_int(portal_json_t *w, int64_t value);
void portal_json_bool(portal_json_t *w, bool value);
void portal_json_null(portal_json_t *w);

/* The length of the document, with a zero after it when there is room, or 0 when it failed or is
 * not whole. */
size_t portal_json_end(portal_json_t *w);

/* {"error":"<word>"}, as portal_json_end returns it. */
size_t portal_json_error(void *out, size_t size, const char *word);

/* The string under "code" in an object such as {"code":"123456"}, at most PORTAL_CODE_MAX bytes,
 * with a zero. Other keys are ignored. False for anything else, a code that is not a string or is
 * longer, or two codes. The reader refuses any string over 255 bytes and any key over 31, so such a
 * body is refused whole. */
bool portal_read_code(const void *body, size_t size, char code[PORTAL_CODE_MAX + 1],
                      size_t *length);

/* Whether `body` is one JSON object, whatever it holds, within the limits of the reader above. A
 * pairing body that is an object without a code of the right form is a wrong code; one that is not
 * JSON at all is a bad request. */
bool portal_json_is_object(const void *body, size_t size);

/* A value that portal_read_form looks for at the top of an object. */
typedef struct {
    const char *name;
    char *text;    /* Room for a string and a zero, or NULL for one that is true or false. */
    uint16_t room; /* Bytes of text, with the zero. */
    uint16_t size; /* Bytes of the string. From `room` on it did not fit, and text is empty. */
    bool given, yes;
} portal_field_t;

/* The values of `fields` in the object `body`. What is missing is not `given`, and other keys are
 * ignored. A string has no zero in it, which the reader refuses like one over 255 bytes. False for
 * what is no object, a value of another kind and one that comes twice: then every text is empty.
 * Nothing of the strings stays behind but in `fields`. */
bool portal_read_form(const void *body, size_t size, portal_field_t *fields, int count);

/* A key event from the web: {"key":<code>,"held":<bits>,"kind":"press"}, or "repeat" or
 * "release". `code` and `held` are those of os_key_t in sumios/key.h, `kind` its os_key_kind_t. */
bool portal_read_key(const void *message, size_t size, uint16_t *code, uint8_t *held,
                     uint8_t *kind);
