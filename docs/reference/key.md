# Keys

<!-- frame
typedef struct { int count; size_t length; char text[64]; } state_t;
-->

[`sumios/key.h`](../../sdk/include/sumios/key.h). Keys arrive in the app's [`key`](app.md#key) function.

## os_key_t

```c type
typedef struct {
    uint16_t code;
    uint8_t held;
    os_key_kind_t kind;
} os_key_t;
```

- `code`: a character in Unicode, with Shift and Caps applied, or one of the constants below. The release of a key has the code of its press, even if Shift or the layout changed in between.
- `held`: `OS_SHIFT` (1), `OS_CTRL` (2), `OS_ALT` (4), `OS_OPT` (8) and `OS_FN` (16), added up. These keys send nothing on their own. `OS_CYRILLIC` (32) is not a key, see [below](#two-layouts).
- `kind`: `OS_PRESS` once, `OS_REPEAT` after 350 ms and then every 90 ms while the key is down, `OS_RELEASE` when it goes up. Only the key pressed last repeats.

| Key | `code` |
| --- | --- |
| Enter | `OS_KEY_ENTER` (13) |
| Top left corner | `OS_KEY_ESC` (27) |
| Backspace | `OS_KEY_BACKSPACE` (8) |
| Fn + Backspace | `OS_KEY_DELETE` (127) |
| Tab | `OS_KEY_TAB` (9) |
| `;` `.` `,` `/` | `OS_KEY_UP`, `OS_KEY_DOWN`, `OS_KEY_LEFT`, `OS_KEY_RIGHT`, see [`os_typing`](#os_typing) |
| Alt + a c e l n o s x z | ą ć ę ł ń ó ś ź ż, capitals with Shift |
| Ctrl + c | `'c'`, with `OS_CTRL` in `held` |

Fn + Shift, pressed and let go, turns Caps on and off. G0 never reaches the app, and neither do three letters with Fn and without Ctrl, Alt or Opt. Fn + P takes a [screenshot](../owner/apps.md#screenshots) on the device. While that is written, the app is not drawn and gets no keys. Its own open files and `os_error` stay as they are. Fn + L locks the device once the owner has set a PIN. While it is locked an app gets no key but the release of one that was already down. Fn + N closes the app and opens the notifications.

### Two layouts

When the device speaks Russian, Alt + Shift, pressed and let go, switches text fields between Latin and the ЙЦУКЕН layout, and the screen shows `РУС` or `LAT` for a second. The system remembers the choice for each app until it restarts, and every app starts in Latin. Passwords and 2FA does so each time it opens. With [`os_typing`](#os_typing) on, Cyrillic comes as `code` U+0410 to U+044F, and Ё and ё as U+0401 and U+0451. `№` is U+2116. With Ctrl, Opt or Alt held a key means its Latin character, so shortcuts need no change.

Some signs are in both layouts on different keys: `.` is on the key of `/` in Cyrillic. `OS_CYRILLIC` in `held` says that the character is from the Cyrillic layout. Few apps need it, since a text field takes the character as it comes. Systems before 0.1.0-alpha.9 never set it.

Compare letters in both cases, because Caps may be on:

```c
if (key->kind == OS_PRESS && (key->code == 'r' || key->code == 'R')) {
    a->count = 0;
    return true;
}
return false;
```

## os_typing

```c
void os_typing(bool on);
```

Says whether the user is typing text. It is off when an app opens.

| Key | Off | On |
| --- | --- | --- |
| `;` `.` `,` `/` | Arrows | Characters |
| Fn + `;` `.` `,` `/` | Arrows | Arrows, with `OS_FN` in `held` |
| Top left corner | Esc | Esc |
| Fn + top left corner | `` ` `` | `` ` ``, in Cyrillic ё |

Turn it on while a text field has the focus and off when it loses it.

## os_key_text

```c
static inline size_t os_key_text(const os_key_t *key, char out[3])
```

Turns a key into the UTF-8 to add to a text field.

**Returns** 1 to 3, the bytes in `out`, without a zero at the end. It returns 0 for a key that types nothing: a release, Enter, Backspace, an arrow, or a character with Ctrl or Opt, or with Alt when there is no accent.

```c
char typed[3];
size_t n = os_key_text(key, typed);
if (n && a->length + n < sizeof a->text) {
    memcpy(a->text + a->length, typed, n);
    a->length += n;
}
```
