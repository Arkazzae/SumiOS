#include "portal/store.h"

#include <string.h>

#include "portal/json.h"

static bool number(const char *s, size_t n, uint32_t *out)
{
    if (!n || n > 10 || (n > 1 && *s == '0'))
        return false;
    uint32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned d = s[i] - '0';
        if (d > 9 || v > (UINT32_MAX - d) / 10)
            return false;
        v = 10 * v + d;
    }
    *out = v;
    return true;
}

bool portal_store_offset(portal_store_request_t *r, const char *query, size_t n)
{
    r->command = WEB_STORE_IDS;
    r->offset = 0;
    return !n || (n > 7 && !memcmp(query, "offset=", 7) && number(query + 7, n - 7, &r->offset));
}

bool portal_store_command(portal_store_request_t *r, const char *body, size_t n)
{
    if (!body || !n || n > PORTAL_STORE_BODY)
        return false;
    if (n > 5 && !memcmp(body, "stop ", 5)) {
        r->command = WEB_STORE_STOP;
        return number(body + 5, n - 5, &r->token) && r->token;
    }
    if (n > 6 && !memcmp(body, "close ", 6)) {
        r->command = WEB_STORE_CLOSE;
        return number(body + 6, n - 6, &r->token) && r->token;
    }
    size_t i = 7;
    if (n >= 7 && !memcmp(body, "select ", 7))
        r->command = WEB_STORE_SELECT;
    else if (n >= 7 && !memcmp(body, "remove ", 7))
        r->command = WEB_STORE_REMOVE;
    else if (n >= 8 && !memcmp(body, "install ", 8)) {
        r->command = WEB_STORE_INSTALL;
        i++;
    } else {
        return false;
    }
    size_t start = i;
    for (; i < n && body[i] != ' '; i++) {
        char c = body[i];
        if (c != '-' && !(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'z'))
            return false;
    }
    if (i == start || i - start >= sizeof r->id)
        return false;
    memcpy(r->id, body + start, i - start);
    r->id[i - start] = 0;
    if (r->command == WEB_STORE_SELECT)
        return i == n;
    return i < n && number(body + i + 1, n - i - 1, &r->token) && r->token;
}

size_t portal_store_json(void *out, size_t size, const portal_store_request_t *r)
{
    portal_json_t w;
    portal_json_start(&w, out, size);
    portal_json_object(&w);
    if (r->command == WEB_STORE_IDS) {
        if (r->count > PORTAL_STORE_IDS_PER_PAGE)
            return 0;
        portal_json_key(&w, "next");
        portal_json_int(&w, r->next);
        portal_json_key(&w, "ids");
        portal_json_array(&w);
        for (uint32_t i = 0; i < r->count; i++)
            portal_json_string(&w, r->ids[i]);
        portal_json_close(&w);
    } else {
        portal_json_key(&w, "api");
        portal_json_int(&w, r->api);
        portal_json_key(&w, "state");
        portal_json_string(&w, r->state);
        portal_json_key(&w, "why");
        portal_json_string(&w, r->why);
        portal_json_key(&w, "id");
        portal_json_string(&w, r->id);
        portal_json_key(&w, "token");
        portal_json_int(&w, r->token);
        portal_json_key(&w, "done");
        portal_json_int(&w, r->done);
        portal_json_key(&w, "total");
        portal_json_int(&w, r->size);
        portal_json_key(&w, "apps");
        portal_json_array(&w);
        if (r->offer) {
            portal_json_object(&w);
            portal_json_key(&w, "state");
            portal_json_string(&w, r->offer);
            portal_json_key(&w, "id");
            portal_json_string(&w, r->id);
            portal_json_key(&w, "name");
            portal_json_string(&w, r->name);
            portal_json_key(&w, "summary");
            portal_json_string(&w, r->summary);
            portal_json_key(&w, "version");
            portal_json_string(&w, r->version);
            portal_json_key(&w, "have");
            portal_json_string(&w, r->have);
            portal_json_key(&w, "api");
            portal_json_int(&w, r->requires_api);
            portal_json_key(&w, "size");
            portal_json_int(&w, r->size);
            portal_json_key(&w, "card");
            portal_json_bool(&w, r->card);
            portal_json_key(&w, "card_error");
            portal_json_bool(&w, r->card_error);
            portal_json_key(&w, "card_foreign");
            portal_json_bool(&w, r->card_foreign);
            portal_json_close(&w);
        }
        portal_json_close(&w);
    }
    portal_json_close(&w);
    return portal_json_end(&w);
}
