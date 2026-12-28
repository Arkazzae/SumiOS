/* The network apps while their list has nothing in it: waiting, no account yet, no Wi-Fi, a
 * failure, or really nothing there. The app draws its header and its own scene, and gives its own
 * words where it has better ones. Here is the rest: the places of the words, and when they appear.
 */
#pragma once
#include "service.h"

/* Every cause has its look. The scene stands in the lower right corner, right of SCENE_X and below
 * SCENE_Y, and may run off the edge. */
typedef enum {
    WHOLE,  /* As it should be: waiting, or nothing there yet. */
    BROKEN, /* It did not work: something is closed or missing. */
    DARK,   /* No network: the same, with the light gone. */
} mood_t;
enum { SCENE_X = 150, SCENE_Y = 58, HINT_ROOM = 134, SOFT = 0xbbbbbb };
typedef void scene_t(gfx_surface_t *s, mood_t mood);

typedef struct {
    const char *title, *hint, *key; /* The last two may be NULL. */
} words_t;

typedef struct {
    wait_t wait;
    int last;   /* What the screen said last. */
    bool known; /* The list has come: when it is empty, there is nothing. */
    bool drawn; /* The scene is on the screen, so a new request does not take it away. */
} vacancy_t;

static inline unsigned lit(unsigned c, mood_t mood)
{
    return mood == DARK ? (c >> 1 & 0x7f7f7f) - (c >> 4 & 0x0f0f0f) : c;
}

static inline words_t trouble(int status)
{
    switch (status) {
    case OS_PENDING:
        return (words_t){T(LOADING), NULL, T(ABORT)};
    case OS_UNCONFIGURED:
        return (words_t){T(NEEDS_SETUP), T(SETUP_HINT), T(AGAIN)};
    case OS_OFFLINE:
        return (words_t){T(OFFLINE), T(OFFLINE_HINT), T(AGAIN)};
    case OS_DENIED:
        return (words_t){T(DENIED), T(DENIED_HINT), T(AGAIN)};
    case OS_IN_USE:
        return (words_t){T(BUSY), T(BUSY_HINT), T(AGAIN)};
    case OS_TOO_LARGE:
    case OS_CHANGED:
        return (words_t){reason(status), NULL, T(AGAIN)};
    default:
        return (words_t){T(LINK_FAIL), T(FAIL_HINT), T(AGAIN)};
    }
}

static inline void say(gfx_surface_t *s, words_t w)
{
    L(12, 50, w.title, Medium, WHITE);
    if (w.hint)
        wrapped(s, 12, 71, w.hint, Small, SOFT, HINT_ROOM, 2, 17);
    if (w.key)
        fit(12, 126, w.key, CaptionB, WHITE, HINT_ROOM);
}

/* False while the request is too young for a word and nothing was drawn before: the app then draws
 * faint rows in the places of its list. */
static inline bool vacant(gfx_surface_t *s, vacancy_t *v, int status, int64_t now, words_t empty,
                          words_t setup, scene_t *scene)
{
    enum { STOPPED = 1 }; /* By the user, before an answer. */
    bool quiet = unsaid(&v->wait, status, now);
    if (quiet && !v->drawn)
        return false;
    if (!quiet) {
        if (status)
            v->last = status;
        else if (v->known)
            v->last = 0;
        else if (!v->last || v->last == OS_PENDING)
            v->last = STOPPED;
    }
    int is = v->last;
    bool fine = is >= 0 || is == OS_PENDING || is == OS_UNCONFIGURED;
    scene(s, is == OS_OFFLINE ? DARK : fine ? WHOLE : BROKEN);
    v->drawn = true;
    if (!quiet)
        say(s, is == STOPPED           ? (words_t){T(CANCELLED), NULL, T(AGAIN)}
               : !is                   ? empty
               : is == OS_UNCONFIGURED ? setup
                                       : trouble(is));
    return true;
}
