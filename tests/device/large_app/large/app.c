/* A large app for the emulator, never published. It fills its block and its
 * state with a pattern, reads both back for every picture and shows the
 * checksum as 32 bars, white for a one. Memory that was not zero, a word that
 * changed and a key that came too early all change the picture.
 *
 * It has a second table, which is not large and does the same with its state
 * alone. B goes on as the other one, D does so at the end of the next
 * picture. F puts a part of the pattern into flash and counts as FLASH_KEYS
 * keys if all of it can be read there. K is B with something to keep: a file
 * on the card and bytes that say where it is. The next table counts them as
 * KEPT_KEYS keys if it finds both whole. Without a card that can be written
 * only the bytes go over. */
#include <string.h>

#include "sumios.h"
#include "../pattern.h"

typedef struct {
    uint32_t before, keys, asks;
    uint32_t words[]; /* LARGE_STATE or SMALL_STATE. */
} state_t;
_Static_assert(sizeof(state_t) == 4 * LARGE_HEAD, "the head of both states");

const os_app_t app_large;
static const os_app_t small;

/* How many words the block has: none in the small table. */
static uint32_t in_block(void)
{
    size_t size;
    os_memory(&size);
    return size < 4 * LARGE_BLOCK ? 0 : LARGE_BLOCK;
}

static uint32_t in_state(void)
{
    return in_block() ? LARGE_STATE : SMALL_STATE;
}

typedef struct {
    os_file_t *file;
    uint32_t words[KEPT_WORDS];
} kept_t;

static bool keep(void)
{
    kept_t k = {os_open("", OS_TEMP), {0}};
    for (uint32_t i = 0; i < KEPT_WORDS; ++i)
        k.words[i] = large_word(i);
    if (k.file && !os_write(k.file, k.words, sizeof k.words)) {
        os_close(k.file);
        k.file = NULL;
    }
    return os_become_with(in_block() ? &small : &app_large, &k, sizeof k);
}

static bool finds(void)
{
    kept_t k;
    uint32_t words[KEPT_WORDS];
    if (os_kept(&k, sizeof k) != sizeof k || os_kept(&k, sizeof k))
        return false;
    for (uint32_t i = 0; i < KEPT_WORDS; ++i)
        if (k.words[i] != large_word(i))
            return false;
    return !k.file || (os_seek(k.file, 0) && os_read(k.file, words, sizeof words) == sizeof words &&
                       !memcmp(words, k.words, sizeof words) && os_close(k.file));
}

static void open(void *app, int64_t now)
{
    state_t *a = app;
    uint32_t *block = os_memory(NULL), from = in_block();
    (void)now;
    for (uint32_t i = 0; i < from; ++i) {
        a->before |= block[i];
        block[i] = large_word(i);
    }
    for (uint32_t i = 0; i < in_state(); ++i) {
        a->before |= a->words[i];
        a->words[i] = large_word(from + i);
    }
    if (finds())
        a->keys = KEPT_KEYS;
}

static void close(void *app)
{
    (void)app;
}

static bool become(void)
{
    return os_become(in_block() ? &small : &app_large);
}

/* More than a page with a block. The end lies within a step. */
static bool flash(const void *words, size_t size)
{
    const uint8_t *from = words, *piece = NULL;
    size_t longest;
    if (os_flash_room(&longest) < size || longest < size || !os_flash_start(size))
        return false;
    for (size_t at = 0; at < size; at += OS_FLASH_STEP) {
        const void *now = os_flash_add(from + at, size - at < OS_FLASH_STEP ? size - at : OS_FLASH_STEP);
        if (!now || (at && now != piece) || memcmp((const uint8_t *)now + at, from + at, 4))
            return false;
        piece = now;
    }
    for (unsigned i = 0; i < 16; ++i)
        if (piece[size + i])
            return false;
    return !memcmp(piece, from, size);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    state_t *a = app;
    const uint32_t *block = os_memory(NULL);
    (void)now;
    if (key->code == OS_KEY_ESC)
        return false;
    if ((key->code == 'b' && become()) || (key->code == 'k' && keep()))
        return true;
    if (key->code == 'd')
        a->asks = 1;
    else if (key->code == 'f' && flash(block ? block : a->words, block ? 18 * 4096 + 100 : 8 * 4096 + 100))
        a->keys += FLASH_KEYS;
    else
        ++a->keys; /* Repeats and releases too. */
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    state_t *a = app;
    const uint32_t *block = os_memory(NULL);
    uint32_t sum = large_add(2166136261u, a->keys);
    (void)now;
    for (uint32_t i = 0; i < in_block(); ++i)
        sum = large_add(sum, block[i]);
    for (uint32_t i = 0; i < in_state(); ++i)
        sum = large_add(sum, a->words[i]);
    sum = large_add(large_add(sum, a->before), os_became());
    gfx_clear(s, 0);
    for (int i = 0; i < 32; ++i)
        gfx_rect(s, LARGE_LEFT + i * LARGE_BAR, 40, LARGE_BAR, 56,
                 (gfx_ink_t){sum >> i & 1 ? 0xFFFF : gfx_rgb(40, 40, 60), 255});
    if (a->asks && !become())
        ++a->keys; /* Seen in the next picture. */
    a->asks = 0;
    return OS_NEVER;
}

const os_app_t app_large = {SUMIOS_API, OS_LARGE(4 * (LARGE_HEAD + LARGE_STATE), 4 * LARGE_BLOCK),
                            open, close, key, draw};
static const os_app_t small = {SUMIOS_API, 4 * (LARGE_HEAD + SMALL_STATE), open, close, key, draw};
