/* The live screen for the browsers (section 5 of the contract).
 *
 * The screen task encodes each group that changed, right where gfx_stream left it, into a ring of
 * messages in the portal's block, and never waits for anything. The portal's task then asks the
 * server's task to send what is in the ring, so every write to a socket happens in the server's own
 * task. Both browsers get the same messages: there is one tracker of what was sent, and a message
 * stays in the ring until each browser that was there when it came has it.
 *
 * A group that does not fit, or a picture that comes sooner than 1/15 s after the last one, is
 * forgotten by the tracker and its columns are marked stale. Once the time allows, the portal asks
 * the screen to send stale columns again, so a still screen does not stay wrong in the browser. */
#include <stdatomic.h>
#include <string.h>

#include "device.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "portal/live.h"
#include "portal/screen.h"

enum {
    HEAD = 4,          /* Size (2 bytes), the browsers that still need it, and a spare byte. */
    WRAP = 0xffff,     /* A size that says the next message is at the start of the ring. */
    PERIOD_US = 66667, /* 15 pictures a second. */
    ALL_UNITS = (1u << PORTAL_SCREEN_UNITS) - 1,
    /* The room a group needs besides its own: the frame end after it, which then always fits. */
    END_ROOM = HEAD + 4,
};

static const char TAG[] = "portal";

volatile uint8_t portal_watching;

typedef struct {
    int fd, session;
    uint16_t read; /* The next message for it in the ring. */
} viewer_t;

/* The ring and the browsers. The screen task adds at `head`, the server's task reads from each
 * viewer's place and gives back from `tail`. `used` tells a full ring from an empty one. */
static portMUX_TYPE ring_lock = portMUX_INITIALIZER_UNLOCKED;
static uint16_t head, tail;
static uint16_t used;
static uint8_t active; /* Bit i: viewers[i] watches. */
static viewer_t viewers[VIEWERS];

/* Between the screen task and the portal's task. */
static atomic_uint stale;      /* Units of 8 columns the browsers miss. */
static atomic_uint forget;     /* Units the tracker is to forget at the next picture. */
static atomic_uint want;       /* Units the screen is asked to send again. */
static atomic_llong next_at;   /* When the next picture may be taken. */
static atomic_bool queued;     /* A sending job waits in the server's task. */
static atomic_bool freshening; /* So does a freshen job: never more than one of each. */
static atomic_int inside;      /* The screen task is in portal_live_group. */
/* What the hook costs in the screen task, for the log: the longest group and the sum. */
static atomic_uint hook_max, hook_sum, hook_groups;
static int64_t reported, freshened;

/* Only the screen task touches these. */
static portal_tracker_t tracker;
static bool picture, taking, any;

static uint32_t units(int x, int n)
{
    if (n <= 0)
        return 0;
    int u0 = x / PORTAL_SCREEN_UNIT, u1 = (x + n - 1) / PORTAL_SCREEN_UNIT;
    return (uint32_t)((2ull << u1) - (1ull << u0)) & ALL_UNITS;
}

static size_t total(size_t size)
{
    return (HEAD + size + 3) & ~(size_t)3;
}

/* --- The screen task --- */

/* Room for a message of `size` bytes and `extra` more, or NULL. Called in the critical section. */
static uint8_t *reserve(size_t size, size_t extra)
{
    uint8_t *ring = portal_block->ring;
    size_t need = total(size) + extra;
    if (!used)
        head = tail = 0; /* Every viewer is at the head: start from the beginning. */
    if (!used)
        for (int i = 0; i < VIEWERS; i++)
            viewers[i].read = 0;
    if (head >= tail) {
        /* The end always keeps room for a wrap mark, so `head` never reaches RING_SIZE. */
        if (RING_SIZE - head > need)
            return ring + head;
        if (tail <= need)
            return NULL; /* The head never catches up with the tail: equal means empty. */
        ring[head] = ring[head + 1] = 0xff;
        used = (uint16_t)(used + RING_SIZE - head);
        head = 0;
        return ring;
    }
    return tail - head > need ? ring + head : NULL;
}

static void commit(uint8_t *at, size_t size)
{
    at[0] = (uint8_t)size;
    at[1] = (uint8_t)(size >> 8);
    at[2] = active;
    at[3] = 0;
    head = (uint16_t)(head + total(size));
    used = (uint16_t)(used + total(size));
}

static void lost(int x, int n)
{
    portal_tracker_forget(&tracker, x, n);
    atomic_fetch_or(&stale, units(x, n));
}

static void take(int x, int n, const uint16_t *pixels, bool last);

static void group(int x, int n, const uint16_t *pixels)
{
    int from, count;
    atomic_fetch_and(&stale, ~units(x, n));
    if (!portal_tracker_changed(&tracker, x, n, pixels, &from, &count))
        return;
    /* Encoded straight into the ring. The room is taken in the critical section, and only this task
     * ever moves `head`, so the encoder runs outside it. */
    portENTER_CRITICAL(&ring_lock);
    uint8_t *at = active ? reserve(PORTAL_SCREEN_SIZE(count), END_ROOM) : NULL;
    portEXIT_CRITICAL(&ring_lock);
    if (!at) {
        lost(from, count);
        return;
    }
    size_t size = portal_screen_group(at + HEAD, from, count,
                                      pixels + (size_t)(from - x) * PORTAL_SCREEN_STRIDE);
    portENTER_CRITICAL(&ring_lock);
    commit(at, size);
    portEXIT_CRITICAL(&ring_lock);
    any = true;
}

void portal_live_group(int x, int n, const uint16_t *pixels, bool last)
{
    /* Counted first and checked after, so that watch_stop knows when the block is no longer read. */
    atomic_fetch_add(&inside, 1);
    if (portal_watching && portal_block)
        take(x, n, pixels, last);
    atomic_fetch_sub(&inside, 1);
}

static void take(int x, int n, const uint16_t *pixels, bool last)
{
    int64_t now = esp_timer_get_time();
    if (!picture) {
        picture = true;
        any = false;
        uint32_t f = atomic_exchange(&forget, 0);
        if (f)
            tracker.known &= ~f;
        taking = now >= atomic_load(&next_at);
        if (taking)
            atomic_store(&next_at, now + PERIOD_US);
    }
    if (taking) {
        group(x, n, pixels);
        unsigned took = (unsigned)(esp_timer_get_time() - now);
        if (took > atomic_load(&hook_max))
            atomic_store(&hook_max, took);
        atomic_fetch_add(&hook_sum, took);
        atomic_fetch_add(&hook_groups, 1);
    } else {
        lost(x, n);
    }
    if (!last)
        return;
    picture = false;
    if (any) {
        static const uint8_t end = PORTAL_SCREEN_FRAME_END;
        portENTER_CRITICAL(&ring_lock);
        uint8_t *at = active ? reserve(1, 0) : NULL;
        if (at) {
            at[HEAD] = end;
            commit(at, 1);
        }
        portEXIT_CRITICAL(&ring_lock);
    }
    if (any || atomic_load(&stale))
        portal_poke();
}

bool portal_live_wanted(int *x0, int *x1)
{
    uint32_t w = atomic_exchange(&want, 0);
    if (!w)
        return false;
    *x0 = __builtin_ctz(w) * PORTAL_SCREEN_UNIT;
    *x1 = (32 - __builtin_clz(w)) * PORTAL_SCREEN_UNIT;
    if (*x1 > PORTAL_SCREEN_W)
        *x1 = PORTAL_SCREEN_W;
    return true;
}

/* --- The server's task --- */

/* Gives back the messages every viewer has. In the critical section. */
static void release(void)
{
    uint8_t *ring = portal_block->ring;
    while (used) {
        uint8_t *e = ring + tail;
        size_t size = e[0] | (size_t)e[1] << 8;
        if (size == WRAP) {
            used = (uint16_t)(used - (RING_SIZE - tail));
            tail = 0;
            continue;
        }
        if (e[2] & active)
            break;
        used = (uint16_t)(used - total(size));
        tail = (uint16_t)(tail + total(size));
    }
}

/* A viewer left: the messages it still needed no longer wait for it. Otherwise the next viewer in
 * its place, which starts at the head, would never clear them, and the ring would stay full. In
 * the critical section. */
static void disown(uint8_t bit)
{
    uint8_t *ring = portal_block->ring;
    active &= (uint8_t)~bit;
    for (uint16_t at = tail; used && at != head;) {
        uint8_t *e = ring + at;
        size_t size = e[0] | (size_t)e[1] << 8;
        if (size == WRAP) {
            at = 0;
            continue;
        }
        e[2] &= (uint8_t)~bit;
        at = (uint16_t)(at + total(size));
    }
    release();
}

static void count(void);

static void close_socket(int fd, uint16_t code)
{
    uint8_t payload[2] = {(uint8_t)(code >> 8), (uint8_t)code};
    httpd_ws_frame_t frame = {.type = HTTPD_WS_TYPE_CLOSE, .payload = payload, .len = 2};
    httpd_ws_send_frame_async(portal_server, fd, &frame);
    httpd_sess_trigger_close(portal_server, fd);
}

/* Sends each viewer what it has not had yet. Runs in the server's task, which owns the sockets. */
static void drain(void *unused)
{
    (void)unused;
    atomic_store(&queued, false);
    if (!portal_block)
        return;
    uint8_t *ring = portal_block->ring;
    bool more = false;
    for (int i = 0; i < VIEWERS; i++) {
        uint8_t bit = (uint8_t)(1u << i);
        /* A few at a time, so that requests and keys are not kept waiting behind pictures. */
        for (int budget = 24;; budget--) {
            if (!budget) {
                more = true;
                break;
            }
            portENTER_CRITICAL(&ring_lock);
            if (!(active & bit) || viewers[i].read == head || !used) {
                portEXIT_CRITICAL(&ring_lock);
                break;
            }
            uint16_t r = viewers[i].read;
            uint8_t *e = ring + r;
            size_t size = e[0] | (size_t)e[1] << 8;
            bool mine = size != WRAP && (e[2] & bit);
            int fd = viewers[i].fd;
            portEXIT_CRITICAL(&ring_lock);
            if (size == WRAP) {
                portENTER_CRITICAL(&ring_lock);
                viewers[i].read = 0;
                portEXIT_CRITICAL(&ring_lock);
                continue;
            }
            bool sent = true;
            if (mine) {
                httpd_ws_frame_t frame = {
                    .type = HTTPD_WS_TYPE_BINARY, .payload = e + HEAD, .len = size};
                sent = httpd_ws_send_frame_async(portal_server, fd, &frame) == ESP_OK;
                /* Marked used now, as freshen below does every second. */
                if (sent)
                    httpd_sess_update_lru_counter(portal_server, fd);
            }
            portENTER_CRITICAL(&ring_lock);
            e[2] &= (uint8_t)~bit;
            viewers[i].read = (uint16_t)(r + total(size));
            if (sent) {
                release();
            } else {
                disown(bit); /* Gone: its socket closes. */
                count();
            }
            portEXIT_CRITICAL(&ring_lock);
            if (!sent) {
                httpd_sess_trigger_close(portal_server, fd);
                break;
            }
        }
    }
    if (more)
        portal_poke();
}

/* Marks the viewers' sockets used now. The server counts only what comes in, and a browser that
 * watches a still screen sends nothing: it would be the first pushed out by a new connection. */
static void freshen(void *unused)
{
    (void)unused;
    atomic_store(&freshening, false);
    portENTER_CRITICAL(&ring_lock);
    int fds[VIEWERS], n = 0;
    for (int i = 0; i < VIEWERS; i++)
        if (active >> i & 1)
            fds[n++] = viewers[i].fd;
    portEXIT_CRITICAL(&ring_lock);
    for (int i = 0; i < n; i++)
        httpd_sess_update_lru_counter(portal_server, fds[i]);
}

/* --- The portal's task --- */

void watch_tick(void)
{
    if (!portal_block || !portal_watching)
        return;
    portENTER_CRITICAL(&ring_lock);
    bool pending = false;
    for (int i = 0; i < VIEWERS; i++)
        pending |= (active >> i & 1) && viewers[i].read != head && used;
    portEXIT_CRITICAL(&ring_lock);
    if (pending && !atomic_exchange(&queued, true) &&
        httpd_queue_work(portal_server, drain, NULL) != ESP_OK)
        atomic_store(&queued, false);
    /* One at a time: while the server's task is busy with a long request, jobs queued every second
     * would fill its queue, and closing a socket or sending a picture could not be queued. */
    if (esp_timer_get_time() - freshened >= 1000 * 1000 && !atomic_exchange(&freshening, true)) {
        freshened = esp_timer_get_time();
        if (httpd_queue_work(portal_server, freshen, NULL) != ESP_OK)
            atomic_store(&freshening, false);
    }
    /* Every 10 s while somebody watches: the memory, and what the hook took of the screen task. */
    int64_t now = esp_timer_get_time();
    if (now - reported >= 10 * 1000 * 1000) {
        reported = now;
        unsigned groups = atomic_exchange(&hook_groups, 0), sum = atomic_exchange(&hook_sum, 0);
        ESP_LOGI(TAG, "watched: groups %u, %u us on average, %u at most; heap %u free, "
                 "largest block %u", groups, groups ? sum / groups : 0,
                 atomic_exchange(&hook_max, 0), heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }
    /* Stale columns are asked for once the time allows another picture. */
    uint32_t s = atomic_load(&stale);
    if (s && !atomic_load(&want) && esp_timer_get_time() >= atomic_load(&next_at)) {
        atomic_store(&want, s);
        portal_port.wake();
    }
}

int watch_due(void)
{
    if (!portal_watching || !atomic_load(&stale))
        return -1;
    int64_t wait = atomic_load(&next_at) - esp_timer_get_time();
    return wait <= 0 ? 1 : (int)(wait / 1000) + 1;
}

/* --- Viewers, from the server's task --- */

static void count(void)
{
    uint8_t n = 0;
    for (int i = 0; i < VIEWERS; i++)
        n += active >> i & 1;
    portal_watching = n;
}

bool watch_add(int fd, int session)
{
    portENTER_CRITICAL(&ring_lock);
    int i = 0;
    while (i < VIEWERS && (active >> i & 1))
        i++;
    if (i < VIEWERS) {
        viewers[i] = (viewer_t){fd, session, head};
        active |= (uint8_t)(1u << i);
        count();
    }
    portEXIT_CRITICAL(&ring_lock);
    if (i == VIEWERS)
        return false;
    /* A new viewer gets the whole picture. The other one gets it again too, which costs a picture
     * and keeps one tracker for both. */
    atomic_fetch_or(&forget, ALL_UNITS);
    atomic_fetch_or(&stale, ALL_UNITS);
    atomic_store(&next_at, 0);
    ESP_LOGI(TAG, "a viewer joined, %u watch, heap %u free, largest block %u", portal_watching,
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    portal_poke();
    return true;
}

void watch_remove(int fd)
{
    bool was = false;
    portENTER_CRITICAL(&ring_lock);
    for (int i = 0; i < VIEWERS; i++) {
        if ((active >> i & 1) && viewers[i].fd == fd) {
            disown((uint8_t)(1u << i));
            was = true;
        }
    }
    if (was)
        count();
    portEXIT_CRITICAL(&ring_lock);
    if (was)
        ESP_LOGI(TAG, "a viewer left, %u watch, heap %u free, largest block %u", portal_watching,
                 heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

/* Runs in the server's task, which owns the sockets. */
static void close_all(void *code)
{
    watch_close(-1, (uint16_t)(uintptr_t)code);
}

void watch_going(void)
{
    if (portal_server && portal_watching &&
        httpd_queue_work(portal_server, close_all, (void *)(uintptr_t)1001) == ESP_OK)
        vTaskDelay(pdMS_TO_TICKS(50)); /* Time for the close frames to leave. */
}

void watch_close(int session, uint16_t code)
{
    int fds[VIEWERS], n = 0;
    portENTER_CRITICAL(&ring_lock);
    for (int i = 0; i < VIEWERS; i++)
        if ((active >> i & 1) && (session < 0 || viewers[i].session == session))
            fds[n++] = viewers[i].fd;
    portEXIT_CRITICAL(&ring_lock);
    for (int i = 0; i < n; i++)
        close_socket(fds[i], code);
}

void watch_start(void)
{
    head = tail = used = 0;
    active = 0;
    portal_watching = 0;
    atomic_store(&stale, 0);
    atomic_store(&forget, 0);
    atomic_store(&want, 0);
    atomic_store(&queued, false);
    atomic_store(&freshening, false);
    tracker = (portal_tracker_t){0};
    picture = false;
}

void watch_stop(void)
{
    portENTER_CRITICAL(&ring_lock);
    active = 0;
    portal_watching = 0;
    portEXIT_CRITICAL(&ring_lock);
    /* A group the screen task is encoding still writes into the block. */
    while (atomic_load(&inside))
        vTaskDelay(1);
}
