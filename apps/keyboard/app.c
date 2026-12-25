/* HID usage codes, with the physical US key layout. Every down report
 * has a matching release, also when the user changes mode or leaves. */
#include "../common/ui.h"
enum { TYPE, MOUSE, SLIDES, SHORTCUTS };
enum { CYAN = 0x1fc2cc, DARK = 0x002729, RING = 0x17aeb7 };
typedef struct {
    int screen, transport, minutes, slot, dx, dy;
    int64_t started, elapsed, last, until;
    bool running, gyro, wired_only;
    uint8_t bytes[8], buttons;
    unsigned modifiers;
    char key[12];
    const char *error;
} keys_t;
static int usage(int c, bool *shift)
{
    if (c >= 'A' && c <= 'Z') {
        *shift = true;
        c = lower(c);
    }
    if (c >= 'a' && c <= 'z')
        return 4 + c - 'a';
    if (c >= OS_KEY_UP && c <= OS_KEY_RIGHT)
        return (int[]){82, 81, 80, 79}[c - OS_KEY_UP];
    if (c == OS_KEY_ENTER)
        return 40;
    if (c == OS_KEY_ESC)
        return 41;
    if (c == OS_KEY_BACKSPACE)
        return 42;
    if (c == OS_KEY_TAB)
        return 43;
    if (c == OS_KEY_DELETE)
        return 76;
    if (c == ' ')
        return 44;
    static const char normal[] = "1234567890-=[]\\;'`,./";
    static const char upper[] = "!@#$%^&*()_+{}|:\"~<>?";

    if (c < 1 || c >= 127)
        return 0;
    const char *at = strchr(normal, c);
    int index;
    if (at)
        index = (int)(at - normal);
    else {
        at = strchr(upper, c);
        if (!at)
            return 0;
        index = (int)(at - upper);
        *shift = true;
    }
    return index < 10 ? 30 + index : index < 15 ? 45 + index - 10 : 51 + index - 15;
}
static void release(keys_t *a)
{
    memset(a->bytes, 0, sizeof a->bytes);
    os_hid_send(1, a->bytes, 8);
    os_hid_send(2, a->bytes, 4);
    a->buttons = 0;
}
static void open_app(void *app, int64_t now)
{
    keys_t *a = app;
    a->transport = OS_HID_BLE;
    a->minutes = 20;
    a->last = now;
    a->wired_only = !os_hid(a->transport);
    os_typing(true);
}
static void close_app(void *app)
{
    release(app);
    os_hid(OS_HID_OFF);
    os_typing(false);
}
/* Russian letters in physical QWERTY order: a host with the Russian layout
 * turns these US usages into Cyrillic. */
static const uint16_t ru_lower[33] = {0x0439,0x0446,0x0443,0x043a,0x0435,0x043d,0x0433,0x0448,0x0449,0x0437,0x0445,0x044a,0x0444,0x044b,0x0432,0x0430,0x043f,0x0440,0x043e,0x043b,0x0434,0x0436,0x044d,0x044f,0x0447,0x0441,0x043c,0x0438,0x0442,0x044c,0x0431,0x044e,0x0451};
static const uint16_t ru_upper[33] = {0x0419,0x0426,0x0423,0x041a,0x0415,0x041d,0x0413,0x0428,0x0429,0x0417,0x0425,0x042a,0x0424,0x042b,0x0412,0x0410,0x041f,0x0420,0x041e,0x041b,0x0414,0x0416,0x042d,0x042f,0x0427,0x0421,0x041c,0x0418,0x0422,0x042c,0x0411,0x042e,0x0401};
static const char ru_us[] = "qwertyuiop[]asdfghjkl;'zxcvbnm,.`";

static void send_key(keys_t *a, const os_key_t *k, int code, int mods, int64_t now)
{
    bool shift = false;
    if (code >= 128 && code < OS_KEY_UP) {
        for (unsigned i = 0; i < 33; i++)
            if (ru_lower[i] == code || ru_upper[i] == code) {
                shift = ru_upper[i] == code;
                code = ru_us[i];
                break;
            }
    }
    static const char *const accented = "ąćęłńóśźżĄĆĘŁŃÓŚŹŻ";
    if (code >= 128 && code < OS_KEY_UP) {
        const char *at = accented, *end = at + strlen(at);
        for (int i = 0; at < end; i++)
            if (gfx_utf8(&at, end) == (uint32_t)code) {
                code = "acelnosxzACELNOSXZ"[i];
                mods |= OS_ALT;
                break;
            }
    }
    int id = usage(code, &shift);
    if (!id)
        return;
    if (k->kind == OS_REPEAT)
        return; /* Host key repeat. */
    bool down = k->kind == OS_PRESS;
    for (int i = 2; i < 8; i++) {
        if (a->bytes[i] == id) {
            if (!down)
                a->bytes[i] = 0;
            break;
        }
        if (!a->bytes[i] && down) {
            a->bytes[i] = (uint8_t)id;
            break;
        }
    }
    uint8_t mask = (mods & OS_CTRL ? 1 : 0) | ((mods & OS_SHIFT) || shift ? 2 : 0) |
                   (mods & OS_ALT ? 64 : 0) | (mods & OS_OPT ? 8 : 0);
    a->bytes[0] = down ? mask : 0;
    if (!os_hid_send(1, a->bytes, 8)) {
        a->error = T(SEND);
        a->until = now + 800000;
        memset(a->bytes, 0, sizeof a->bytes);
    }
    if (!down)
        return;
    a->modifiers = mask;
    const char *special = code == ' ' ? "Space"
                          : id == 40  ? "Enter"
                          : id == 42  ? "Back"
                          : id == 43  ? "Tab"
                          : id == 76  ? "Del"
                          : id >= 79  ? "Nav"
                                      : NULL;
    if (special)
        copy_text(a->key, sizeof a->key, special);
    else if (code >= 128 && code < OS_KEY_UP) {
        if (code < 0x800) {
            a->key[0] = (char)(0xc0 | code >> 6);
            a->key[1] = (char)(0x80 | (code & 63));
            a->key[2] = 0;
        } else {
            a->key[0] = (char)(0xe0 | code >> 12);
            a->key[1] = (char)(0x80 | (code >> 6 & 63));
            a->key[2] = (char)(0x80 | (code & 63));
            a->key[3] = 0;
        }
    } else {
        a->key[0] = (char)(code >= 'a' && code <= 'z' ? code - 32 : code);
        a->key[1] = 0;
    }
    a->until = now + 700000;
}
static bool mouse(keys_t *a, int x, int y, int wheel)
{
    uint8_t frame[4] = {a->buttons, (uint8_t)x, (uint8_t)y, (uint8_t)wheel};
    return os_hid_send(2, frame, 4);
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    keys_t *a = app;
    int c = lower(k->code);
    bool press = k->kind == OS_PRESS;
    if (c == OS_KEY_ESC)
        return false;
    if (c == OS_KEY_TAB && !(k->held & OS_FN)) {
        if (press) {
            release(a);
            a->screen = step(a->screen, 1, 4);
            a->key[0] = 0;
            a->error = NULL;
            os_typing(a->screen == TYPE);
        }
        return true;
    }
    if (c == 'u' && (k->held & OS_CTRL)) {
        if (press) {
            release(a);
            if (a->wired_only && a->transport == OS_HID_USB) {
                os_hid(OS_HID_OFF);
                a->transport = OS_HID_OFF;
                a->error = NULL;
                return true;
            }
            a->transport = a->transport == OS_HID_USB ? OS_HID_BLE : OS_HID_USB;
            if (!os_hid(a->transport)) {
                a->transport = OS_HID_BLE;
                os_hid(a->transport);
                a->error = T(USB_OFF);
                a->until = now + 1800000;
            } else
                a->error = NULL;
        }
        return true;
    }
    if (press)
        a->error = NULL;
    if (a->screen == TYPE)
        send_key(a, k, k->code, k->held, now);
    else if (a->screen == MOUSE) {
        if (c == 'g' && press)
            a->gyro = !a->gyro;
        if (c == ' ' || c == OS_KEY_ENTER) {
            uint8_t b = c == ' ' ? 1 : 2;
            if (press)
                a->buttons |= b;
            else if (k->kind == OS_RELEASE)
                a->buttons &= (uint8_t)~b;
            mouse(a, 0, 0, 0);
        } else if (k->kind != OS_RELEASE) {
            int d = arrow(c);
            if (d)
                mouse(a, c == OS_KEY_LEFT || c == OS_KEY_RIGHT ? 8 * d : 0,
                      c == OS_KEY_UP || c == OS_KEY_DOWN ? 8 * d : 0, 0);
            if (c == 'w' || c == 's')
                mouse(a, 0, 0, c == 'w' ? 1 : -1);
        }
    } else if (a->screen == SLIDES) {
        if (c == OS_KEY_LEFT || c == OS_KEY_RIGHT)
            send_key(a, k, c, 0, now);
        if (c == ' ' && press) {
            if (a->running)
                a->elapsed += now - a->started;
            a->started = now;
            a->running = !a->running;
        }
        if (c == 'r' && press) {
            a->elapsed = 0;
            a->running = false;
        }
        if ((c == OS_KEY_DOWN || c == OS_KEY_UP) && k->kind != OS_RELEASE)
            a->minutes = 1 + step(a->minutes - 1, -arrow(c), 99);
    } else if (arrow(c) && k->kind != OS_RELEASE)
        a->slot = step(a->slot, arrow(c), 4);
    else if (c == OS_KEY_ENTER)
        send_key(a, k, "cvza"[a->slot], OS_CTRL, now);
    return true;
}
static int speed(int v)
{
    if (v >= -1 && v <= 1)
        return 0;
    return v > 18 ? 18 : v < -18 ? -18 : v;
}
static void symbol(gfx_surface_t *s, bool usb)
{
    if (usb) {
        R(228, 24, "USB", CaptionB, DARK);
        return;
    }
    line(s, 220, 10, 220, 25, 1.8, DARK);
    line(s, 220, 10, 224, 14, 1.8, DARK);
    line(s, 224, 14, 215, 22, 1.8, DARK);
    line(s, 220, 25, 224, 21, 1.8, DARK);
    line(s, 224, 21, 215, 13, 1.8, DARK);
}
static void cap(gfx_surface_t *s, int x, int w, const char *t)
{
    box(s, x, 48, w, 52, 12, 0x066e75);
    box(s, x, 44, w, 52, 12, DARK);
    C(x + w / 2, 76, t, Medium, WHITE);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    keys_t *a = app;
    os_hid_t state;
    os_hid_state(&state);
    bool usb = a->transport == OS_HID_USB;
    if (a->error && now >= a->until)
        a->error = NULL;
    if (!state.online || a->error) {
        memset(a->bytes, 0, sizeof a->bytes);
        a->buttons = 0;
        const char *info = usb ? (state.failed ? T(USB_OFF) : T(USB))
                               : a->wired_only ? T(WIRED) : T(PAIR);
        message(s, CYAN, DARK, a->error ? a->error : info, a->wired_only ? T(TOGGLE) : T(SWITCH));
        symbol(s, usb || a->wired_only);
        return now + 200000;
    }
    clear(s, CYAN);
    if (a->screen == TYPE) {
        fit(12, 25,
            usb                                                         ? T(KEYBOARD)
            : *state.peer && valid_utf8(state.peer, strlen(state.peer)) ? state.peer
                                                                        : T(KEYBOARD),
            Title, DARK, 190);
        if (*a->key && now < a->until) {
            const char *mod = a->modifiers & 1    ? "Ctrl"
                              : a->modifiers & 8  ? "Cmd"
                              : a->modifiers & 64 ? "Alt"
                              : a->modifiers & 2  ? "Shift"
                                                  : "";
            if (*mod) {
                cap(s, 45, 82, mod);
                cap(s, 139, 56, a->key);
            } else
                cap(s, 77, 86, a->key);
        } else
            cap(s, 77, 86, "Aa");
        L(12, 125, T(HINT), Caption, DARK);
    } else if (a->screen == MOUSE) {
        if (now - a->last >= 18000) {
            os_tilt_t t;
            int16_t v[3];
            a->dx = a->dy = 0;
            if (a->gyro && os_turn(v)) {
                a->dx = speed(-v[2] / 110);
                a->dy = speed(v[0] / 110);
            } else if (os_tilt(&t)) {
                a->dx = speed(t.x / 45);
                a->dy = speed(t.y / 45);
            }
            if (a->dx || a->dy)
                mouse(a, a->dx, a->dy, 0);
            a->last = now;
        }
        L(12, 25, T(MOUSE), Title, DARK);
        ring(s, 120, 62, 38, 23, RING);
        int x = 120 + 2 * a->dx, y = 62 + 2 * a->dy;
        line(s, 120, 62, x, y, 3, DARK);
        circle(s, 120, 62, 2.5, DARK);
        circle(s, x, y, 11, a->buttons ? WHITE : DARK);
        L(12, 125, a->gyro ? T(GYRO) : T(MOVE), Caption, DARK);
        R(228, 125, T(CLICK), Caption, DARK);
    } else if (a->screen == SLIDES) {
        int sec = (int)((a->elapsed + (a->running ? now - a->started : 0)) / 1000000);
        int span = a->minutes * 60;
        fill(s, 0, 0, 240, 135, sec >= span ? 0x89382d : DARK);
        if (sec < span)
            fill(s, sec * 240 / span, 0, 240 - sec * 240 / span, 135, CYAN);
        char b[40];
        snprintf(b, sizeof b, "%02d:%02d", sec / 60 % 100, sec % 60);
        gfx_number_style_t style = {FX(76), GFX_CENTER, true, ink(CYAN)};
        gfx_surface_clip(s, &(gfx_rect_t){0, 0, sec >= span ? 240 : sec * 240 / span, 135});
        L(12, 25, T(PRESENT), Title, CYAN);
        gfx_number(s, FX(120), FX(92), b, &style);
        int split = sec >= span ? 240 : sec * 240 / span;
        gfx_surface_clip(s, &(gfx_rect_t){split, 0, 240 - split, 135});
        L(12, 25, T(PRESENT), Title, DARK);
        gfx_number(s, FX(120), FX(92), b,
                   &(gfx_number_style_t){FX(76), GFX_CENTER, true, ink(DARK)});
        gfx_surface_clip(s, NULL);
        snprintf(b, sizeof b, T(TALK), a->minutes);
        L(12, 122, b, Small, split > 88 ? CYAN : DARK);
    } else {
        L(12, 25, T(SHORTCUTS), Title, DARK);
        for (int i = 0; i < 4; i++) {
            int y = 34 + i * 25;
            if (a->slot == i)
                box(s, 6, y, 228, 24, 8, DARK);
            L(16, y + 17, ((const char *[]){T(COPY), T(PASTE), T(UNDO), T(ALL)}[i]), RowB,
              a->slot == i ? WHITE : DARK);
            R(224, y + 17, ((const char *[]){"Ctrl C", "Ctrl V", "Ctrl Z", "Ctrl A"}[i]), Small,
              a->slot == i ? CYAN : DARK);
        }
    }
    if (a->screen != MOUSE)
        symbol(s, usb);
    return now + (a->screen == MOUSE ? 20000 : 100000);
}
const os_app_t app_keyboard = {SUMIOS_API, sizeof(keys_t), open_app, close_app, key, draw};
