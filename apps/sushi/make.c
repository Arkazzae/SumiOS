/* Data out of nothing: random values, the time and a text without a meaning. */
#include "ops.h"

#include <string.h>

const make_info_t make_info[MAKES] = {
    [UUID] = {"id", {0}, 0, true},
    [PASSWORD] = {"**", {12, 16, 20, 24, 32, 48, 64, 0}, 2, true},
    [PIN] = {"#", {4, 6, 8, 12, 0}, 0, true},
    [KEY_HEX] = {"0x", {16, 24, 32, 64, 0}, 2, true},
    [KEY_BASE64] = {"64", {16, 24, 32, 64, 0}, 2, true},
    [NUMBER] = {"?", {2, 6, 10, 20, 100, 0}, 1, true},
    [LOREM] = {"Lo", {1, 2, 3, 4, 5, 0}, 0, false},
    [NOW] = {"1s", {0}, 0, false},
};

/* The usual text of printers, then the passages of Cicero that it was cut from. */
static const char *const paragraphs[] = {
    "Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore "
    "et dolore magna aliqua. Ut enim ad minim veniam, quis nostrud exercitation ullamco laboris nisi ut "
    "aliquip ex ea commodo consequat. Duis aute irure dolor in reprehenderit in voluptate velit esse "
    "cillum dolore eu fugiat nulla pariatur. Excepteur sint occaecat cupidatat non proident, sunt in "
    "culpa qui officia deserunt mollit anim id est laborum.",
    "Sed ut perspiciatis unde omnis iste natus error sit voluptatem accusantium doloremque laudantium, "
    "totam rem aperiam, eaque ipsa quae ab illo inventore veritatis et quasi architecto beatae vitae "
    "dicta sunt explicabo.",
    "Nemo enim ipsam voluptatem quia voluptas sit aspernatur aut odit aut fugit, sed quia consequuntur "
    "magni dolores eos qui ratione voluptatem sequi nesciunt.",
    "Neque porro quisquam est, qui dolorem ipsum quia dolor sit amet, consectetur, adipisci velit, sed "
    "quia non numquam eius modi tempora incidunt ut labore et dolore magnam aliquam quaerat voluptatem.",
    "Temporibus autem quibusdam et aut officiis debitis aut rerum necessitatibus saepe eveniet ut et "
    "voluptates repudiandae sint et molestiae non recusandae.",
};

/* Through a volatile pointer, so that the compiler does not leave out writes nobody reads. */
static void wipe(void *data, size_t n)
{
    volatile uint8_t *p = data;
    while (n--)
        *p++ = 0;
}

typedef struct {
    bool (*random)(uint8_t *, size_t);
    bool failed;
    uint8_t left, bytes[64];
} source_t;

/* A number below `most`, which is at most 256, each as likely. */
static unsigned below(source_t *s, unsigned most)
{
    unsigned fair = 256 - 256 % most;
    /* A good source needs two tries at most on average. One that never gives a fair byte is broken. */
    for (int tries = 0; tries < 1000 && !s->failed; tries++) {
        if (!s->left) {
            s->failed = !s->random(s->bytes, sizeof s->bytes);
            s->left = sizeof s->bytes;
            continue;
        }
        unsigned v = s->bytes[--s->left];
        s->bytes[s->left] = 0;
        if (v < fair)
            return v % most;
    }
    s->failed = true;
    return 0;
}

/* Every password that has all four classes is as likely as every other: one that lacks a class is
 * thrown away whole. To put the missing ones in and shuffle would favour some. */
static void password(source_t *s, char *out, int size)
{
    static const char letters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ" "abcdefghijkmnopqrstuvwxyz" "23456789"
                                  "!#%+-.:=?@_";
    for (int tries = 0; tries < 200 && !s->failed; tries++) { /* Of 12 characters, 2 of 3 are good. */
        unsigned classes = 0;
        for (int i = 0; i < size; i++) {
            unsigned v = below(s, sizeof letters - 1);
            out[i] = letters[v];
            classes |= v < 24 ? 1 : v < 49 ? 2 : v < 57 ? 4 : 8;
        }
        if (classes == 15)
            return;
    }
    s->failed = true;
}

static bool known(int make, int size)
{
    const uint8_t *sizes = make_info[make].sizes;
    if (!sizes[0])
        return true;
    for (int i = 0; i < 8 && sizes[i]; i++)
        if (sizes[i] == size)
            return true;
    return false;
}

static int put_decimal(char *out, uint64_t v)
{
    char t[20];
    int n = 0, length = 0;
    do {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        out[length++] = t[--n];
    return length;
}

static int encode(int op, const uint8_t *in, int n, char *out, size_t cap)
{
    step_t step = {.op = (uint8_t)op};
    int bad;
    return op_run(&step, in, (size_t)n, (uint8_t *)out, cap, &bad);
}

static int draw(source_t *s, int make, int size, char *text, size_t cap)
{
    uint8_t bytes[64];
    int n = 0;
    if (make == PASSWORD) {
        password(s, text, size);
        return size;
    }
    if (make == NUMBER)
        return put_decimal(text, below(s, (unsigned)size) + 1);
    if (make == PIN) {
        for (; n < size; n++)
            text[n] = (char)('0' + below(s, 10));
        return n;
    }
    size = make == UUID ? 16 : size;
    if (!s->random(bytes, (size_t)size)) {
        s->failed = true;
    } else if (make == UUID) {
        bytes[6] = (uint8_t)((bytes[6] & 0x0f) | 0x40); /* Version 4, and the variant of RFC 9562. */
        bytes[8] = (uint8_t)((bytes[8] & 0x3f) | 0x80);
        for (int i = 0; i < 16; i++) {
            if (i == 4 || i == 6 || i == 8 || i == 10)
                text[n++] = '-';
            n += encode(TO_HEX, bytes + i, 1, text + n, 2);
        }
    } else {
        n = encode(make == KEY_HEX ? TO_HEX : TO_BASE64, bytes, size, text, cap);
    }
    wipe(bytes, sizeof bytes);
    return n;
}

int make_run(int make, int size, bool (*random)(uint8_t *, size_t), int64_t utc, char *out, size_t cap)
{
    char text[129];
    int n = 0;
    if (make < 0 || make >= MAKES || !known(make, size))
        return OP_REFUSED;
    if (make == LOREM) {
        size_t made = 0;
        for (int i = 0; i < size; i++) {
            size_t length = strlen(paragraphs[i]), gap = i ? 2 : 0;
            if (length + gap > cap - made)
                return OP_TOO_LONG;
            memcpy(out + made, "\n\n", gap);
            memcpy(out + made + gap, paragraphs[i], length);
            made += gap + length;
        }
        if (made < cap)
            out[made] = '\0';
        return (int)made;
    }
    if (make == NOW) {
        if (utc <= 0)
            return OP_REFUSED;
        n = put_decimal(text, (uint64_t)utc);
    } else {
        source_t s = {.random = random};
        n = draw(&s, make, size, text, sizeof text);
        if (s.failed)
            n = OP_REFUSED;
        wipe(&s, sizeof s);
    }
    if (n >= 0 && (size_t)n > cap)
        n = OP_TOO_LONG;
    if (n >= 0) {
        memcpy(out, text, (size_t)n);
        if ((size_t)n < cap)
            out[n] = '\0';
    }
    wipe(text, sizeof text);
    return n;
}
