#include "system/catalog.h"

#include <stddef.h>
#include <string.h>

#include "gfx/path.h"

#define CRC_FROM (offsetof(os_package_t, crc) + 4) /* The checksum covers what follows it. */

enum { APP_STRUCT = 24 }; /* Bytes of an os_app_t in the app. */

static bool terminated(const char *s, size_t n)
{
    return s[0] && memchr(s, 0, n);
}

static bool id_ok(const char *id)
{
    if (!terminated(id, sizeof(((os_package_t *)0)->id)))
        return false;
    for (; *id; id++)
        if (!((*id >= 'a' && *id <= 'z') || (*id >= '0' && *id <= '9') || *id == '-'))
            return false;
    return true;
}

const uint8_t *catalog_icon_end(const uint8_t *p, const uint8_t *end)
{
    static const uint8_t group[] = {0, 2, 2, 4};
    while (p < end) {
        unsigned op = *p >> 6, n = *p & 63;
        p++;
        if (op == GFX_PATH_END)
            return n ? NULL : p;
        if ((op == GFX_PATH_MOVE && n != 1) || (size_t)(end - p) < n * group[op])
            return NULL;
        p += n * group[op];
    }
    return NULL;
}

/* Where the names at `p` end, if they do before `end`: codes of two lower case letters, names that
 * fit `name`. */
static const uint8_t *names_end(const uint8_t *p, const uint8_t *end)
{
    while (p < end && *p) {
        if (end - p < 4 || p[0] < 'a' || p[0] > 'z' || p[1] < 'a' || p[1] > 'z' || p[2])
            return NULL;
        p += 3;
        size_t n = strnlen((const char *)p, (size_t)(end - p));
        if (!n || n >= sizeof(((os_package_t *)0)->name) || n == (size_t)(end - p))
            return NULL;
        p += n + 1;
    }
    return p < end ? p + 1 : NULL;
}

/* Everything but the first word, which is written last. */
static const char *check(const os_package_t *p, uint32_t room, uint32_t have)
{
    const uint8_t *bytes = (const uint8_t *)p;
    if (p->format != OS_PACKAGE_FORMAT)
        return "a package format this system does not know";
    if (p->header < CATALOG_HEADER_MIN || p->header > have || p->size > room ||
        p->size > CATALOG_PAGES_MAX * OS_APP_PAGE)
        return "larger than its room";
    if (p->code < p->header || p->code % 4 || p->code_end < p->code || p->code_end > p->size)
        return "code outside the package";
    uint32_t app = p->app - OS_APP_DATA;
    if (p->app < OS_APP_DATA || app < p->header || app % 4 || app + APP_STRUCT > p->code)
        return "the app's table is not among its constants";
    uint32_t end = p->code < have ? p->code : have, names = os_package_names(p);
    if (p->icon &&
        (p->icon < p->header || p->icon >= end || !catalog_icon_end(bytes + p->icon, bytes + end)))
        return "a broken icon";
    if (!id_ok(p->id) || !terminated(p->name, sizeof p->name) ||
        !terminated(p->version, sizeof p->version) ||
        (names && (names < p->header || names >= end || !names_end(bytes + names, bytes + end))))
        return "a broken name";
    /* A cover is read in place, also beyond what the shelf reads of a file on the card. */
    if (os_package_cover(p) && !catalog_cover_ok(p))
        return "a broken cover";
    return NULL;
}

bool catalog_cover_ok(const os_package_t *p)
{
    uint32_t cover = os_package_cover(p);
    return cover >= p->header && cover % 4 == 0 && cover <= p->code &&
           p->code - cover >= OS_COVER_BYTES && p->code <= p->size;
}

const char *catalog_check(const os_package_t *p, uint32_t room, uint32_t have)
{
    if (have < CATALOG_HEADER_MIN || p->magic != OS_PACKAGE_MAGIC)
        return "not an app";
    return check(p, room, have);
}

uint32_t catalog_icon_size(const os_package_t *p)
{
    const uint8_t *icon = (const uint8_t *)p + p->icon;
    return p->icon ? (uint32_t)(catalog_icon_end(icon, (const uint8_t *)p + p->code) - icon) : 0;
}

uint32_t catalog_names_size(const os_package_t *p)
{
    const uint8_t *names = (const uint8_t *)p + os_package_names(p);
    return os_package_names(p) ? (uint32_t)(names_end(names, (const uint8_t *)p + p->code) - names)
                               : 0;
}

const char *catalog_name_in(const char *names, const char *language)
{
    for (const char *at = names; *at; at += 4 + strlen(at + 3))
        if (at[0] == language[0] && at[1] == language[1] && !language[2])
            return at + 3;
    return NULL;
}

static const struct { const char *id, *ru; } names_ru[] = {
    {"calculator", "Калькулятор"}, {"calendar", "Календарь"}, {"chat", "Чат с ИИ"},
    {"clock", "Часы"}, {"docker", "Docker"}, {"files", "Файлы"}, {"fishing", "Рыбалка"},
    {"ftp", "FTP"}, {"github", "GitHub"}, {"keyboard", "Клавиатура и мышь"},
    {"level", "Уровень"}, {"mail", "Почта"}, {"metronome", "Метроном"}, {"music", "Музыка"},
    {"nami", "Нами"}, {"news", "Новости RSS"}, {"notes", "Заметки"}, {"paint", "Рисование"},
    {"passwords", "Пароли и 2FA"}, {"qr", "QR-коды"}, {"radio", "Радио"}, {"reader", "Читалка"},
    {"recorder", "Диктофон"}, {"remote", "ИК-пульт"}, {"snake", "Змейка"},
    {"spectrum", "Анализатор"}, {"ssh", "SSH"}, {"synth", "Синтезатор"},
    {"terminal", "Терминал"}, {"tuner", "Тюнер"}, {"vpn", "VPN"}, {"weather", "Погода"},
};

const char *catalog_name_for(const char *id, const char *name, const char *language)
{
    if (language && language[0] == 'r' && language[1] == 'u' && !language[2]) {
        for (unsigned i = 0; i < sizeof names_ru / sizeof names_ru[0]; i++)
            if (!strcmp(id, names_ru[i].id))
                return names_ru[i].ru;
    }
    return name;
}

const char *catalog_name(const os_package_t *p, const char *language)
{
    uint32_t names = os_package_names(p);
    const char *name = names ? catalog_name_in((const char *)p + names, language) : NULL;
    return catalog_name_for(p->id, name ? name : p->name, language);
}

uint32_t catalog_crc(uint32_t crc, const void *data, uint32_t size)
{
    const uint8_t *p = data;
    crc = ~crc;
    while (size--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

/* The digits at *s without leading zeros, and how many there are. Moves past them. */
static const char *digits(const char **s, size_t *n)
{
    while (**s == '0')
        (*s)++;
    const char *start = *s;
    while (**s >= '0' && **s <= '9')
        (*s)++;
    *n = (size_t)(*s - start);
    return start;
}

/* Compares the numbers at *a and *b, of any length, and moves past them. No digits is 0. */
static int number(const char **a, const char **b)
{
    size_t m, n;
    const char *x = digits(a, &m), *y = digits(b, &n);
    if (m != n)
        return m < n ? -1 : 1;
    int c = memcmp(x, y, m);
    return (c > 0) - (c < 0);
}

static bool core(char c)
{
    return (c >= '0' && c <= '9') || c == '.';
}

int catalog_compare(const char *a, const char *b)
{
    /* Each turn moves past at least one character of a string that is still in its numbers. */
    while (core(*a) || core(*b)) {
        int c = number(&a, &b);
        if (c)
            return c;
        a += *a == '.';
        b += *b == '.';
    }
    /* A version with a suffix comes before the same one without. */
    if (!*a || !*b)
        return !*a - !*b;
    /* Then character by character, numbers by their value: alpha.9, alpha.10, beta, rc. */
    for (;;) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            int c = number(&a, &b);
            if (c)
                return c;
            continue;
        }
        if (*a != *b)
            return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
        if (!*a)
            return 0;
        a++;
        b++;
    }
}

int catalog_find(const catalog_t *c, const char *id)
{
    for (int i = 0; i < c->count; i++)
        if (!strcmp(catalog_app(c, i)->id, id))
            return i;
    return -1;
}

/* Packages that start in what is about to change are told first. */
static void going(const catalog_t *c, uint32_t at, uint32_t size)
{
    if (!c->going)
        return;
    for (uint32_t page = (at + OS_APP_PAGE - 1) / OS_APP_PAGE;
         page < c->pages && page * OS_APP_PAGE < at + size; page++) {
        const os_package_t *p = (const os_package_t *)(const void *)(c->flash + page * OS_APP_PAGE);
        if (p->magic == OS_PACKAGE_MAGIC)
            c->going(p);
    }
}

static bool erase(const catalog_t *c, uint32_t at, uint32_t size)
{
    going(c, at, size);
    return c->erase(at, size);
}

static bool write(const catalog_t *c, uint32_t at, const void *data, uint32_t size)
{
    going(c, at, size);
    return c->write(at, data, size);
}

void catalog_forget(catalog_t *c, int i)
{
    static const uint32_t zero = 0;
    for (uint32_t page = c->first[i], end = page + catalog_pages(catalog_app(c, i)); page < end;
         page++)
        write(c, page * OS_APP_PAGE, &zero, sizeof zero);
    c->count--;
    memmove(c->first + i, c->first + i + 1, (size_t)(c->count - i));
}

/* Of two copies of one app the newer stays, or the first one if they are the same version. */
static void keep_newer(catalog_t *c)
{
    for (int i = 0; i < c->count; i++) {
        for (int j = i + 1; j < c->count; j++) {
            const os_package_t *a = catalog_app(c, i), *b = catalog_app(c, j);
            if (strcmp(a->id, b->id))
                continue;
            if (catalog_compare(a->version, b->version) < 0) {
                catalog_forget(c, i);
                i--;
                break;
            }
            catalog_forget(c, j);
            j--;
        }
    }
}

void catalog_scan(catalog_t *c)
{
    c->count = 0;
    for (uint32_t page = 0; page < c->pages && c->count < CATALOG_APPS_MAX;) {
        const os_package_t *p = (const os_package_t *)(const void *)(c->flash + page * OS_APP_PAGE);
        uint32_t room = (c->pages - page) * OS_APP_PAGE;
        if (catalog_check(p, room, room)) {
            page++;
            continue;
        }
        c->first[c->count++] = (uint8_t)page;
        page += catalog_pages(p);
    }
    keep_newer(c);
}

int catalog_room(const catalog_t *c, uint32_t count, uint32_t *most)
{
    uint32_t start = 0;
    *most = 0;
    for (int i = 0; i <= c->count; i++) {
        uint32_t end = i < c->count ? c->first[i] : c->pages;
        if (end >= start + count)
            return (int)start;
        *most = end - start > *most ? end - start : *most;
        if (i < c->count)
            start = c->first[i] + catalog_pages(catalog_app(c, i));
    }
    return -1;
}

const char *catalog_write(catalog_t *c, catalog_writer_t *w, const void *bytes, uint32_t n)
{
    const uint8_t *b = bytes;
    if (n > w->size - w->done || w->size > sizeof w->first / sizeof *w->first * OS_APP_PAGE)
        return "larger than it says";
    while (n) {
        uint32_t at = w->done, k = CATALOG_SECTOR - at % CATALOG_SECTOR, skip = 0;
        k = n < k ? n : k;
        if (!(at % CATALOG_SECTOR) && !erase(c, w->at + at, CATALOG_SECTOR))
            return "it could not be written";
        uint8_t *first = (uint8_t *)&w->first[at / OS_APP_PAGE];
        for (uint32_t in = at % OS_APP_PAGE; in + skip < sizeof *w->first && skip < k; skip++)
            first[in + skip] = b[skip];
        if (k > skip && !write(c, w->at + at + skip, b + skip, k - skip))
            return "it could not be written";
        if (at >= CRC_FROM)
            w->sum = catalog_crc(w->sum, b, skip); /* Not in flash yet. */
        uint32_t from = at + skip < CRC_FROM ? CRC_FROM : at + skip;
        if (at + k > from)
            w->sum = catalog_crc(w->sum, c->flash + w->at + from, at + k - from);
        w->done += k;
        b += k;
        n -= k;
    }
    return NULL;
}

const char *catalog_write_end(catalog_t *c, catalog_writer_t *w)
{
    const os_package_t *p = (const os_package_t *)(const void *)(c->flash + w->at);
    if (w->done != w->size || w->first[0] != OS_PACKAGE_MAGIC || p->crc != w->sum ||
        p->size != w->size || check(p, w->size, w->size))
        return "damaged";
    for (uint32_t page = catalog_pages(p); page--;) {
        uint32_t at = page * OS_APP_PAGE, n = w->size - at;
        if (!write(c, w->at + at, &w->first[page], n < sizeof *w->first ? n : sizeof *w->first))
            return "it could not be written";
    }
    return NULL;
}

int catalog_keep(catalog_t *c, uint32_t page)
{
    const os_package_t *p = (const os_package_t *)(const void *)(c->flash + page * OS_APP_PAGE);
    int old = catalog_find(c, p->id);
    if (old >= 0)
        catalog_forget(c, old);
    catalog_scan(c);
    return catalog_find(c, p->id);
}

int catalog_install(catalog_t *c, const void *package, uint32_t size, const char **why)
{
    const os_package_t *p = package;
    *why = catalog_check(p, size, size);
    if (!*why && p->size != size)
        *why = "not the size it says";
    if (!*why && catalog_crc(0, (const uint8_t *)package + CRC_FROM, size - CRC_FROM) != p->crc)
        *why = "damaged";
    if (*why)
        return -1;

    int old = catalog_find(c, p->id);
    if (old >= 0 && catalog_app(c, old)->size == size && !memcmp(catalog_app(c, old), p, size))
        return old;
    uint32_t most;
    int page = catalog_room(c, catalog_pages(p), &most);
    if (page < 0) {
        *why = "no room for it";
        return -1;
    }
    catalog_writer_t w;
    catalog_write_start(&w, (uint32_t)page, size);
    *why = catalog_write(c, &w, package, size);
    if (!*why)
        *why = catalog_write_end(c, &w);
    return *why ? -1 : catalog_keep(c, (uint32_t)page);
}
