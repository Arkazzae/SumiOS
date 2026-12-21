# Keys and typing

## Choose which keys repeat

A held key sends `OS_PRESS`, then `OS_REPEAT` every 90 ms, then `OS_RELEASE`. Repeating helps when you move or delete. It hurts when Enter confirms something. [QR](../../apps/qr/app.c) sorts this out at the top of `key`:

<!-- frame
typedef struct { int count; int screen; } state_t;
enum { LIST, EDIT };
-->

```c
bool once = key->code == OS_KEY_ENTER || key->code == OS_KEY_ESC || key->code == OS_KEY_TAB;
if (key->kind == OS_RELEASE || (key->kind == OS_REPEAT && once))
    return true;
```

For a game that moves while a key is down, remember the press and clear it at the release. The release has the code of the press, even when Shift changed in between.

## Let Esc go back

Return `false` for Esc on the first screen, and the system closes the app. On any other screen go back one and return `true`:

```c
if (key->code == OS_KEY_ESC) {
    if (a->screen == LIST)
        return false;
    a->screen = LIST;
    return true;
}
```

Arrows are the keys `;` `.` `,` `/`. They arrive as arrows until you call `os_typing(true)`.

## A line to type in

This app edits one line, with a cursor, accents and both ways to delete.

```c
#include <string.h>

#include "sumios.h"

typedef struct {
    char text[64];
    size_t cursor; /* In bytes. */
} line_t;

/* The start of the letter before `at`. Letters after ASCII have 2 to 4 bytes, and every byte but
 * the first is 10xxxxxx. */
static size_t before(const char *text, size_t at)
{
    while (at && (text[--at] & 0xC0) == 0x80)
        ;
    return at;
}

static size_t after(const char *text, size_t at)
{
    if (text[at])
        at++;
    while ((text[at] & 0xC0) == 0x80)
        at++;
    return at;
}

static void cut(line_t *l, size_t from, size_t to)
{
    memmove(l->text + from, l->text + to, strlen(l->text + to) + 1);
    l->cursor = from;
}

static void open(void *app, int64_t now)
{
    (void)app, (void)now;
    os_typing(true);
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    line_t *l = app;
    char typed[3];
    size_t n = os_key_text(key, typed), length = strlen(l->text);
    (void)now;
    if (key->code == OS_KEY_ESC)
        return false;
    if (key->kind == OS_RELEASE)
        return true;
    if (n && length + n < sizeof l->text) {
        memmove(l->text + l->cursor + n, l->text + l->cursor, length - l->cursor + 1);
        memcpy(l->text + l->cursor, typed, n);
        l->cursor += n;
    } else if (key->code == OS_KEY_BACKSPACE) {
        cut(l, before(l->text, l->cursor), l->cursor);
    } else if (key->code == OS_KEY_DELETE) {
        cut(l, l->cursor, after(l->text, l->cursor));
    } else if (key->code == OS_KEY_LEFT) {
        l->cursor = before(l->text, l->cursor);
    } else if (key->code == OS_KEY_RIGHT) {
        l->cursor = after(l->text, l->cursor);
    }
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    const line_t *l = app;
    gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, {0xFFFF, 255}};
    int x = 12 + gfx_text_width(style.font, l->text, l->cursor, 0);
    (void)now;
    gfx_clear(s, 0);
    gfx_text(s, 12, 70, l->text, strlen(l->text), &style);
    gfx_rect(s, x, 56, 2, 18, (gfx_ink_t){gfx_rgb(80, 180, 255), 255});
    return OS_NEVER;
}

const os_app_t app_line = {SUMIOS_API, sizeof(line_t), open, close, key, draw};
```

While `os_typing` is on, the user moves the cursor with Fn and the arrow keys. In an app with several screens, turn it on only while the field has the focus, or the arrows stop working in your lists.

A text longer than the screen has to scroll: [Notes](../../apps/notes/app.c) does it over many lines, [Clock](../../apps/clock/app.c) has a short field with suggestions. All codes are in [Keys](../reference/key.md).
