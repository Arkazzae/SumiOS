#include "portal/extension.h"

#include <stdio.h>
#include <string.h>

static const struct {
    const char *suffix, *type;
} types[] = {
    {".html", "text/html; charset=utf-8"},     {".js", "text/javascript; charset=utf-8"},
    {".css", "text/css; charset=utf-8"},       {".svg", "image/svg+xml"},
    {".json", "application/json; charset=utf-8"}, {".png", "image/png"},
};

static bool id_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

static bool id_ok(const char *s, size_t n)
{
    if (!n || n >= PORTAL_EXTENSION_ID)
        return false;
    for (size_t i = 0; i < n; i++)
        if (!id_char(s[i]))
            return false;
    return true;
}

/* [a-z0-9][a-z0-9_-]{0,17} and one of the suffixes, as NAME in tools/apps/portal.py. */
static bool name_ok(const char *s, size_t n)
{
    const char *dot = memchr(s, '.', n);
    if (!dot || dot == s || dot - s > 18 || s[0] == '-' || s[0] == '_')
        return false;
    for (const char *c = s; c < dot; c++)
        if (!id_char(*c) && *c != '_')
            return false;
    size_t rest = n - (size_t)(dot - s);
    for (size_t i = 0; i < sizeof types / sizeof *types; i++)
        if (strlen(types[i].suffix) == rest && !memcmp(dot, types[i].suffix, rest))
            return true;
    return false;
}

const char *portal_extension_type(const char *name)
{
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof types / sizeof *types; i++)
        if (!strcmp(dot, types[i].suffix))
            return types[i].type;
    return NULL;
}

bool portal_extension_path(const char *path, size_t size, char id[PORTAL_EXTENSION_ID],
                           char name[PORTAL_EXTENSION_NAME])
{
    if (!path || size < 3 || memcmp(path, "/x/", 3))
        return false;
    const char *start = path + 3, *end = path + size;
    const char *slash = memchr(start, '/', (size_t)(end - start));
    if (!slash)
        return false;
    size_t n = (size_t)(slash - start), m = (size_t)(end - slash - 1);
    if (!id_ok(start, n) || !m || m >= PORTAL_EXTENSION_NAME || !name_ok(slash + 1, m))
        return false;
    memcpy(id, start, n);
    id[n] = 0;
    memcpy(name, slash + 1, m);
    name[m] = 0;
    return true;
}

bool portal_extension_card_name(const char *name, char id[PORTAL_EXTENSION_ID])
{
    size_t n = strlen(name);
    if (n <= 7 || strcmp(name + n - 7, ".portal") || !id_ok(name, n - 7))
        return false;
    memcpy(id, name, n - 7);
    id[n - 7] = 0;
    return true;
}

bool portal_extension_card_path(const char *id, char path[PORTAL_EXTENSION_CARD_PATH])
{
    size_t n = id ? strnlen(id, PORTAL_EXTENSION_ID) : 0;
    if (!id_ok(id, n))
        return false;
    snprintf(path, PORTAL_EXTENSION_CARD_PATH, "/apps/%s.portal", id);
    return true;
}

/* The Portal's own windows, every service client of the system, even one whose window the firmware
 * no longer keeps in the Portal, and the words its service API takes. RESERVED in
 * components/portal/web/ext-bridge.js leaves out the services whose windows are carried. */
static const char *const reserved[] = {
    "screen", "files", "notes", "paint", "store", "settings", "terminal", "launcher",
    "mail", "nami", "news", "docker", "ftp", "ssh", "poll", "cancel",
};

const portal_extension_file_t *portal_extension_carried(const portal_extension_t *window,
                                                        const char *name)
{
    for (uint32_t i = 0; i < window->count; i++)
        if (!strcmp(window->files[i].name, name))
            return &window->files[i];
    return NULL;
}

bool portal_extension_card_id(const char *id, const portal_extension_t *carried, size_t count)
{
    if (!id || !id_ok(id, strnlen(id, PORTAL_EXTENSION_ID)))
        return false;
    for (size_t i = 0; i < sizeof reserved / sizeof *reserved; i++)
        if (!strcmp(id, reserved[i]))
            return false;
    for (size_t i = 0; i < count; i++)
        if (!strcmp(id, carried[i].id))
            return false;
    return true;
}

const char *portal_extension_folder(const char *id, portal_extension_origin_t origin)
{
    bool trusted = origin == PORTAL_EXTENSION_BUILTIN || origin == PORTAL_EXTENSION_OFFICIAL;
    return trusted && id && !strcmp(id, "ftp") ? "/ftp" : NULL;
}

portal_result_t portal_extension_installed(portal_result_t (*shop)(portal_store_request_t *),
                                           portal_store_request_t *r, const char *id)
{
    uint32_t offset = 0;
    /* A page has 32 ids, and the shell lists fewer than 32 pages' worth. The bound only stops a
     * system that keeps answering. */
    for (int pages = 0; pages < 64; pages++) {
        if (!portal_store_offset(r, NULL, 0))
            return PS_INVALID;
        r->offset = offset;
        r->count = r->next = 0;
        portal_result_t got = shop(r);
        if (got != PS_OK)
            return got;
        for (uint32_t i = 0; i < r->count && i < PORTAL_STORE_IDS_PER_PAGE; i++)
            if (!strncmp(r->ids[i], id, sizeof r->ids[i]))
                return PS_OK;
        if (!r->next || r->next <= offset)
            return PS_CONFLICT;
        offset = r->next;
    }
    return PS_CONFLICT;
}

static uint32_t word(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* A text field of `size` bytes: at least one byte, then zeros only. Its length, or 0. */
static size_t field(const uint8_t *p, size_t size)
{
    size_t n = 0;
    while (n < size && p[n])
        n++;
    if (n == size)
        return 0;
    for (size_t i = n; i < size; i++)
        if (p[i])
            return 0;
    return n;
}

bool portal_extension_find(const uint8_t *head, size_t n, uint32_t size, const char *id,
                           const char *name, uint32_t *offset, uint32_t *length)
{
    if (!head || n < PORTAL_EXTENSION_HEAD || n > size || size > PORTAL_EXTENSION_MAX ||
        memcmp(head, "SUPX", 4) || head[4] != 1 || head[5] || word(head + 8) != size ||
        word(head + 44))
        return false;
    unsigned count = head[6] | (unsigned)head[7] << 8;
    uint32_t at = PORTAL_EXTENSION_HEAD + PORTAL_EXTENSION_ROW * count;
    size_t own = field(head + 12, PORTAL_EXTENSION_ID);
    if (!count || count > PORTAL_EXTENSION_FILES || at > n || !id_ok((const char *)head + 12, own) ||
        strlen(id) != own || memcmp(head + 12, id, own) || !field(head + 28, 16))
        return false;
    bool page = false, declared = false, found = false;
    const char *last = "";
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *row = head + PORTAL_EXTENSION_HEAD + PORTAL_EXTENSION_ROW * i;
        const char *file = (const char *)row;
        size_t length_of_name = field(row, PORTAL_EXTENSION_NAME);
        uint32_t from = word(row + 24), bytes = word(row + 28);
        if (!name_ok(file, length_of_name) || strcmp(file, last) <= 0 || from != at || !bytes ||
            bytes > size - at)
            return false;
        page |= !strcmp(file, "index.html");
        declared |= !strcmp(file, "portal.json");
        if (!strcmp(file, name)) {
            *offset = from;
            *length = bytes;
            found = true;
        }
        at += bytes;
        last = file;
    }
    return at == size && page && declared && found;
}
