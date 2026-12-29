/* Types the result into a computer, as a Bluetooth or USB keyboard. Nothing is sent before Enter on
 * a screen that shows a connected computer, and every key that goes down comes up again. */
#pragma once
#include "../common/hid_keys.h"
#include "serve.h"

enum {
    COMES_BACK = 1200000, /* A paired computer is back in a third of this. Nothing is said before. */
    GAP = 1000000,        /* No picture for longer: something came in front, such as the lock. */
    BRIEF = 400000,       /* Longer than between two pictures, shorter than a PIN takes. */
    NO_ANSWER = 3000000,  /* The queue takes nothing for this long. */
    COLLECTED = 100000,   /* Until the computer has the last report. Before it, nothing is let go or done. */
    TRIES = 2,            /* USB may still be closing after the last time, for less than COLLECTED. */
};

/* The next character from byte `at`. A line end is Enter, however it is written. */
static uint32_t next_sign(const app_t *a, int at, int *next)
{
    const char *p = (const char *)a->result + at, *end = (const char *)a->result + a->out;
    uint32_t c = gfx_utf8(&p, end);
    if (c == '\r' && p < end && *p == '\n')
        p++;
    *next = (int)(p - (const char *)a->result);
    return c == '\n' || c == '\r' ? OS_KEY_ENTER : c;
}

/* The report that presses the key of `c`. False when a US keyboard has none. */
static bool press_of(uint32_t c, uint8_t out[8])
{
    bool shift = false, alt = false;
    int plain = hid_plain((int)c, &alt);
    /* Higher codes of the table are keys such as the arrows, and in a text they are signs. */
    int key = plain < 128 ? hid_usage(plain, &shift) : 0;
    memset(out, 0, 8);
    out[0] = (uint8_t)((shift ? 2 : 0) | (alt ? 64 : 0));
    out[2] = (uint8_t)key;
    return key != 0;
}

/* The key that is down comes up. Tried again with every picture until the queue takes it. */
static void let_go(app_t *a)
{
    static const uint8_t none[8];
    if (a->down && os_hid_send(1, none, 8)) {
        a->down = false;
        a->moving = a->now;
    }
}

/* The next pictures open this way, once the computer has all that was sent the other way. */
static void choose_way(app_t *a, int way)
{
    a->way = (uint8_t)way;
    a->typing = READY;
    a->open = a->leaving = false;
    a->allowed = true;
    a->tries = 0;
    a->ask = a->moving + COLLECTED;
}

static bool seeking(const app_t *a)
{
    return !a->open && a->tries < TRIES;
}

static void seek(app_t *a)
{
    uint8_t one;
    if (!seeking(a) || a->now < a->ask)
        return;
    a->since = a->now;
    a->ask = a->now + COLLECTED;
    a->open = os_hid(a->way);
    /* A system from before Sushi gives it neither a keyboard nor random numbers. */
    if (!a->open && ++a->tries == TRIES)
        a->allowed = os_entropy(&one, 1);
}

static void open_typing(app_t *a)
{
    uint8_t way = OS_HID_BLE;
    os_load("way", &way, 1);
    a->all = 0;
    a->unknown = -1;
    for (int at = 0; at < a->out; a->all++) {
        uint8_t report[8];
        int next;
        if (a->unknown < 0 && !press_of(next_sign(a, at, &next), report))
            a->unknown = at;
        else
            next_sign(a, at, &next);
        at = next;
    }
    go(a, AT_COMPUTER);
    choose_way(a, way == OS_HID_USB ? OS_HID_USB : OS_HID_BLE);
}

static void leave_typing(app_t *a)
{
    let_go(a);
    a->leaving = true;
    go(a, AT_SERVE);
}

/* After the screen for typing: lets the computer go when it has the last report. */
static int64_t finish_leaving(app_t *a, int64_t next)
{
    if (!a->leaving)
        return next;
    let_go(a);
    int64_t end = a->moving + COLLECTED;
    if (a->now < end)
        return next < end ? next : end;
    os_hid(OS_HID_OFF); /* The system sends a release that is still missing. */
    a->leaving = a->down = false;
    return next;
}

static void stop_typing(app_t *a, int why)
{
    a->typing = (uint8_t)why;
    let_go(a);
}

static void send_more(app_t *a)
{
    static const uint8_t none[8];
    if (a->sent == a->out) {
        if (a->now - a->moving >= COLLECTED) {
            a->typing = DONE;
            a->says[BY_COMPUTER] = TEXT_TYPED;
        }
        return;
    }
    /* One character for each picture, over USB two: what waits is still typed after Esc. */
    for (int i = a->way == OS_HID_USB ? 4 : 2; i; i--) {
        uint8_t report[8];
        int next;
        uint32_t c = next_sign(a, a->sent, &next);
        press_of(c, report);
        if (!os_hid_send(1, a->down ? none : report, 8)) {
            if (a->now - a->moving > NO_ANSWER)
                stop_typing(a, LOST);
            return; /* The same one again with the next picture. */
        }
        a->moving = a->now;
        a->down = !a->down;
        if (a->down)
            continue;
        a->sent = next;
        a->signs++;
        if (a->sent == a->out)
            return;
    }
}

static void typing_key(app_t *a, unsigned c)
{
    os_hid_t state;
    os_hid_state(&state);
    if (a->typing == SENDING) {
        if (c == OS_KEY_ESC)
            stop_typing(a, STOPPED);
        return;
    }
    if (c == OS_KEY_ESC || (c == OS_KEY_ENTER && a->typing == DONE)) {
        leave_typing(a);
    } else if (c == OS_KEY_LEFT || c == OS_KEY_RIGHT) {
        int way = c == OS_KEY_LEFT ? OS_HID_BLE : OS_HID_USB;
        if (way == a->way)
            return;
        let_go(a);
        uint8_t kept = (uint8_t)way;
        os_save("way", &kept, 1);
        choose_way(a, way);
    } else if (c == OS_KEY_ENTER && (a->typing != READY || !a->open)) {
        a->typing = READY; /* From the beginning, with another Enter. */
        if (!seeking(a) && (!a->open || state.failed))
            choose_way(a, a->way);
    } else if (c == OS_KEY_ENTER && a->open && state.online && a->unknown < 0 && !a->down) {
        a->typing = SENDING;
        a->sent = a->signs = 0;
        a->drawn = a->moving = a->now;
        a->served = a->changed = true;
        keep(a);
    }
}

/* A sign as a person would call it: a space and a line end have no picture of their own. */
static void sign_text(char *t, size_t cap, const uint8_t *p, int n, int at)
{
    const char *from = (const char *)p + at, *next = from;
    uint32_t c = gfx_utf8(&next, (const char *)p + n);
    if (c == ' ')
        copy_text(t, cap, T(A_SPACE));
    else if (c == '\n' || c == '\r')
        copy_text(t, cap, "Enter");
    else if (c < 32 || c == 127 || c == 0xfffd)
        snprintf(t, cap, "0x%02x", p[at]);
    else
        text_quoted(os_language(), t, cap, (char[5]){from[0], next - from > 1 ? from[1] : 0,
                                                     next - from > 2 ? from[2] : 0,
                                                     next - from > 3 ? from[3] : 0});
}

static int sign_place(const uint8_t *p, int n, int at)
{
    if (!op_text(p, (size_t)n))
        return at + 1;
    int place = 1;
    for (int i = 0; i < at; i++)
        place += (p[i] & 0xc0) != 0x80;
    return place;
}

static void way_pill(gfx_surface_t *s, int x, int w, const char *t, bool on)
{
    if (on)
        box(s, x, 5, w, 23, 9, INK);
    label(s, x + w / 2, 21, t, on ? SmallB : Small, on ? WHITE : INK, GFX_CENTER, w - 8);
}

static int64_t draw_typing(app_t *a, gfx_surface_t *s)
{
    os_hid_t state;
    bool gap = a->now - a->drawn > GAP, brief = a->now - a->drawn > BRIEF;
    a->drawn = a->now;
    os_hid_state(&state);
    if (a->typing == SENDING && gap)
        stop_typing(a, STOPPED);
    if (a->typing == READY && brief && a->open && state.failed)
        choose_way(a, a->way); /* The lock was in front and closed the connection. */
    if (seeking(a)) {
        seek(a);
        os_hid_state(&state);
    }
    bool online = a->open && state.online;
    if (a->typing == SENDING && !online)
        stop_typing(a, LOST);
    if (a->typing == SENDING)
        send_more(a);
    else if (state.online)
        let_go(a);

    char title[64] = "", hint[80] = "";
    const char *l = os_language();
    bool usb = a->way == OS_HID_USB, quiet = false;
    if (a->unknown >= 0) {
        char sign[32];
        sign_text(sign, sizeof sign, a->result, a->out, a->unknown);
        text_cannot_type(l, title, sizeof title, sign);
        text_sign_place(l, hint, sizeof hint, sign_place(a->result, a->out, a->unknown));
    } else if (a->typing == SENDING || a->typing == DONE) {
        copy_text(title, sizeof title, a->typing == DONE ? T(TYPED) : T(TYPING_NOW));
        if (a->typing == DONE)
            text_signs(l, hint, sizeof hint, a->all);
    } else if (a->typing != READY) {
        copy_text(title, sizeof title, a->typing == LOST ? T(CONNECTION_LOST) : T(TYPING_STOPPED));
        text_typed_of(l, hint, sizeof hint, a->signs, a->all);
    } else if (seeking(a)) {
        quiet = true;
    } else if (!a->allowed) {
        copy_text(title, sizeof title, T(NEWER_SYSTEM));
        copy_text(hint, sizeof hint, T(NEWER_HINT));
    } else if (online) {
        bool named_ = *state.peer && valid_utf8(state.peer, strlen(state.peer));
        copy_text(title, sizeof title, named_ ? state.peer : T(COMPUTER_THERE));
        copy_text(hint, sizeof hint, T(ENTER_TYPES));
    } else if (!a->open || (state.failed && !state.pairing)) {
        copy_text(title, sizeof title, usb ? T(NO_USB) : T(NO_BLUETOOTH));
        copy_text(hint, sizeof hint, usb ? T(NO_USB_HINT) : T(NO_BLUETOOTH_HINT));
    } else if (a->now - a->since < COMES_BACK && !state.pairing) {
        quiet = true;
    } else {
        copy_text(title, sizeof title, T(NO_COMPUTER));
        copy_text(hint, sizeof hint, usb ? T(PLUG_USB) : T(PAIR));
    }

    clear(s, SALMON);
    way_pill(s, 5, 112, "Bluetooth", !usb);
    way_pill(s, 123, 112, "USB", usb);
    plate(s, 34, 46);
    const char *p = (const char *)a->result, *end = p + a->out;
    if (a->typing == SENDING || a->typing == STOPPED || a->typing == LOST) {
        /* What comes next, from the start of its line of the plate. */
        int skip = a->signs / 27 * 27;
        for (int i = 0; i < skip && p < end; i++)
            gfx_utf8(&p, end);
    }
    char two[PEEK * 2];
    preview_of(two, sizeof two, NO_OP, (const uint8_t *)p, (size_t)(end - p));
    const char *t = two, *stop = two + strlen(two);
    for (int i = 0; i < 2; i++) {
        const char *from = t;
        for (int k = 0; k < 27 && t < stop; k++)
            gfx_utf8(&t, stop);
        gfx_text(s, 13, 53 + i * 17, from, (size_t)(t - from),
                 &(gfx_style_t){os_font(Mono), GFX_LEFT, 0, ink(INK)});
    }
    fill(s, 0, 87, 240, 48, INK);
    computer(s, 14, 95, .52, online);
    if (a->typing == SENDING) {
        double k = a->all ? (double)a->signs / a->all : 0;
        char part[24];
        snprintf(part, sizeof part, "%d%%", (int)(k * 100));
        fit(62, 106, title, width(title, SmallB) > 126 ? CaptionB : SmallB, WHITE, 126);
        R(228, 106, part, Caption, STICK);
        box(s, 62, 117, 166, 6, 3, BELT);
        box(s, 62, 117, 6 + 160 * k, 6, 3, STICK);
        circle(s, 68 + 154 * k, 120, 7, NORI);
        circle(s, 68 + 154 * k, 120, 5.8, RICE);
        circle(s, 68 + 154 * k, 120, 3, fillings[CODE]);
    } else if (!quiet) {
        fit(62, 107, title, width(title, SmallB) > 168 ? CaptionB : SmallB, WHITE, 168);
        fit(62, 125, hint, Caption, STICK, 168);
    }
    if (a->typing == SENDING || (a->down && state.online))
        return a->now;
    return seeking(a) ? a->ask : a->now + 200000;
}
