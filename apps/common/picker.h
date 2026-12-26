/* A bounded browser for a single type of file on the card. Leave a slot
 * for the optional built-in example. */
#pragma once
#include "ui.h"

enum { PICKS = 32, NIGHT = 0x141b29, SOFT = 0xb3bfd3 };
typedef struct {
    char names[PICKS + 1][OS_NAME_MAX + 1];
    const char *folder, *suffix;
    int count, selected;
    bool example, failed, more, no_card;
    os_folder_t *scan;
} picker_t;

static inline void stop_scan(picker_t *p)
{
    if (p->scan)
        os_folder_close(p->scan);
    p->scan = NULL;
}

static inline void browse(picker_t *p, const char *folder, const char *suffix, const char *example)
{
    stop_scan(p);
    *p = (picker_t){.folder = folder, .suffix = suffix, .example = example != NULL};
    if (example)
        copy_text(p->names[p->count++], OS_NAME_MAX + 1, example);
    p->scan = os_folder_open(folder);
    p->no_card = !p->scan && os_error() == OS_NO_CARD;
}

static inline bool pick_key(picker_t *p, const os_key_t *k)
{
    if (k->kind == OS_RELEASE)
        return true;
    if (p->failed && (k->code == OS_KEY_ESC || k->code == OS_KEY_ENTER)) {
        p->failed = false;
        return true;
    }
    if (lower(k->code) == 'r') {
        char name[OS_NAME_MAX + 1];
        copy_text(name, sizeof name, p->names[0]);
        browse(p, p->folder, p->suffix, p->example ? name : NULL);
    } else if (arrow(k->code))
        p->selected = step(p->selected, arrow(k->code), p->count);
    else
        return false;
    return true;
}

static inline os_file_t *pick_file(picker_t *p, uint32_t *size)
{
    stop_scan(p);
    char path[OS_PATH_MAX + 1];
    os_entry_t e;
    if (!p->count)
        return NULL;
    snprintf(path, sizeof path, "%s/%s", p->folder, p->names[p->selected]);
    if (!os_look(path, &e) || e.folder)
        return NULL;
    *size = e.size;
    return os_open(path, OS_READ);
}

static inline int64_t pick_draw(picker_t *p, gfx_surface_t *s, int64_t now, const char *title,
                                unsigned accent)
{
    for (int i = 0; p->scan && i < 24; i++) {
        os_entry_t e;
        if (!os_folder_next(p->scan, &e)) {
            stop_scan(p);
            break;
        }
        size_t len = strlen(e.name), n = strlen(p->suffix);
        if (e.folder || e.name[0] == '.' || len <= n)
            continue;
        size_t j = 0;
        while (j < n && lower(e.name[len - n + j]) == p->suffix[j])
            j++;
        if (j != n)
            continue;
        if (p->count == PICKS + p->example) {
            p->more = true;
            stop_scan(p);
            break;
        }
        int slot = p->count++;
        while (slot > p->example && strcmp(e.name, p->names[slot - 1]) < 0) {
            memcpy(p->names[slot], p->names[slot - 1], OS_NAME_MAX + 1);
            slot--;
        }
        if (slot <= p->selected && p->selected > 0)
            p->selected++;
        copy_text(p->names[slot], OS_NAME_MAX + 1, e.name);
    }
    clear(s, NIGHT);
    L(12, 21, title, Medium, WHITE);
    char count[28];
    snprintf(count, sizeof count, "%d / %d", p->count ? p->selected + 1 : 0, p->count);
    R(228, 20, count, CaptionB, accent);
    int first = first_row(p->selected, p->count, 3);
    if (p->failed || !p->count) {
        C(120, 65,
          p->failed    ? T(ERROR)
          : p->no_card ? T(NOCARD)
          : p->scan    ? "…"
                       : T(EMPTY),
          RowB, WHITE);
        char pattern[48];
        snprintf(pattern, sizeof pattern, "%s/*%s", p->folder, p->suffix);
        C(120, 88, pattern, Mono, accent);
    } else
        for (int i = 0; i < 3 && first + i < p->count; i++) {
            int idx = first + i, y = 30 + i * 27;
            bool on = idx == p->selected;
            if (on)
                box(s, 7, y, 226, 26, 7, accent);
            fit(15, y + 18, p->names[idx], RowB, on ? NIGHT : WHITE, 209);
        }
    L(12, 127, p->folder, Caption, SOFT);
    R(228, 127, p->more ? T(MORE) : T(REFRESH), CaptionB, SOFT);
    return p->scan ? now : OS_NEVER;
}
