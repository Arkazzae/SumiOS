#include "../common/ui.h"
#include "pitch.h"
#include <math.h>
enum { BG = 0x083039, GOOD = 0x71edc1, ORANGE = 0xff8058, LIGHT = 0xe6fffb };
typedef struct {
    int16_t samples[WIN], chunk[512];
    int have, fresh, reference, note, cents, hz, string;
    bool mic, chromatic;
    int64_t heard;
} tuner_t;
static void open_app(void *app, int64_t now)
{
    (void)now;
    tuner_t *a = app;
    a->reference = 440;
    a->mic = os_voice(OS_MICROPHONE);
}
static void close_app(void *app)
{
    os_voice(OS_VOICE_OFF);
    erase(app, sizeof(tuner_t));
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    tuner_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    if (k->code == OS_KEY_ESC)
        return false;
    if (!a->mic && k->code == OS_KEY_ENTER)
        a->mic = os_voice(OS_MICROPHONE);
    if (k->code == OS_KEY_TAB && k->kind == OS_PRESS)
        a->chromatic = !a->chromatic;
    if (arrow(k->code))
        a->reference = 430 + step(a->reference - 430, -arrow(k->code), 21);
    return true;
}
static void measure(tuner_t *a, int64_t now)
{
    for (int i = 0; i < 3; i++) {
        int n = (int)os_record(a->chunk, 512);
        if (!n)
            break;
        int keep = a->have > WIN - n ? WIN - n : a->have;
        memmove(a->samples, a->samples + a->have - keep, keep * 2);
        memcpy(a->samples + keep, a->chunk, n * 2);
        a->have = keep + n;
        a->fresh += n;
        if (n < 512)
            break;
    }
    if (a->have == WIN && a->fresh >= WIN / 2) {
        float hz = fundamental(a->samples, OS_VOICE_RATE);
        a->fresh = 0;
        if (hz > 0) {
            a->hz = (int)lroundf(hz);
            float midi = 69 + 12 * log2f(hz / a->reference);
            static const int guitar[] = {40, 45, 50, 55, 59, 64};
            int best = 0;
            for (int i = 1; i < 6; i++)
                if (midi * 2 > guitar[i] + guitar[i - 1])
                    best = i;
            a->string = best;
            a->note = a->chromatic ? (int)lroundf(midi) : guitar[best];
            a->cents = (int)lroundf(100 * (midi - a->note));
            a->heard = now + 400000;
        }
    }
    if (now >= a->heard)
        a->hz = 0;
}
/* Strokes in a 54 x 60 design cell. */
static void letter(gfx_surface_t *s, char ch, unsigned fg)
{
    static const char *const paths[] = {"",
                                        "0006 0060 6081 8182 8263 6303 6384 8485 8566 6606",
                                        "8170 7010 1001 0105 0516 1676 7685",
                                        "0006 0060 6081 8185 8566 6606",
                                        "0006 0080 0373 0686",
                                        "0006 0080 0373",
                                        "8170 7010 1001 0105 0516 1676 7685 8583 8343",
                                        "0006 8086 0383"};
    if (ch == 'A') {
        line(s, 94, 96, 118, 35, 11, fg);
        line(s, 122, 35, 146, 96, 11, fg);
        line(s, 105, 77, 135, 77, 10, fg);
        return;
    }
    const char *p = paths[ch - 'A'];
    for (; *p; p += p[4] ? 5 : 4)
        line(s, 94 + (p[0] - '0') * 6.5, 35 + (p[1] - '0') * 10, 94 + (p[2] - '0') * 6.5,
             35 + (p[3] - '0') * 10, 10, fg);
}
static void strings(gfx_surface_t *s, unsigned fg)
{
    for (int i = 0; i < 6; i++)
        C(30 + 36 * i, 127, ((const char *[]){"E", "A", "D", "G", T(B), "E"}[i]), SmallB, fg);
}
/* The microphone that something else has, in the place and strokes of the letter. */
static void busy(gfx_surface_t *s)
{
    clear(s, BG);
    L(12, 25, T(ERROR), Title, LIGHT);
    L(12, 45, T(RETRY), Small, GOOD);
    line(s, 192, 46, 192, 62, 24, LIGHT);
    gfx_arc(s, FX(192), FX(61), FX(26), FX(8), 16384, 32768, ink(LIGHT));
    line(s, 192, 86, 192, 97, 8, LIGHT);
    line(s, 175, 98, 209, 98, 8, LIGHT);
    strings(s, 0x3d6a70);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    tuner_t *a = app;
    if (!a->mic) {
        busy(s);
        return OS_NEVER;
    }
    measure(a, now);
    bool ok = a->hz && a->cents >= -3 && a->cents <= 3;
    unsigned fg = ok ? BG : LIGHT;
    clear(s, ok ? GOOD : BG);
    char b[44];
    if (!a->hz) {
        C(120, 58, T(LISTEN), Title, LIGHT);
        snprintf(b, sizeof b, "A4   %d %s", a->reference, T(HZ));
        C(120, 84, b, Row, GOOD);
    } else {
        if (ok)
            snprintf(b, sizeof b, "%d %s", a->hz, T(HZ));
        else
            snprintf(b, sizeof b, T(CENTS), abs(a->cents));
        const char *name = ok ? T(TUNED) : a->cents < 0 ? T(LOW) : T(HIGH);
        char ch = "CCDDEFFGGAAB"[a->note % 12];
        bool sharp = " # #  # # # "[a->note % 12] == '#';
        if (ch == 'B')
            ch = T(B)[0];
        L(12, 25, name, Title, fg);
        R(228, 25, b, Small, fg);
        letter(s, ch, fg);
        if (sharp)
            L(161, 54, "#", Title, fg);
        if (!ok) {
            int span = abs(a->cents);
            span = span > 40 ? 119 : span * 3;
            int x = a->cents < 0 ? 120 - span : 121;
            gfx_surface_clip(s, &(gfx_rect_t){x, 0, span, 112});
            clear(s, ORANGE);
            L(12, 25, name, Title, 0x391000);
            R(228, 25, b, Small, 0x391000);
            letter(s, ch, 0x391000);
            if (sharp)
                L(161, 54, "#", Title, 0x391000);
            gfx_surface_clip(s, NULL);
            fill(s, 119, 0, 2, 112, LIGHT);
        }
    }
    if (a->chromatic)
        C(120, 127, T(CHROMATIC), SmallB, fg);
    else
        for (int i = 0; i < 6; i++) {
            bool selected = a->hz && i == a->string;
            if (selected)
                box(s, 17 + 36 * i, 113, 26, 19, 6, fg);
            C(30 + 36 * i, 127, ((const char *[]){"E", "A", "D", "G", T(B), "E"}[i]), SmallB,
              selected ? (ok ? GOOD : BG)
              : ok     ? BG
                       : 0x93b6b9);
        }
    return now + 30000;
}
const os_app_t app_tuner = {SUMIOS_API, sizeof(tuner_t), open_app, close_app, key, draw};
