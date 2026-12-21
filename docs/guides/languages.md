# Texts in more languages

Put the texts of the app into JSON files, one for each language, in a folder `text` next to `app.c`. The build turns them into C, and the user's language decides which one shows.

`text/en.json` is the reference and has every text:

```json text/en.json
{
  "language": "English",
  "empty": "No cups yet",
  "cups_one": "{{count}} cup",
  "cups_other": "{{count}} cups",
  "last": "The last one at {{time}}"
}
```

`text/pl.json` has the same keys. Polish needs three plural forms where English has two:

```json text/pl.json
{
  "language": "Polski",
  "empty": "Jeszcze nic",
  "cups_one": "{{count}} kubek",
  "cups_few": "{{count}} kubki",
  "cups_many": "{{count}} kubków",
  "last": "Ostatni o {{time}}"
}
```

Include `text.h`, which the simulator and the package builder make from these files:

```c
#include <string.h>

#include "sumios.h"
#include "text.h"

typedef struct {
    int cups;
    char time[8];
} cups_t;

static void open(void *app, int64_t now)
{
    cups_t *c = app;
    (void)now;
    c->cups = 3;
    strcpy(c->time, "14:05");
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    cups_t *c = app;
    (void)now;
    if (key->code != OS_KEY_ENTER)
        return false;
    c->cups += key->kind == OS_PRESS;
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    const cups_t *c = app;
    const char *language = os_language();
    gfx_style_t style = {os_font(OS_FONT_15_BOLD), GFX_LEFT, 0, {0xFFFF, 255}};
    char line[64];
    (void)now;
    gfx_clear(s, 0);
    if (!c->cups) {
        const char *empty = text_in(language, TEXT_EMPTY);
        gfx_text(s, 12, 40, empty, strlen(empty), &style);
        return OS_NEVER;
    }
    text_cups(language, line, sizeof line, c->cups);
    gfx_text(s, 12, 40, line, strlen(line), &style);
    text_last(language, line, sizeof line, c->time);
    gfx_text(s, 12, 64, line, strlen(line), &style);
    return OS_NEVER;
}

const os_app_t app_cups = {SUMIOS_API, sizeof(cups_t), open, close, key, draw};
```

- A plain text becomes a constant: `"empty"` is `TEXT_EMPTY`, and `text_in(language, TEXT_EMPTY)` gives it.
- A text with a placeholder or a plural becomes a function: `"last"` is `text_last(language, out, size, time)`. Do not join pieces of sentences yourself. The order of words changes between languages.
- `{{time}}` takes a text and `{{count}}` a whole number, also written `{{n, number}}`. A count that can be a fraction is `{{count, fraction}}` and takes the text to show, such as `"1,5"`.

A text that is missing in a translation shows in English. A wrong key, a missing plural form or a letter the fonts lack stops the build with the file, the key and the reason. [Translating](../translating.md) has the whole format and which languages work.

## Leave room

Polish is often longer than English. Cut what may not fit with [`gfx_text_ellipsis`](../reference/gfx-text.md#gfx_text_ellipsis), and look at every screen in every language: the simulator has a **Language** list, and a [test](test-an-app.md) calls `stage_language("pl")` before it opens the app.

The name under the icon is translated in [`app.json`](../reference/app-json.md): `"names": {"pl": "Kubki"}`.
