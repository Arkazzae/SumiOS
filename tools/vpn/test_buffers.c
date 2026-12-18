/* Host substitutes for task storage and the ESP heap. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define ML_JSON_BUFFER_SIZE 65536u
#define MALLOC_CAP_8BIT 1
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#define noise_send(...) ((void)0)
#define ml_psram_malloc malloc

typedef struct {
    uint8_t *h2, *msg;
    size_t h2_cap, h2_len, msg_cap, msg_len;
} buffers_t;
typedef struct { struct { buffers_t lp; } coord_st; } microlink_t;
typedef int ml_noise_state_t;
static bool fail;

static void *heap_caps_realloc(void *ptr, size_t size, int caps)
{
    assert(caps == MALLOC_CAP_8BIT);
    return fail ? NULL : realloc(ptr, size);
}

#include "stream.h"

/* Send a length-prefixed JSON body across H2 DATA frames, each of which can
 * cross several reads. Optionally append another message and a partial header. */
static void run(size_t size, size_t frame, size_t chunk, bool trailing)
{
    microlink_t ml = {0};
    buffers_t *lp = &ml.coord_st.lp;
    size_t total = size + 4 + (trailing ? 6 : 0);
    uint8_t *body = calloc(1, total);
    uint8_t *wire = calloc(1, total + 9 * ((total + frame - 1) / frame) + 3);
    assert(body && wire);
    body[0] = size & 255;
    body[1] = size >> 8;
    body[4] = '{';
    memset(body + 5, ' ', size - 2);
    body[size + 3] = '}';
    if (trailing)
        memcpy(body + size + 4, "\x02\0\0\0{}", 6);
    size_t pos = 0;
    for (size_t i = 0; i < total;) {
        size_t n = total - i > frame ? frame : total - i;
        wire[pos + 1] = n >> 8;
        wire[pos + 2] = n & 255;
        wire[pos + 8] = 5;
        memcpy(wire + pos + 9, body + i, n);
        pos += 9 + n;
        i += n;
    }
    if (trailing)
        pos += 3;
    for (size_t i = 0; i < pos;) {
        size_t n = pos - i > chunk ? chunk : pos - i;
        assert(lp_reserve(&lp->h2, &lp->h2_cap, lp->h2_len + n, SIZE_MAX));
        memcpy(lp->h2 + lp->h2_len, wire + i, n);
        lp->h2_len += n;
        lp_h2_result_t result = {0};
        assert(!lp_consume_h2(&ml, NULL, &result));
        assert(lp->msg_cap <= ((total + 1 + 4095) & ~(size_t)4095));
        i += n;
    }
    lp_trim(&lp->h2, &lp->h2_cap, lp->h2_len);
    lp_trim(&lp->msg, &lp->msg_cap, lp->msg_len);
    assert(lp->msg_len == total && lp->msg_cap == total && !memcmp(lp->msg, body, total));
    assert(lp->h2_len == (trailing ? 3 : 0) && lp->h2_cap == lp->h2_len);
    if (trailing)
        assert(!memcmp(lp->h2, wire + pos - 3, 3));
    else
        assert(!lp->h2);
    lp->msg_len -= size + 4;
    memmove(lp->msg, lp->msg + size + 4, lp->msg_len);
    lp_trim(&lp->msg, &lp->msg_cap, lp->msg_len);
    if (trailing)
        assert(lp->msg_cap == 6 && !memcmp(lp->msg, body + size + 4, 6));
    else
        assert(!lp->msg && !lp->msg_cap);
    lp_reset(&ml);
    free(body);
    free(wire);
}

int main(void)
{
    for (int trailing = 0; trailing <= 1; ++trailing) {
        run(28000, 4080, 4000, trailing);
        run(18304, 16384, 4096, trailing);
        run(34000, 16384, 4096, trailing);
        run(65524, 16384, 4096, trailing);
        run(16384, 1024, 73, trailing);
        run(128, 2, 7, trailing);
    }
    uint8_t *p = NULL;
    size_t cap = 0;
    assert(!lp_reserve(&p, &cap, SIZE_MAX, SIZE_MAX));
    assert(!lp_reserve(&p, &cap, 65537, 65536));
    assert(lp_reserve(&p, &cap, 0, SIZE_MAX) && p && cap > 0);
    assert(lp_reserve(&p, &cap, 4096, SIZE_MAX));
    memset(p, 12, 4096);
    fail = true;
    assert(!lp_reserve(&p, &cap, 8192, SIZE_MAX) && cap == 4096 && p[4000] == 12);
    lp_trim(&p, &cap, 16);
    assert(cap == 4096 && p[0] == 12);
    lp_trim(&p, &cap, 0);
    assert(!p && !cap);
    return 0;
}
