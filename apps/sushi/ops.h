/* What Sushi does with data. Nothing here draws, keeps state or knows a language. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { DATA_MAX = 8192, STEPS_MAX = 7, KEY_MAX = 32 };

/* The filling of a piece. */
typedef enum { CODE, SQUEEZE, HASH, CIPHER, WORDS, NUMBERS, KINDS } kind_t;

/* In the order of the belt. */
typedef enum {
    FROM_BASE64, TO_BASE64, FROM_BASE32, TO_BASE32, FROM_HEX, TO_HEX, FROM_URL, TO_URL, FROM_HTML,
    TO_HTML, FROM_BINARY, TO_BINARY, FROM_MORSE, TO_MORSE, FROM_ESCAPES,
    GUNZIP,
    CRC32, MD5, SHA1, SHA256, SHA512, HMAC_SHA256,
    CAESAR, XOR, FROM_VIGENERE, TO_VIGENERE, ATBASH,
    JSON, JSON_SMALL, JWT, REVERSE, UPPER, LOWER, SORT, UNIQUE, COUNT, LINKS,
    DATE, SECONDS, BASES, SUM, SUBNET, CHMOD, LUHN,
    OPS
} op_t;

typedef enum { NO_PARAMETER, SHIFT, KEY } parameter_t;

typedef struct {
    const char *word;  /* In a written recipe, such as from-base64. */
    const char *alias; /* More words the search finds, in small ASCII letters, with spaces. */
    const char *glyph; /* On the piece, at most 2 characters. */
    uint8_t kind, parameter;
    bool back; /* Makes the coded form. */
} op_info_t;
extern const op_info_t op_info[OPS];

typedef struct {
    uint8_t op;
    bool off;
    int8_t shift;          /* SHIFT: 1 to 25. */
    char key[KEY_MAX + 1]; /* KEY: UTF-8, not empty. */
} step_t;

/* op_run gives the length of the result, or one of these. */
enum {
    OP_REFUSED = -1, /* The data is of another kind. `bad` is the byte that shows it, or -1. */
    OP_TOO_LONG = -2, /* The result does not fit in `cap`. */
};
/* `in` and `out` do not overlap, and `n` is at most DATA_MAX. An empty input is refused, except by the
 * hashes. The result can be empty: gzip data of nothing. When the data ended too early, `bad` is -1. */
int op_run(const step_t *step, const uint8_t *in, size_t n, uint8_t *out, size_t cap, int *bad);

/* The step that most likely makes the data readable. `work` has DATA_MAX bytes. */
bool op_guess(const uint8_t *in, size_t n, step_t *out, uint8_t *work);

/* UTF-8 without control characters other than line ends and tabs. False for nothing at all. */
bool op_text(const uint8_t *in, size_t n);

/* A recipe as one line: "from-base64 gunzip -upper caesar=13 xor=a%20b". A minus is a step that is
 * off. Returns the length without the zero, 0 when it does not fit or could not be read back. */
size_t recipe_write(const step_t *steps, int count, char *out, size_t cap);
/* The number of steps, at most STEPS_MAX, or -1 for a line with a mistake. `out` has room for all. */
int recipe_read(const char *line, size_t n, step_t *out);

/* Hashes of a file, piece by piece: CRC32, MD5, SHA1, SHA256 and SHA512. */
typedef struct {
    uint8_t op, fill;
    uint64_t bytes;
    union { uint32_t w[8]; uint64_t d[8]; } h;
    uint8_t block[128];
} sum_t;
bool sum_start(sum_t *s, int op);
void sum_add(sum_t *s, const uint8_t *data, size_t n);
/* Small hex digits and a zero. Returns their number. */
int sum_end(sum_t *s, char out[129]);

/* Data out of nothing. */
typedef enum { UUID, PASSWORD, PIN, KEY_HEX, KEY_BASE64, NUMBER, LOREM, NOW, MAKES } make_t;
typedef struct {
    const char *glyph;
    uint8_t sizes[8]; /* What Left and Right choose from, ends with 0. Empty: no choice. */
    uint8_t usual;    /* Index in sizes. */
    bool random;
} make_info_t;
extern const make_info_t make_info[MAKES];
/* `random` fills up to 64 bytes a call or says false. `utc` is for NOW, 0 when the time is not known.
 * Returns the length, -1 when there is no randomness or no time, or OP_TOO_LONG. A zero follows when
 * `cap` has room for it. */
int make_run(int make, int size, bool (*random)(uint8_t *, size_t), int64_t utc, char *out, size_t cap);
