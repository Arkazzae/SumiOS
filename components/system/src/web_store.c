#include "system/web_store.h"

#include <string.h>

#include "sumios/app.h"
#include "system/store.h"

/* An abandoned browser cannot keep the Store's memory or its selection forever.
 * The local UI takes precedence. HTTP state lives only for this one session. */
#define IDLE_US (90 * 1000000LL)
static int64_t expires;
static uint8_t owner[32];
static char selected[16];
/* Session tabs share cookies. A tab must also name the exact selection it saw,
 * even while the worker is still resolving it and has no offer token yet. */
static uint32_t selection, offer_token;

void web_store_seed(uint32_t seed)
{
    selection = seed;
}

static bool active(void)
{
    return store_busy() || store_indexing() || store_writing();
}

void web_store_release(link_store_t *shown)
{
    if (expires) {
        expires = 0;
        *shown = (link_store_t){0};
        store_close();
    }
}

void web_store_tick(link_store_t *shown, int64_t now, bool portal_on)
{
    if (!expires)
        return;
    if (active())
        expires = now + IDLE_US;
    else if (!portal_on || now >= expires)
        web_store_release(shown);
}

static void snapshot(portal_store_request_t *r, const link_store_t *s)
{
    static const char *const states[] = {
        [LINK_STORE_CLOSED] = "closed", [LINK_STORE_CONNECTING] = "connecting",
        [LINK_STORE_CHECKING] = "checking", [LINK_STORE_OFFLINE] = "offline",
        [LINK_STORE_UNREACHABLE] = "unreachable", [LINK_STORE_READY] = "ready",
        [LINK_STORE_DOWNLOADING] = "downloading", [LINK_STORE_WRITING] = "writing",
        [LINK_STORE_DONE] = "done", [LINK_STORE_FAILED] = "failed",
    };
    static const char *const errors[] = {
        [LINK_STORE_STOPPED] = "stopped", [LINK_STORE_NO_ROOM] = "no_room",
        [LINK_STORE_CUT] = "cut", [LINK_STORE_DAMAGED] = "damaged",
        [LINK_STORE_CARD_ERROR] = "card_error", [LINK_STORE_CARD_FOREIGN] = "card_foreign",
        [LINK_STORE_LIBRARY_FULL] = "library_full",
    };
    static const char *const offers[] = {
        [LINK_APP_NEW] = "new", [LINK_APP_UPDATE] = "update",
        [LINK_APP_INSTALLED] = "installed", [LINK_APP_TOO_NEW] = "too_new",
    };
    r->api = SUMIOS_API;
    r->state = states[s->state];
    r->why = s->state == LINK_STORE_FAILED ? errors[s->why] : "";
    r->done = s->done;
    r->token = expires ? selection : 0;
    if (expires)
        memcpy(r->id, selected, sizeof selected);
    else
        r->id[0] = 0;
    const link_app_t *a = s->apps;
    if (s->count != 1 || !a || strcmp(a->id, r->id))
        return;
    _Static_assert(sizeof r->summary == sizeof a->summary && sizeof r->name == sizeof a->name &&
                   sizeof r->version == sizeof a->version && sizeof r->have == sizeof a->have,
                   "the browser's offer fields must fit");
    if (s->state == LINK_STORE_READY && !offer_token)
        offer_token = s->token;
    r->offer = offers[a->state];
    memcpy(r->name, a->name, sizeof a->name);
    memcpy(r->summary, a->summary, sizeof a->summary);
    memcpy(r->version, a->version, sizeof a->version);
    memcpy(r->have, a->have, sizeof a->have);
    r->requires_api = a->api;
    r->size = a->size;
    r->card = a->card;
    r->card_error = a->card_error;
    r->card_foreign = a->card_foreign;
}

portal_result_t web_store_exchange(link_store_t *shown, portal_store_request_t *r, int64_t now,
                                   bool local)
{
    link_store_t s;
    store_peek(&s);
    if (local || (expires && memcmp(r->session, owner, sizeof owner)) ||
        (!expires && (s.state != LINK_STORE_CLOSED || active()))) {
        if (r->command != WEB_STORE_STATUS)
            return PS_BUSY;
        r->api = SUMIOS_API;
        r->state = "busy";
        r->why = "";
        return PS_OK;
    }
    if (r->command != WEB_STORE_STATUS && r->command != WEB_STORE_SELECT &&
        (!expires || !r->token || selection != r->token))
        return PS_CONFLICT;
    switch (r->command) {
    case WEB_STORE_STATUS:
        break;
    case WEB_STORE_SELECT:
        if (active())
            return PS_BUSY;
        *shown = (link_store_t){0}; /* Drop the old pointer before the worker starts. */
        if (!store_select(r->id)) {
            store_close();
            expires = 0;
            return PS_BUSY;
        }
        if (!++selection)
            selection++;
        offer_token = 0;
        memcpy(owner, r->session, sizeof owner);
        memcpy(selected, r->id, sizeof selected);
        expires = now + IDLE_US;
        break;
    case WEB_STORE_CLOSE:
        if (active())
            return PS_BUSY;
        web_store_release(shown);
        break;
    case WEB_STORE_STOP:
        if (s.state == LINK_STORE_CONNECTING || s.state == LINK_STORE_CHECKING)
            web_store_release(shown);
        else if (s.state == LINK_STORE_DOWNLOADING)
            store_stop();
        else
            return PS_CONFLICT;
        break;
    case WEB_STORE_INSTALL:
    case WEB_STORE_REMOVE: {
        if (active())
            return PS_BUSY;
        const link_app_t *a = s.apps;
        bool install = r->command == WEB_STORE_INSTALL;
        if (s.state != LINK_STORE_READY || !offer_token || s.token != offer_token ||
            s.count != 1 || !a || strcmp(r->id, selected) || strcmp(r->id, a->id) ||
            a->card_error || a->card_foreign ||
            (install ? a->state != LINK_APP_NEW && a->state != LINK_APP_UPDATE : !a->have[0]))
            return PS_CONFLICT;
        if (!(install ? store_install(0, offer_token) : store_remove(0, offer_token)))
            return PS_CONFLICT;
        break;
    }
    default:
        return PS_INVALID;
    }
    store_peek(&s);
    if (expires)
        expires = now + IDLE_US;
    snapshot(r, &s);
    return PS_OK;
}
