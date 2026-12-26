/* Paths, small files that are replaced whole, and what the reader knows about each book. */
#include <stdio.h>
#include <string.h>

#include "reader.h"

/* FNV-1a. */
uint32_t hash(const void *data, size_t size, uint32_t h)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < size; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

uint32_t sum(const void *data, size_t size)
{
    return hash(data, size, HASH_START) ^ 0x5EED;
}

void cache_path(char *out, uint32_t book, const char *name)
{
    if (name)
        snprintf(out, PATH_MAX_, "/books/.reader/%08lx/%s", (unsigned long)book, name);
    else
        snprintf(out, PATH_MAX_, "/books/.reader/%08lx", (unsigned long)book);
}

trouble_t card_trouble(void)
{
    os_error_t e = os_error();
    return e == OS_NO_CARD ? NO_CARD : e == OS_FULL ? CARD_FULL : BROKEN;
}

bool replace_file(const char *path, const void *data, size_t size)
{
    char new_path[PATH_MAX_ + 4];
    snprintf(new_path, sizeof new_path, "%s.new", path);
    os_file_t *f = os_open(new_path, OS_WRITE);
    if (!f)
        return false;
    bool written = os_write(f, data, size);
    if (!os_close(f) || !written)
        return false;
    if (!os_remove(path) && os_error() != OS_NOT_FOUND)
        return false;
    return os_rename(new_path, path);
}

static bool read_exactly(const char *path, void *data, size_t size)
{
    os_file_t *f = os_open(path, OS_READ);
    if (!f)
        return false;
    size_t got = os_read(f, data, size);
    uint8_t more;
    bool longer = got == size && os_read(f, &more, 1) == 1;
    os_close(f);
    return got == size && !longer;
}

/* A swap that was cut short leaves name.new, whole or not. A whole one is taken when the old file
 * is gone; the caller checks what it reads. */
bool load_file(const char *path, void *data, size_t size)
{
    char new_path[PATH_MAX_ + 4];
    if (read_exactly(path, data, size))
        return true;
    snprintf(new_path, sizeof new_path, "%s.new", path);
    if (!read_exactly(new_path, data, size))
        return false;
    os_rename(new_path, path);
    return true;
}

bool info_load(uint32_t book, info_t *info)
{
    char path[PATH_MAX_];
    cache_path(path, book, "info");
    if (!load_file(path, info, sizeof *info) ||
        (info->version != INFO_VERSION && info->version != TXT_VERSION) ||
        info->check != sum(info, offsetof(info_t, check)) || !info->stage ||
        info->stage > STAGE_READY) {
        memset(info, 0, sizeof *info);
        return false;
    }
    info->title[TITLE_MAX - 1] = 0;
    info->author[AUTHOR_MAX - 1] = 0;
    return true;
}

bool info_save(uint32_t book, info_t *info)
{
    char path[PATH_MAX_];
    cache_path(path, book, "info");
    info->check = sum(info, offsetof(info_t, check));
    return replace_file(path, info, sizeof *info);
}

static bool ends_with(const char *name, const char *end)
{
    size_t n = strlen(name), e = strlen(end);
    if (n <= e)
        return false;
    for (size_t i = 0; i < e; i++) {
        char c = name[n - e + i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != end[i])
            return false;
    }
    return true;
}

bool is_book(const char *name, bool *txt)
{
    *txt = ends_with(name, ".txt");
    return name[0] != '.' && (*txt || ends_with(name, ".epub"));
}

void title_from_name(char *out, size_t size, const char *name)
{
    size_t n = strlen(name);
    const char *dot = strrchr(name, '.');
    if (dot && dot != name)
        n = (size_t)(dot - name);
    if (n >= size)
        n = size - 1;
    /* Not in the middle of a character. */
    while (n && ((uint8_t)name[n] & 0xC0) == 0x80)
        n--;
    memcpy(out, name, n);
    out[n] = 0;
    for (size_t i = 0; i < n; i++)
        if (out[i] == '_')
            out[i] = ' ';
}
