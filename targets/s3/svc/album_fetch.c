/* The release's album pictures (components/system/src/album_fetch.c and
 * os_play_album in components/system/src/play.c) on a service fiber.
 *
 * As in the release: a station's title "Artist - Title" becomes one
 * MusicBrainz search (album.c builds it from words only), its first
 * release group names a Cover Art Archive thumbnail, and only that
 * thumbnail may redirect, only to https on archive.org. A request takes
 * at most 20 s and every wait 4.5 s. A search that finds nothing is
 * tried once more after a minute and then left until the title changes.
 * Nothing is logged.
 *
 * Memory: the request (search state, address, one piece) and the picture
 * (its Content-Length, at most 32 KiB) are leases of the album fiber on
 * the lent page, so they go back when it ends. The decoded pixels outlive
 * it: they are held for the stream fiber (svc_play_hold) and go with the
 * stream. Before it starts, the room must have a connection free and
 * room for the task's stack, the request, the pixels and a small picture;
 * a secure station keeps the connection, so its titles get no picture.
 *
 * Unlike the release, nothing hooks the player's facts: each poll
 * compares the stream's connection count, track and title with those the
 * request was made for, and drops the request and picture when they
 * differ. A new list, a reconnect or a pause opens a new connection, as
 * the release drops its picture when the state leaves playing. */
#include <string.h>
#include "play.h"
#include "room.h"
#include "svc.h"
#include "tasks.h"
#include "freertos/task.h"
#include "../app.h"
#include "../playback.h"
#include "../../../components/system/src/album.h"
#include "../../../components/system/src/album_jpeg.h"

enum {
    TOTAL = 20000,       /* ms for one request, search and picture */
    WAIT = 4500,         /* ms for any one wait */
    TRIES = 5,           /* connections for one address, redirects included */
    SEARCH_MAX = 16384,  /* bytes of search results read at most */
    PART = 512,
    SMALLEST = 4096,     /* a picture that is worth starting for */
    RETRY = 60000,       /* ms before a search that found nothing is tried again */
    AFTER = 15000,       /* ms between searches for the same title */
};

/* What the album fiber borrows for itself. */
typedef struct {
    char url[ALBUM_URL];
    char says[OS_SAYS_MAX + 1];
    album_search_t search;
    svc_http_t http;
    uint8_t part[PART];
    uint8_t *image;
    size_t size;
    uint32_t end;
} request_t;

_Static_assert(SVC_TASK_STACK + sizeof(request_t) + ALBUM_PIXELS + 16384 <= SVC_PLAY_SPARE,
               "a station leaves room for its album picture");

static struct {
    /* Which stream, track and title the request and picture are for. */
    uint32_t connections;
    uint8_t track;
    char says[OS_SAYS_MAX + 1];
    uint32_t ticket;   /* a new title cancels the fiber's request */
    bool busy, ready;
    unsigned misses;
    uint32_t next;     /* ms from which a search may start */
} a;

/* The app asks between the scheduler's turns, outside any fiber: the
 * stream's clock then, which runs whenever a picture is wanted. */
static uint32_t now(void)
{
    return s3_fiber_self() ? s3_fiber_now() : svc_play_now();
}

static void drop(void)
{
    ++a.ticket;
    a.misses = 0;
    if (a.ready)
        svc_play_drop();
    a.ready = false;
}

/* ---- The fiber ------------------------------------------------------------- */

static uint32_t mine;

static bool stopped(void)
{
    return mine != a.ticket || s3_fiber_cancelled();
}

static bool active(const request_t *r)
{
    return !stopped() && (int32_t)(r->end - now()) > 0;
}

/* The body of a response with status 200. */
static bool read_body(request_t *r, bool search)
{
    svc_http_t *h = &r->http;
    if (!search) {
        if (h->length <= 0 || h->length > ALBUM_MAX)
            return false;
        r->image = svc_room_borrow((size_t)h->length);
        if (!r->image)
            return false;
    }
    size_t total = 0;
    while (active(r)) {
        int n = svc_http_read(h, r->part, sizeof r->part);
        if (n <= 0)
            return !search && n == 0 && r->size == (size_t)h->length;
        total += (size_t)n;
        if (search) {
            if (total > SEARCH_MAX)
                return false;
            if (!album_feed(&r->search, r->part, (size_t)n))
                return *r->search.group != 0;
        } else {
            if (total > (size_t)h->length)
                return false;
            memcpy(r->image + r->size, r->part, (size_t)n);
            r->size = total;
        }
    }
    return false;
}

/* Only the picture may redirect, each time to an address album_redirect
 * allows, and every redirect is a new connection. */
static bool get(request_t *r, bool search)
{
    svc_http_t *h = &r->http;
    svc_request_t q = {
        .url = r->url,
        .timeout = WAIT,
        .deadline = r->end,
        .limited = true,
        .stop = stopped,
        .agent = "SumiOS/1.1.0 ( https://github.com/Arkazzae/SumiOS )",
    };
    int e = svc_http_open(h, &q);
    bool ok = false;
    for (int i = 1; !e && active(r); ++i) {
        int s = h->status;
        if (s == 200) {
            ok = read_body(r, search);
            break;
        }
        bool moved = s == 301 || s == 302 || s == 303 || s == 307 || s == 308;
        if (search || !moved || i == TRIES || !h->location || !album_redirect(h->location))
            break;
        e = svc_http_redirect(h);
    }
    svc_http_close(h);
    return ok;
}

static void fetch(void *arg)
{
    (void)arg;
    uint32_t ticket = mine = a.ticket;
    bool ok = false, searched = false;
    request_t *r = svc_room_borrow(sizeof *r);
    if (r) {
        memset(r, 0, sizeof *r);
        memcpy(r->says, a.says, sizeof r->says);
        r->end = now() + TOTAL;
        album_start(&r->search);
        searched = album_query(r->url, r->says);
        ok = searched && get(r, true);
        if (ok) {
            size_t n = sizeof r->url;
            /* The release's address for a release group's front cover. */
            static const char head[] = "https://coverartarchive.org/release-group/";
            static const char tail[] = "/front-250";
            size_t g = strnlen(r->search.group, sizeof r->search.group);
            ok = sizeof head - 1 + g + sizeof tail <= n;
            if (ok) {
                memcpy(r->url, head, sizeof head - 1);
                memcpy(r->url + sizeof head - 1, r->search.group, g);
                memcpy(r->url + sizeof head - 1 + g, tail, sizeof tail);
                ok = get(r, false) && active(r);
            }
        }
    }
    /* The connection is back before the pixels are needed. */
    uint16_t *pixels = ok ? svc_play_hold(ALBUM_PIXELS) : NULL;
    if (pixels && !album_jpeg(r->image, r->size, pixels)) {
        svc_play_drop();
        pixels = NULL;
    }
    if (r) {
        svc_room_return(r->image);
        svc_room_return(r);
    }
    a.busy = false;
    if (ticket != a.ticket) {
        if (pixels)
            svc_play_drop();
    } else if (pixels) {
        a.ready = true;
    } else if (r && !searched) {
        a.misses = 2; /* Not a title that can be searched for. */
    } else {
        /* One retry after a minute, then remember the miss until the title changes. */
        a.next = now() + (++a.misses >= 2 ? AFTER : RETRY);
    }
    vTaskDelete(NULL);
}

/* ---- For the app ------------------------------------------------------------- */

/* Room for the request and a small picture next to the task's stack. */
static bool roomy(void)
{
    svc_room_stats_t s = svc_room_stats();
    return s.used < SVC_CONNECTIONS &&
           s.lent - s.borrowed >= SVC_TASK_STACK + sizeof(request_t) + ALBUM_PIXELS + SMALLEST;
}

bool os_play_album(const os_playing_t *expected, uint16_t *out)
{
    const live_play_t *f = s3_play;
    if (!f->count || strcmp(f->owner, s3_app_id()))
        return false;
    if (!expected) {
        drop();
        return false;
    }
    uint32_t connections = svc_play_stats().connections;
    if (connections != a.connections || f->track != a.track || strcmp(f->says, a.says)) {
        drop();
        a.connections = connections;
        a.track = f->track;
        memcpy(a.says, f->says, sizeof a.says);
    }
    if (a.ready && !svc_play_held())
        a.ready = false; /* The stream stopped and its picture went with it. */
    if (a.busy || !f->live || f->state != OS_PLAYING || f->track != expected->track ||
        strncmp(f->says, expected->says, sizeof f->says))
        return false;
    if (a.ready) {
        if (out)
            memcpy(out, svc_play_held(), ALBUM_PIXELS);
        return true;
    }
    if (a.misses >= 2 || (int32_t)(now() - a.next) < 0 || !roomy())
        return false;
    a.next = now() + AFTER;
    a.busy = true;
    if (xTaskCreatePinnedToCore(fetch, "album", ALBUM_STACK, NULL, 2, NULL, 0) != pdPASS)
        a.busy = false;
    return false;
}
