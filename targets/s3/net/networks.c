/* See networks.h. The manager keeps the list and its rules. */
#include "networks.h"
#include "../vault.h"
#include "../wifi/manager.h"
#include "portal/json.h"
#include "portal/path.h"
#include <string.h>

#ifdef S3_WIFI_SHOWN

bool networks_there(void)
{
    return true;
}

/* A name is any bytes, so its id is their digits. */
static void hex(char *out, const link_name_t *name)
{
    for (unsigned i = 0; i < name->len; ++i) {
        uint8_t c = (uint8_t)name->bytes[i];
        *out++ = "0123456789abcdef"[c >> 4];
        *out++ = "0123456789abcdef"[c & 15];
    }
    *out = 0;
}

size_t networks_list(void *out, size_t room)
{
    portal_json_t w;
    portal_json_start(&w, out, room);
    portal_json_object(&w);
    portal_json_key(&w, "max");
    portal_json_int(&w, LINK_KNOWN_MAX);
    portal_json_key(&w, "networks");
    portal_json_array(&w);
    link_name_t name;
    bool locked;
    for (unsigned i = 0; s3_wifi_known(i, &name, &locked); ++i) {
        char id[2 * LINK_NAME_MAX + 1];
        hex(id, &name);
        portal_json_object(&w);
        portal_json_key(&w, "id");
        portal_json_string(&w, id);
        portal_json_key(&w, "name");
        portal_json_bytes(&w, name.bytes, name.len);
        portal_json_key(&w, "locked");
        portal_json_bool(&w, locked);
        portal_json_close(&w);
    }
    portal_json_close(&w);
    portal_json_close(&w);
    return portal_json_end(&w);
}

void network_shown(char *out, size_t room)
{
    static const char start[] = "\"usb\":false,\"wifi\":", none[] = "null";
    memcpy(out, start, sizeof start);
    char *at = out + sizeof start - 1;
    room -= sizeof start; /* With the zero at the end. */
    s3_wifi_net_t net;
    size_t n = 0;
    if (s3_wifi_joined(&net)) {
        portal_json_t w;
        portal_json_start(&w, at, room);
        portal_json_object(&w);
        portal_json_key(&w, "name");
        portal_json_bytes(&w, net.name.bytes, net.name.len);
        portal_json_key(&w, "bars");
        portal_json_int(&w, s3_wifi_bars());
        portal_json_close(&w);
        n = portal_json_end(&w);
        at[n] = 0;
    }
    if (!n)
        memcpy(at, none, sizeof none);
}

static networks_t said(s3_wifi_kept_t kept, networks_t bad)
{
    switch (kept) {
    case S3_WIFI_KEPT: return NETWORKS_DONE;
    case S3_WIFI_FULL: return NETWORKS_MANY;
    case S3_WIFI_UNSAVED: return NETWORKS_UNSAVED;
    default: return bad;
    }
}

networks_t networks_keep(void *body, size_t size)
{
    char text[LINK_NAME_MAX + 1], password[LINK_PASSWORD_MAX + 1];
    portal_field_t fields[] = {
        {.name = "name", .text = text, .room = sizeof text},
        {.name = "password", .text = password, .room = sizeof password},
    };
    bool read = portal_read_form(body, size, fields, 2);
    vault_wipe(body, size);
    networks_t done = NETWORKS_INVALID;
    if (read && fields[0].given) {
        link_name_t name = {.len = (uint8_t)strlen(text)};
        memcpy(name.bytes, text, name.len);
        /* What did not fit is empty now, and an empty password means none. */
        done = fields[1].size >= sizeof password ? NETWORKS_BAD : said(s3_wifi_remember(&name, password), NETWORKS_BAD);
    }
    vault_wipe(password, sizeof password);
    return done;
}

static int digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

networks_t networks_forget(const portal_route_t *r)
{
    char id[2 * LINK_NAME_MAX + 1];
    size_t size;
    switch (portal_query(r->query, r->query_size, "id", id, sizeof id, &size)) {
    case PORTAL_QUERY_MISSING: return NETWORKS_INVALID;
    case PORTAL_QUERY_BAD: return NETWORKS_MISSING;
    default: break;
    }
    link_name_t name = {.len = (uint8_t)(size / 2)};
    for (size_t i = 0; i < size; ++i) {
        int v = digit(id[i]);
        if (size % 2 || v < 0)
            return NETWORKS_MISSING;
        name.bytes[i / 2] = (char)((uint8_t)name.bytes[i / 2] << 4 | v);
    }
    return said(s3_wifi_forget(&name), NETWORKS_MISSING);
}

#else

bool networks_there(void) { return false; }
size_t networks_list(void *out, size_t room) { (void)out, (void)room; return 0; }
void network_shown(char *out, size_t room) { (void)room; *out = 0; }
networks_t networks_keep(void *body, size_t size) { vault_wipe(body, size); return NETWORKS_MISSING; }
networks_t networks_forget(const portal_route_t *r) { (void)r; return NETWORKS_MISSING; }

#endif
