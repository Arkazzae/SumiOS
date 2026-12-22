/* A large app for the emulator, never published. It fills its block and its
 * state with a pattern, reads both back for every picture and shows the
 * checksum as 32 bars, white for a one. Memory that was not zero, a word that
 * changed and a key that came too early all change the picture. */
#include "sumios.h"
#include "../pattern.h"

typedef struct {
    uint32_t before, keys, words[LARGE_STATE];
} large_t;

static void open(void *app, int64_t now)
{
    large_t *a = app;
    size_t size;
    uint32_t *block = os_memory(&size);
    (void)now;
    if (!block || size < 4 * LARGE_BLOCK) {
        a->before = 1;
        return;
    }
    for (uint32_t i = 0; i < LARGE_BLOCK; ++i) {
        a->before |= block[i];
        block[i] = large_word(i);
    }
    for (uint32_t i = 0; i < LARGE_STATE; ++i) {
        a->before |= a->words[i];
        a->words[i] = large_word(LARGE_BLOCK + i);
    }
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    large_t *a = app;
    (void)now;
    if (key->code == OS_KEY_ESC)
        return false;
    ++a->keys; /* Repeats and releases too. */
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    const large_t *a = app;
    const uint32_t *block = os_memory(NULL);
    uint32_t sum = large_add(2166136261u, a->keys);
    (void)now;
    for (uint32_t i = 0; block && i < LARGE_BLOCK; ++i)
        sum = large_add(sum, block[i]);
    for (uint32_t i = 0; i < LARGE_STATE; ++i)
        sum = large_add(sum, a->words[i]);
    sum = large_add(sum, a->before);
    gfx_clear(s, 0);
    for (int i = 0; i < 32; ++i)
        gfx_rect(s, LARGE_LEFT + i * LARGE_BAR, 40, LARGE_BAR, 56,
                 (gfx_ink_t){sum >> i & 1 ? 0xFFFF : gfx_rgb(40, 40, 60), 255});
    return OS_NEVER;
}

const os_app_t app_large = {SUMIOS_API, OS_LARGE(sizeof(large_t), 4 * LARGE_BLOCK),
                            open, close, key, draw};
