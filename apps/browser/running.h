/* The table that runs the scripts of a page, see scripts.h. It has one large block of memory for
 * the machine of js_run.h and no network. The sources go to flash, as they would not fit beside
 * what the scripts make. The page as they left it goes behind everything else in the file of the
 * page. */
#pragma once
#include "js.h"
#include "js_run.h"
#include <math.h>

enum {
    RUN_PIECE = 2048,
    RUN_OUT = 512,
    RUN_TIME = 30000000, /* Microseconds. Then the page is good as it is. */
    RUN_WAITS = 3000,    /* Milliseconds that timers can wait. Nobody waits for real. */
    RUN_STEPS = 1000,    /* Of the machine in the first draw. */
    KEEP_LEAST = 1024,   /* A shorter script stays in the block, as a piece of flash takes 4 KB. */
};
enum { FETCHING, BEGINNING, READING, RUNNING, WRITING, LEAVING };

typedef struct {
    kept_t kept;
    js_vm_t *vm;
    struct {
        const char *text; /* NULL: it did not come. */
        uint32_t size, name;
        uint16_t status; /* Of data, see sheet_t. */
    } code[SCRIPTS];
    int64_t began, before;  /* When the page began, and the last draw. */
    uint32_t at, left;      /* In the file, of the script or the page that is read. */
    const char *next, *end; /* In `piece`. */
    uint32_t steps, waited;
    int stage, which, held; /* held: bytes in `out`. */
    bool drawn, over, full; /* over: all of the page was read. full: the card takes no more. */
    char piece[RUN_PIECE], out[RUN_OUT];
    sheet_t sheet; /* What was looked up last. */
} run_t;
_Static_assert(sizeof(run_t) <= OS_STATE_MAX, "state beside the block");

/* --- What the machine asks for --- */

/* Chance and the clock are the same each time that the scripts of a page run. Else one that puts
 * them into an address would ask for another one each time. */
static uint32_t run_random(void *of_host)
{
    web_page_t *p = &((run_t *)of_host)->kept.now;
    while (!p->seed)
        p->seed = os_random();
    return p->seed;
}

/* The clock goes on with the timers, which do not wait. */
static double run_now(void *of_host)
{
    run_t *r = of_host;
    web_page_t *p = &r->kept.now;
    if (!p->born)
        p->born = utc();
    return p->born ? p->born * 1000.0 + r->waited : (double)NAN;
}

static int run_zone(void *of_host, int64_t utc)
{
    (void)of_host;
    return os_zone_offset(utc);
}

static uint32_t run_entity(void *of_host, const char *name)
{
    (void)of_host;
    return entity(name);
}

/* The same address can be a script and data. */
static uint32_t run_name(const sheet_t *sheet)
{
    return hash(sheet->url, strlen(sheet->url), HASH_START) ^ sheet->data;
}

/* Which one of `code` has an address, or NONE. One that is not there is noted in the file and may
 * come before the next time. */
static int run_find(run_t *r, const char *src, size_t n, bool data)
{
    web_page_t *p = &r->kept.now;
    sheet_t *sheet = &r->sheet;
    char href[ADDRESS];
    if (n >= sizeof href)
        return NONE;
    memcpy(href, src, n);
    href[n] = 0;
    memset(sheet, 0, sizeof *sheet);
    sheet->data = data;
    if (!address(sheet->url, p->url, href) || idle_script(sheet->url))
        return NONE;
    uint32_t name = run_name(sheet);
    for (int i = 0; i < p->named; i++)
        if (r->code[i].name == name)
            return i;
    if (p->named == SCRIPTS || !sheet_write(p, SHEETS + p->named, sheet))
        return NONE;
    r->code[p->named].name = name;
    return p->named++;
}

static const char *run_script(void *of_host, const char *src, size_t n, size_t *size)
{
    run_t *r = of_host;
    int i = run_find(r, src, n, false);
    *size = i == NONE ? 0 : r->code[i].size;
    return i == NONE ? NULL : r->code[i].text;
}

static js_gets_t run_get(void *of_host, const char *src, size_t n, js_got_t *got)
{
    static const _Alignas(16) char nothing[JS_PAD];
    run_t *r = of_host;
    web_page_t *p = &r->kept.now;
    int i = run_find(r, src, n, true);
    if (i == NONE)
        return JS_BROKEN;
    if (i >= p->asked && p->rounds < ROUNDS && p->code < SCRIPTS_LIMIT) {
        r->kept.again = true;
        return JS_LATER;
    }
    bool empty = !r->code[i].size;
    if (!r->code[i].status || (!empty && !r->code[i].text) || !sheet_read(p, SHEETS + i, &r->sheet))
        return JS_BROKEN;
    *got = (js_got_t){.text = empty ? nothing : r->code[i].text,
                      .size = r->code[i].size,
                      .type = r->sheet.type,
                      .status = r->code[i].status};
    return JS_GIVEN;
}

/* With the zeros behind it, which are more than flash adds. */
__attribute__((noinline)) static const char *run_keep(void *of_host, const char *text, size_t size)
{
    (void)of_host;
    char step[OS_FLASH_STEP];
    size_t all = size + JS_PAD;
    const char *piece = NULL;
    if (size < KEEP_LEAST || !os_flash_start(all))
        return NULL;
    for (size_t at = 0, n; at < all; at += n) {
        n = all - at < sizeof step ? all - at : sizeof step;
        size_t words = at >= size ? 0 : size - at < n ? size - at : n;
        memcpy(step, text + at, words);
        memset(step + words, 0, n - words);
        if (!(piece = os_flash_add(step, n)))
            return NULL;
    }
    return piece;
}

static bool run_flush(run_t *r)
{
    web_page_t *p = &r->kept.now;
    uint32_t n = (uint32_t)r->held;
    r->held = 0;
    if (r->kept.made + n > PAGE_LIMIT || !os_seek(p->file, p->end + r->kept.made) ||
        !os_write(p->file, r->out, n))
        r->full = true;
    r->kept.made += n;
    return !r->full;
}

static bool run_write(void *of_host, const char *text, size_t size)
{
    run_t *r = of_host;
    for (size_t n; size; text += n, size -= n) {
        n = sizeof r->out - (size_t)r->held;
        n = size < n ? size : n;
        memcpy(r->out + r->held, text, n);
        r->held += (int)n;
        if (r->held == sizeof r->out && !run_flush(r))
            return false;
    }
    return true;
}

/* A part of the page that the machine left where it is. */
static bool run_copy(void *of_host, uint32_t at, uint32_t size)
{
    run_t *r = of_host;
    const web_page_t *p = &r->kept.now;
    for (uint32_t n; size; at += n, size -= n) {
        if (r->held && !run_flush(r))
            return false;
        n = size < sizeof r->out ? size : sizeof r->out;
        if (!os_seek(p->file, p->source + at) || os_read(p->file, r->out, n) != n)
            return false;
        r->held = (int)n;
    }
    return true;
}

static const js_host_t run_host = {.random = run_random,
                                   .now = run_now,
                                   .zone = run_zone,
                                   .script = run_script,
                                   .get = run_get,
                                   .keep = run_keep,
                                   .write = run_write,
                                   .copy = run_copy,
                                   .entity = run_entity};

/* --- One thing after the other --- */

/* The next 4 KB of a script go from the card to flash. The machine does not use its block yet. */
static void run_fetch(run_t *r)
{
    web_page_t *p = &r->kept.now;
    char *step = os_memory(NULL);
    if (!r->left) {
        sheet_t sheet;
        if (r->which == p->named) {
            r->stage = BEGINNING;
            return;
        }
        if (!sheet_read(p, SHEETS + r->which, &sheet)) {
            r->stage = LEAVING;
            return;
        }
        r->code[r->which].name = run_name(&sheet);
        r->code[r->which].size = sheet.size;
        r->code[r->which].status = sheet.status;
        r->at = sheet.from;
        r->left = sheet.size ? sheet.size + JS_PAD : 0;
        if (r->left && os_flash_start(r->left))
            return;
        r->left = 0;
        r->which++;
        return;
    }
    uint32_t n = r->left < OS_FLASH_STEP ? r->left : OS_FLASH_STEP;
    uint32_t pad = r->left < JS_PAD ? r->left : n + JS_PAD > r->left ? n + JS_PAD - r->left : 0;
    memset(step + n - pad, 0, pad);
    bool fine = pad == n || (os_seek(p->file, r->at) && os_read(p->file, step, n - pad) == n - pad);
    const char *text = fine ? os_flash_add(step, n) : NULL;
    r->at += n;
    r->left -= n;
    if (!text)
        r->left = 0;
    if (!r->left)
        r->code[r->which++].text = text;
}

static void run_begin(run_t *r, int64_t now)
{
    size_t size;
    void *block = os_memory(&size);
    r->vm = js_start(block, size, &run_host, r);
    r->stage = r->vm && js_page(r->vm, r->kept.now.url) ? READING : LEAVING;
    r->at = r->kept.now.source;
    r->left = r->kept.now.map - r->at;
    r->began = r->before = now;
    r->steps = RUN_STEPS;
}

static void run_read(run_t *r)
{
    web_page_t *p = &r->kept.now;
    if (r->next == r->end && !r->left) {
        r->over = true;
        r->stage = js_read_end(r->vm) ? RUNNING : LEAVING;
        return;
    }
    if (r->next == r->end) {
        uint32_t n = r->left < RUN_PIECE ? r->left : RUN_PIECE;
        if (!os_seek(p->file, r->at) || os_read(p->file, r->piece, n) != n) {
            r->stage = LEAVING;
            return;
        }
        r->at += n;
        r->left -= n;
        r->next = r->piece;
        r->end = r->piece + n;
    }
    js_state_t state = js_read(r->vm, &r->next, r->end);
    r->stage = state == JS_PAUSED ? RUNNING : state == JS_DEAD ? LEAVING : READING;
}

/* As many steps as the time of a few pictures has room for, so that Esc does not wait. */
static void run_on(run_t *r, int64_t now)
{
    enum { SHORT = 40000, LONG = 90000, MOST = 1 << 13 };
    int64_t took = now - r->before;
    if (took < SHORT && r->steps < MOST)
        r->steps *= 2;
    else if (took > LONG && r->steps > RUN_STEPS / 4)
        r->steps /= 2;
    if (now - r->began > RUN_TIME) {
        r->kept.again = false;
        r->stage = WRITING;
        return;
    }
    /* A script that fails ends only itself. */
    js_state_t state = js_run(r->vm, r->steps);
    if (state == JS_DEAD) {
        r->kept.again = false;
        r->stage = WRITING;
    }
    if (state != JS_RAN)
        return;
    if (!r->over) {
        r->stage = READING;
        return;
    }
    int32_t wait = js_wait(r->vm);
    if (wait < 0 || r->waited + (uint32_t)wait > RUN_WAITS)
        r->stage = WRITING;
    else {
        r->waited += (uint32_t)wait;
        js_forward(r->vm, wait);
    }
}

static void run_step(run_t *r, int64_t now)
{
    switch (r->stage) {
    case FETCHING:
        run_fetch(r);
        break;
    case BEGINNING:
        run_begin(r, now);
        break;
    case READING:
        for (int i = 0; i < 4 && r->stage == READING; i++)
            run_read(r);
        break;
    case RUNNING:
        run_on(r, now);
        break;
    case WRITING:
        /* Nobody would see what is going to be made again. */
        if (r->kept.again || !js_write(r->vm, false) || !run_flush(r))
            r->kept.made = 0;
        r->stage = LEAVING;
        break;
    default:
        os_become_with(&app_browser, &r->kept, sizeof r->kept);
    }
    r->before = now;
}

static void run_open(void *app, int64_t now)
{
    run_t *r = app;
    (void)now;
    os_kept(&r->kept, sizeof r->kept);
    r->kept.made = 0;
    r->kept.again = false;
}

static void run_close(void *app)
{
    erase(app, sizeof(run_t));
}

static bool run_key(void *app, const os_key_t *k, int64_t now)
{
    run_t *r = app;
    (void)now;
    if (k->code == OS_KEY_ESC && k->kind == OS_PRESS) {
        r->kept.made = 0;
        r->kept.left = true;
        r->stage = LEAVING;
    }
    return true;
}

static int64_t run_draw(void *app, gfx_surface_t *s, int64_t now)
{
    run_t *r = app;
    if (r->drawn)
        run_step(r, now);
    else
        message_page(s, r->kept.now.url, false, T(RUNNING), "", T(CANCEL));
    r->drawn = true;
    busy_line(s, now);
    return now + 1;
}

static const os_app_t app_scripts = {
    SUMIOS_API, OS_LARGE(sizeof(run_t), OS_BLOCK_MAX), run_open, run_close, run_key, run_draw};
