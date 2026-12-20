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

static bool app_id(portal_store_request_t *r, const char *s, size_t n)
{
    if (!n || n >= sizeof r->id)
        return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c != '-' && !(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'z'))
            return false;
    }
    memcpy(r->id, s, n);
    r->id[n] = 0;
    return true;
}

bool portal_app_open(portal_store_request_t *r, const char *id, size_t n)
{
    r->command = WEB_APP_OPEN;
    return id && app_id(r, id, n);
}

/* Packed icons use the same base64 representation as the Store. Use the end
 * of the HTTP work buffer for scratch space, away from the screen task stack. */
size_t portal_apps_json(void *out, size_t size, const portal_app_t *apps, size_t count,
                        uint32_t next)
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t scratch = (PORTAL_APP_ICON_MAX + 2) / 3 * 4;
    if (size <= scratch || count > PORTAL_APPS_PER_PAGE)
        return 0;
    char *encoded = (char *)out + size - scratch;
    portal_json_t w;
    portal_json_start(&w, out, size - scratch);
    portal_json_object(&w);
    portal_json_key(&w, "next");
    portal_json_int(&w, next);
    portal_json_key(&w, "apps");
    portal_json_array(&w);
    for (size_t i = 0; i < count; i++) {
        const portal_app_t *a = &apps[i];
        portal_json_object(&w);
        portal_json_key(&w, "id");
        portal_json_string(&w, a->id);
        portal_json_key(&w, "name");
        portal_json_string(&w, a->name);
        if (a->icon && a->icon_size && a->icon_size <= PORTAL_APP_ICON_MAX) {
            size_t n = 0;
            for (size_t j = 0; j < a->icon_size; j += 3) {
                size_t left = a->icon_size - j;
                uint32_t bits = (uint32_t)a->icon[j] << 16;
                if (left > 1)
                    bits |= (uint32_t)a->icon[j + 1] << 8;
                if (left > 2)
                    bits |= a->icon[j + 2];
                encoded[n++] = digits[bits >> 18];
                encoded[n++] = digits[(bits >> 12) & 63];
                encoded[n++] = left > 1 ? digits[(bits >> 6) & 63] : '=';
                encoded[n++] = left > 2 ? digits[bits & 63] : '=';
            }
            portal_json_key(&w, "icon");
            portal_json_bytes(&w, encoded, n);
        }
        portal_json_close(&w);
    }
    portal_json_close(&w);
    portal_json_close(&w);
    return portal_json_end(&w);
}

#ifdef SUMIOS_USB_PORTAL
bool portal_store_piece(portal_store_request_t *r, const char *query, size_t n,
                        const void *data, size_t length)
{
    const size_t max = strlen("id=&token=&offset=") + sizeof r->id - 1 + 2 * 10;
    if (!query || !data || !length || length > PORTAL_STORE_PIECE_MAX ||
        n < 3 || n > max || memcmp(query, "id=", 3))
        return false;
    const char *end = query + n, *token = memchr(query + 3, '&', n - 3);
    if (!token || end - token < 7 || memcmp(token, "&token=", 7) ||
        !app_id(r, query + 3, token - (query + 3)))
        return false;
    token += 7;
    const char *offset = memchr(token, '&', end - token);
    if (!offset || end - offset < 8 || memcmp(offset, "&offset=", 8) ||
        !number(token, offset - token, &r->token) || !r->token ||
        !number(offset + 8, end - (offset + 8), &r->offset) ||
        length > UINT32_MAX - r->offset)
        return false;
    r->command = WEB_STORE_PIECE;
    r->chunk = data;
    r->length = length;
    return true;
}
#endif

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
    while (i < n && body[i] != ' ')
        i++;
    if (!app_id(r, body + start, i - start))
        return false;
    if (r->command == WEB_STORE_SELECT)
        return i == n;
    return i < n && number(body + i + 1, n - i - 1, &r->token) && r->token;
}

size_t portal_store_json(void *out, size_t size, const portal_store_request_t *r)
{
    portal_json_t w;
    portal_json_start(&w, out, size);
    portal_json_object(&w);
    if (r->command == WEB_APP_OPEN) {
        portal_json_key(&w, "id");
        portal_json_string(&w, r->id);
    } else if (r->command == WEB_STORE_IDS) {
        if (r->count > PORTAL_STORE_IDS_PER_PAGE)
            return 0;
        portal_json_key(&w, "next");
        portal_json_int(&w, r->next);
        portal_json_key(&w, "ids");
        portal_json_array(&w);
        for (uint32_t i = 0; i < r->count; i++)
            portal_json_string(&w, r->ids[i]);
        portal_json_close(&w);
#ifdef SUMIOS_USB_PORTAL
    } else if (r->command == WEB_STORE_PIECE) {
        portal_json_key(&w, "next");
        portal_json_int(&w, r->offset + r->length);
#endif
    } else {
#ifdef SUMIOS_USB_PORTAL
        if (r->usb) {
            portal_json_key(&w, "usb");
            portal_json_bool(&w, true);
        }
#endif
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
#ifdef SUMIOS_USB_PORTAL
            if (r->usb) {
                portal_json_key(&w, "file");
                portal_json_string(&w, r->file);
                portal_json_key(&w, "sha256");
                portal_json_string(&w, r->sha256);
            }
#endif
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
