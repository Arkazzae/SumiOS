/* A large app for the emulator, never published. It fills its block and its
 * state with a pattern, reads both back for every picture and shows the
 * checksum as 32 bars, white for a one. Memory that was not zero, a word that
 * changed and a key that came too early all change the picture.
 *
 * It has a second table, which is not large and does the same with its state
 * alone. B goes on as the other one, D does so at the end of the next
 * picture. F puts a part of the pattern into flash and counts as FLASH_KEYS
 * keys if all of it can be read there. */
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
    if (key->code == 'b' && become())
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
