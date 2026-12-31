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
        portal_json_key(&w, "version");
        portal_json_string(&w, a->version ? a->version : "");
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

bool portal_store_piece(portal_store_request_t *r, const char *query, size_t n, size_t length)
{
    const size_t max = strlen("id=&token=&offset=") + sizeof r->id - 1 + 2 * 10;
    if (!query || !length || length > PORTAL_STORE_PIECE_MAX || n < 3 || n > max ||
        memcmp(query, "id=", 3))
        return false;
    const char *end = query + n, *token = memchr(query + 3, '&', n - 3);
    if (!token || end - token < 7 || memcmp(token, "&token=", 7) ||
        !app_id(r, query + 3, token - (query + 3)))
        return false;
    token += 7;
    const char *offset = memchr(token, '&', end - token);
    return offset && end - offset >= 8 && !memcmp(offset, "&offset=", 8) &&
           number(token, offset - token, &r->token) && r->token &&
           number(offset + 8, end - (offset + 8), &r->offset) && length <= UINT32_MAX - r->offset;
}

bool portal_store_command(portal_store_request_t *r, const char *body, size_t n)
{
    static const struct {
        const char *word;
        portal_store_command_t command;
        bool id, token;
    } words[] = {
        {"select ", WEB_STORE_SELECT, true, false},
        {"install ", WEB_STORE_INSTALL, true, true},
        {"remove ", WEB_STORE_REMOVE, true, true},
        {"stop ", WEB_STORE_STOP, false, true},
    };
    if (!body || n > PORTAL_STORE_BODY)
        return false;
    for (size_t k = 0; k < sizeof words / sizeof *words; k++) {
        size_t start = strlen(words[k].word), i = start;
        if (n <= start || memcmp(body, words[k].word, start))
            continue;
        r->command = words[k].command;
        if (words[k].id) {
            while (i < n && body[i] != ' ')
                i++;
            if (!app_id(r, body + start, i - start))
                return false;
            if (!words[k].token)
                return i == n;
            i++;
        }
        return i < n && number(body + i, n - i, &r->token) && r->token;
    }
    return false;
}
