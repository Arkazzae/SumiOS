#include "system/listing.h"

#include <string.h>

#include "store_summaries.h"

/* What a version has to say. */
enum { VERSION = 1, API = 2, SIZE = 4, SHA256 = 8, FILE_ = 16, ALL = 31 };

/* Copies a string that fits `size` bytes with its end. */
static bool copy(char *out, size_t size, const char *text, size_t n)
{
    if (n >= size)
        return false;
    memcpy(out, text, n + 1);
    return true;
}

static bool id_ok(const char *id)
{
    if (!*id)
        return false;
    for (; *id; id++)
        if (!((*id >= 'a' && *id <= 'z') || (*id >= '0' && *id <= '9') || *id == '-'))
            return false;
    return true;
}

static int nibble(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool hex(uint8_t out[32], const char *text, size_t n)
{
    if (n != 64)
        return false;
    for (int i = 0; i < 32; i++) {
        int hi = nibble(text[2 * i]), lo = nibble(text[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return true;
}

static int sextet(char c)
{
    return c >= 'A' && c <= 'Z'   ? c - 'A'
           : c >= 'a' && c <= 'z' ? c - 'a' + 26
           : c >= '0' && c <= '9' ? c - '0' + 52
           : c == '+'             ? 62
           : c == '/'             ? 63
                                  : -1;
}

/* Adds the bytes of one piece of base64 to the icon. Padding only at its end. */
static bool base64(link_app_t *a, const char *text, size_t n)
{
    if (n % 4)
        return false;
    for (size_t i = 0; i < n; i += 4) {
        uint32_t v = 0;
        int pad = 0;
        for (int k = 0; k < 4; k++) {
            int s = sextet(text[i + k]);
            if (text[i + k] == '=' && i + 4 == n && k >= 2) {
                pad++;
                s = 0;
            } else if (s < 0 || pad) {
                return false;
            }
            v = v << 6 | (uint32_t)s;
        }
        if (a->icon_size + 3 - pad > LINK_APP_ICON_MAX)
            return false;
        for (int k = 0; k < 3 - pad; k++)
            a->icon[a->icon_size++] = (uint8_t)(v >> (16 - 8 * k));
    }
    return true;
}

/* An address that the device fetches: relative to the index, or over https. */
static bool file_ok(const char *file)
{
    return *file && (!strstr(file, "://") || !strncmp(file, "https://", 8));
}

static void version_end(listing_reader_t *r, link_app_t *a)
{
    bool runs = r->api_of >= 1 && r->api_of <= r->api;
    if (!r->good || r->fields != ALL)
        return;
    if (a && !r->chosen && (runs || !r->seen)) {
        memcpy(a->version, r->version, sizeof a->version);
        memcpy(a->sha256, r->sha256, sizeof a->sha256);
        memcpy(a->file, r->file, sizeof a->file);
        a->size = r->size;
        a->api = (uint16_t)r->api_of;
    }
    r->seen = true;
    r->chosen |= runs;
}

static void app_end(listing_reader_t *r, link_app_t *a)
{
    if (!r->app_ok || !r->seen || !r->valid_id || !r->has_name)
        return;
    r->total++;
    if (r->wanted) {
        if (!r->matches)
            return;
        if (r->count)
            r->duplicate = true;
    }
    if (!a)
        return;
    /* The current public index has only English descriptions. Translate only
     * known, unchanged text, using the existing buffer of a retained offer. */
    if (!r->localized && !strcmp(r->language, "pl")) {
        for (size_t i = 0; i < sizeof store_summaries / sizeof *store_summaries; i++) {
            if (!strcmp(a->id, store_summaries[i].id) && !strcmp(a->summary, store_summaries[i].en)) {
                const char *pl = store_summaries[i].pl;
                copy(a->summary, sizeof a->summary, pl, strlen(pl));
                break;
            }
        }
    }
    const uint8_t *icon = a->icon;
    if (!r->icon_ok ||
        (a->icon_size && catalog_icon_end(icon, icon + a->icon_size) != icon + a->icon_size))
        a->icon_size = 0;
    r->count++;
}

/* A field of a version, at level 5. */
static void version_field(listing_reader_t *r, const char *key, json_kind_t kind, const char *text,
                          size_t n)
{
    static const char *const keys[] = {"version", "api", "size", "sha256", "file"};
    int f = 0;
    while (f < 5 && strcmp(key, keys[f]))
        f++;
    if (f == 5)
        return;
    bool ok = kind == (f == 1 || f == 2 ? JSON_NUMBER : JSON_STRING);
    if (ok && f == 0)
        ok = copy(r->version, sizeof r->version, text, n) && n;
    else if (ok && f == 1)
        ok = json_whole(text, 0xffff, &r->api_of);
    else if (ok && f == 2)
        ok = json_whole(text, CATALOG_PAGES_MAX * OS_APP_PAGE, &r->size) && r->size;
    else if (ok && f == 3)
        ok = hex(r->sha256, text, n);
    else if (ok)
        ok = copy(r->file, sizeof r->file, text, n) && file_ok(r->file);
    r->good &= ok;
    r->fields |= (uint8_t)(1 << f);
}

static bool event(void *context, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    listing_reader_t *r = context;
    /* Outside the window, validate the same fields without an extra offer buffer. */
    link_app_t *a = r->total >= r->skip && r->count < r->max ? &r->apps[r->count] : NULL;
    uint32_t format;
    if (j->depth == 1 && !strcmp(json_key(j), "format"))
        r->format =
            kind == JSON_NUMBER && json_whole(text, 255, &format) && format == LISTING_FORMAT;
    if (j->depth < 2 || strcmp(j->key[1], "apps") || (j->depth > 2 && !r->active))
        return true;
    const char *key = json_key(j), *above = j->key[j->depth - 1];
    switch (j->depth) {
    case 2:
        if (kind == JSON_OBJECT) {
            if (a)
                memset(a, 0, sizeof *a);
            r->active = true;
            r->matches = r->valid_id = r->has_name = false;
            r->named = r->localized = r->seen = r->chosen = false;
            r->app_ok = r->icon_ok = true;
        } else if (kind == JSON_CLOSE && r->active) {
            r->active = false;
            app_end(r, a);
        }
        break;
    case 3:
        if (kind != JSON_STRING)
            break;
        if (!strcmp(key, "id")) {
            r->valid_id = n < sizeof a->id && id_ok(text);
            r->matches = r->wanted && !strcmp(r->wanted, text);
            r->app_ok &= n < sizeof a->id;
            if (a)
                copy(a->id, sizeof a->id, text, n);
        } else if (!strcmp(key, "summary")) {
            r->app_ok &= n < sizeof a->summary;
            if (a && !r->localized)
                copy(a->summary, sizeof a->summary, text, n);
        } else if (!strcmp(key, "name") && !r->named) {
            r->has_name = n && *text;
            r->app_ok &= n < sizeof a->name;
            if (a)
                copy(a->name, sizeof a->name, text, n);
        }
        break;
    case 4:
        if (!strcmp(above, "names") && kind == JSON_STRING && !strcmp(key, r->language)) {
            r->named = n < sizeof a->name;
            r->has_name = n && *text;
            r->app_ok &= r->named;
            if (a)
                copy(a->name, sizeof a->name, text, n);
        } else if (!strcmp(above, "summaries") && kind == JSON_STRING && !strcmp(key, r->language)) {
            if (a && copy(a->summary, sizeof a->summary, text, n))
                r->localized = true;
        } else if (!strcmp(above, "versions") && kind == JSON_OBJECT) {
            r->fields = 0;
            r->good = true;
            if (a && !r->chosen) {
                a->icon_size = 0;
                r->icon_ok = true;
            }
        } else if (!strcmp(above, "versions") && kind == JSON_CLOSE) {
            version_end(r, a);
        }
        break;
    case 5:
        if (!strcmp(j->key[3], "versions"))
            version_field(r, key, kind, text, n);
        break;
    case 6:
        if (a && !r->chosen && !strcmp(j->key[3], "versions") && !strcmp(above, "icon"))
            r->icon_ok &= kind == JSON_STRING && base64(a, text, n);
        break;
    }
    return true;
}

void listing_start(listing_reader_t *r, link_app_t *apps, int max, const char *language,
                   unsigned api)
{
    listing_page(r, apps, max, 0, language, api);
}

void listing_select(listing_reader_t *r, link_app_t *app, const char *id,
                    const char *language, unsigned api)
{
    listing_start(r, app, 1, language, api);
    r->wanted = id;
}

void listing_page(listing_reader_t *r, link_app_t *apps, int max, uint32_t skip,
                  const char *language, unsigned api)
{
    *r = (listing_reader_t){.apps = apps,
                            .max = max > 0 && max <= UINT8_MAX ? (uint8_t)max : 0,
                            .language = language,
                            .api = (uint16_t)api,
                            .skip = skip};
    json_start(&r->json, event, r);
}

bool listing_feed(void *reader, const uint8_t *bytes, size_t size)
{
    listing_reader_t *r = reader;
    if (r->bytes > LISTING_BYTES_MAX || size > LISTING_BYTES_MAX - r->bytes) {
        r->bytes = LISTING_BYTES_MAX + 1;
        return false;
    }
    r->bytes += (uint32_t)size;
    return json_feed(&r->json, bytes, size);
}

int listing_end(listing_reader_t *r)
{
    if (r->bytes > LISTING_BYTES_MAX || r->duplicate || !r->format || !json_end(&r->json))
        return -1;
    return r->count;
}

void listing_compare(link_app_t *apps, int count, const catalog_t *c, unsigned api)
{
    for (link_app_t *a = apps; a < apps + count; a++) {
        int i = catalog_find(c, a->id);
        bool runs = a->api >= 1 && a->api <= api;
        a->have[0] = 0;
        if (i >= 0)
            memcpy(a->have, catalog_app(c, i)->version, sizeof a->have);
        a->state = i < 0 ? (runs ? LINK_APP_NEW : LINK_APP_TOO_NEW)
                   : runs && catalog_compare(a->version, a->have) > 0 ? LINK_APP_UPDATE
                                                                      : LINK_APP_INSTALLED;
    }
}

bool listing_install_start(listing_install_t *in, catalog_t *c, const link_app_t *app,
                           uint32_t *need, uint32_t *most)
{
    *need = (app->size + OS_APP_PAGE - 1) / OS_APP_PAGE;
    int page = catalog_room(c, *need, most);
    if (page < 0)
        return false;
    in->catalog = c;
    in->page = (uint32_t)page;
    in->why = NULL;
    catalog_write_start(&in->writer, in->page, app->size);
    return true;
}

bool listing_install_piece(void *install, const uint8_t *bytes, size_t size)
{
    listing_install_t *in = install;
    in->hash(in->context, bytes, size);
    in->why = catalog_write(in->catalog, &in->writer, bytes, (uint32_t)size);
    return !in->why;
}

const char *listing_install_end(listing_install_t *in, const link_app_t *app,
                                const uint8_t digest[32])
{
    const os_package_t *p =
        (const os_package_t *)(const void *)(in->catalog->flash + in->writer.at);
    if (in->writer.done != in->writer.size)
        return "cut short";
    if (memcmp(digest, app->sha256, 32))
        return "not the file the index names";
    if (strncmp(p->id, app->id, sizeof p->id) ||
        strncmp(p->version, app->version, sizeof p->version))
        return "not the app the index names";
    return catalog_write_end(in->catalog, &in->writer);
}
