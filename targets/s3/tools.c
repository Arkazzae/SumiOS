#include "tools.h"

#include "desktop.h"
#include "gfx/assets.h"
#include "gfx/shape.h"
#include "keys.h"
#include "store.h"
#include "preferences.h"

#define SMALL (&gfx_font_inter_12_600)
#define BODY (&gfx_font_inter_15_600)
#define INK(c) ((gfx_ink_t){c, 255})
enum { WHITE = 0xffff, DIM = 0xbdf7, ORANGE = 0xfd27, WIDTH = 218, LINES = 4 };

static void label(gfx_surface_t *s, int x, int y, const char *text, const gfx_font_t *font,
                  gfx_align_t align, unsigned color)
{
    size_t n = 0;
    while (text[n])
        ++n;
    gfx_style_t style = {font, align, font == &gfx_font_clock_44 ? -23 : 0, INK(color)};
    gfx_text(s, x, y, text, n, &style);
}

/* Entering 130 means 1:30, like the timer in the Clock app. */
static unsigned total = 60000, left = 60000;
static unsigned digits, typed;
static bool running;

static unsigned seconds(void)
{
    return (left + 999) / 1000;
}

static bool countdown(int key)
{
    if (key == 'r' || key == 'R') {
        running = false;
        typed = digits = 0;
        left = total;
    } else if (key == S3_KEY_ENTER) {
        if (typed) {
            if (!left)
                return false;
            total = left;
            s3_save(S3_DURATION, &total, sizeof total);
            typed = digits = 0;
        }
        if (!left)
            left = total;
        running = !running;
    } else if (!running && key == S3_KEY_BACKSPACE && typed) {
        digits /= 10;
        --typed;
        left = typed ? (digits / 100 * 60 + digits % 100) * 1000 : total;
    } else if (!running && key >= '0' && key <= '9' && typed < 4) {
        unsigned next = digits * 10 + key - '0';
        unsigned duration = next / 100 * 60 + next % 100;
        if (duration >= 6000)
            return false;
        digits = next;
        ++typed;
        left = duration * 1000;
    } else {
        return false;
    }
    return true;
}

bool s3_tool_tick(unsigned view, unsigned ms)
{
    if (!running)
        return false;
    unsigned before = seconds();
    left = ms < left ? left - ms : 0;
    running = left != 0;
#ifdef S3_FLASH_STORE
    if (!running)
        os_tone(880, 400);
#endif
    return view == COUNTDOWN && before != seconds();
}

static void draw_countdown(gfx_surface_t *s)
{
    bool done = !left && !typed;
    unsigned t = seconds();
    char value[] = "00:00";
    value[0] += t / 600;
    value[1] += t / 60 % 10;
    value[3] += t % 60 / 10;
    value[4] += t % 10;
    label(s, 10, 19, s3_text(TEXT_TIMER), BODY, GFX_LEFT, WHITE);
    label(s, 230, 18, done ? s3_text(TEXT_TIME_UP) : running ? s3_text(TEXT_RUNNING) : typed ? s3_text(TEXT_SET_TIME) :
          left == total ? s3_text(TEXT_TYPE_TIME) : s3_text(TEXT_PAUSED), SMALL, GFX_RIGHT, done ? ORANGE : DIM);
    label(s, 120, 78, value, &gfx_font_clock_44, GFX_CENTER, done ? ORANGE : WHITE);
    gfx_rect(s, 10, 94, 220, 3, INK(0x3186));
    gfx_rect(s, 10, 94, typed ? 220 : 220 * left / total, 3, INK(ORANGE));
    label(s, 10, 126, s3_text(TEXT_RESET), SMALL, GFX_LEFT, DIM);
    label(s, 230, 126, running ? s3_text(TEXT_PAUSE) : done ? s3_text(TEXT_AGAIN) : s3_text(TEXT_START),
          SMALL, GFX_RIGHT, WHITE);
}

/* One ASCII scratchpad, no terminator required. end excludes any newline. */
static char note[S3_NOTE_MAX];
static unsigned length, cursor;

void s3_tools_restore(void)
{
    uint32_t preset;
    if (s3_load(S3_DURATION, &preset, sizeof preset) != sizeof preset ||
        !preset || preset >= 6000000 || preset % 1000)
        preset = 60000;
    total = left = preset;
    digits = typed = 0;
    running = false;
    length = s3_load(S3_NOTE, note, sizeof note);
    for (unsigned i = 0; i < length; ++i) {
        if (note[i] != '\n' && (note[i] < 32 || note[i] > 126)) {
            length = 0;
            break;
        }
    }
    cursor = length;
}

typedef struct {
    unsigned start, end, next;
} line_t;

static line_t line_at(unsigned start)
{
    unsigned end = start;
    while (end < length && note[end] != '\n' && end - start < WIDTH)
        ++end;
    end = start + gfx_text_fit(BODY, note + start, end - start, 0, WIDTH);
    return (line_t){start, end, end + (end == length || note[end] == '\n')};
}

static void vertical(bool up)
{
    line_t prev = {0}, row = line_at(0);
    while (row.next <= cursor) {
        prev = row;
        row = line_at(row.next);
    }
    if ((up && !row.start) || (!up && row.next > length))
        return;
    line_t target = up ? prev : line_at(row.next);
    unsigned column = cursor - row.start;
    cursor = target.start + column;
    if (cursor > target.end)
        cursor = target.end;
    if (cursor == target.next)
        --cursor; /* A wrapped boundary belongs to the following line. */
}

static bool edit(int key)
{
    if (key == S3_KEY_LEFT && cursor)
        --cursor;
    else if (key == S3_KEY_RIGHT && cursor < length)
        ++cursor;
    else if (key == S3_KEY_UP || key == S3_KEY_DOWN)
        vertical(key == S3_KEY_UP);
    else if ((key == S3_KEY_BACKSPACE && cursor) || (key == 127 && cursor < length)) {
        if (key == S3_KEY_BACKSPACE)
            --cursor;
        --length;
        for (unsigned i = cursor; i < length; ++i)
            note[i] = note[i + 1];
        s3_save(S3_NOTE, note, length);
    } else if (length < sizeof note && (key == S3_KEY_ENTER || (key >= 32 && key <= 126))) {
        for (unsigned i = length; i > cursor; --i)
            note[i] = note[i - 1];
        note[cursor++] = key == S3_KEY_ENTER ? '\n' : (char)key;
        ++length;
        s3_save(S3_NOTE, note, length);
    } else {
        return false;
    }
    return true;
}

static void draw_notes(gfx_surface_t *s)
{
    label(s, 10, 19, s3_text(TEXT_PAD), BODY, GFX_LEFT, WHITE);
    enum s3_storage storage = s3_storage();
    const char *status = storage == S3_FAILED ? s3_text(TEXT_UNSAVED) : length == sizeof note ? s3_text(TEXT_FULL) :
                         storage == S3_FLASH ? s3_text(TEXT_SAVED) : storage == S3_PENDING ? s3_text(TEXT_SAVING) : s3_text(TEXT_RAM_ONLY);
    label(s, 230, 18, status, SMALL, GFX_RIGHT,
          length == sizeof note || storage == S3_FAILED ? ORANGE : DIM);
    line_t rows[LINES];
    unsigned count = 0, start = 0;
    do {
        line_t row = line_at(start);
        rows[count++ % LINES] = row;
        start = row.next;
    } while (start <= cursor);
    if (!length)
        label(s, 15, 44, s3_text(TEXT_TYPE_NOTE), BODY, GFX_LEFT, DIM);
    gfx_style_t style = {BODY, GFX_LEFT, 0, INK(WHITE)};
    unsigned first = count > LINES ? count - LINES : 0;
    for (unsigned i = first; i < first + LINES; ++i) {
        if (i == count) {
            if (start > length)
                break;
            rows[count++ % LINES] = line_at(start);
        }
        line_t row = rows[i % LINES];
        start = row.next;
        int y = 44 + 19 * (i - first);
        gfx_text(s, 10, y, note + row.start, row.end - row.start, &style);
        if (row.start <= cursor && cursor < row.next) {
            int x = gfx_text_width(BODY, note + row.start, cursor - row.start, 0);
            gfx_rect(s, 10 + x, y - 13, 2, 16, INK(ORANGE));
        }
    }
    label(s, 10, 126, s3_text(TEXT_MOVE), SMALL, GFX_LEFT, DIM);
    label(s, 230, 126, s3_text(TEXT_NEW_LINE), SMALL, GFX_RIGHT, WHITE);
}

bool s3_tool_typing(unsigned view)
{
    return view == PAD;
}

bool s3_tool_key(unsigned view, int key)
{
    if (view == COUNTDOWN)
        return countdown(key);
    return view == PAD && edit(key);
}

void s3_tool_draw(gfx_surface_t *s, unsigned view)
{
    gfx_clear(s, 0);
    if (view == PAD)
        draw_notes(s);
    else if (view == COUNTDOWN)
        draw_countdown(s);
}

#ifdef HOST
#undef NDEBUG
#include <assert.h>

void s3_tools_test(void)
{
    static uint16_t frame[GFX_W * GFX_H];
    gfx_surface_t s;
    gfx_surface_init(&s, frame, GFX_W, GFX_H, GFX_RGB565);
    assert(s3_tool_key(COUNTDOWN, '1') && s3_tool_key(COUNTDOWN, '3'));
    assert(s3_tool_key(COUNTDOWN, '0') && left == 90000);
    assert(s3_tool_key(COUNTDOWN, S3_KEY_ENTER));
    assert(!s3_tool_tick(HOME, 88000) && left == 2000);
    assert(s3_tool_key(COUNTDOWN, S3_KEY_ENTER));
    assert(!s3_tool_tick(COUNTDOWN, 3000) && left == 2000);
    assert(s3_tool_key(COUNTDOWN, S3_KEY_ENTER));
    assert(!s3_tool_tick(COUNTDOWN, 999));
    assert(s3_tool_tick(COUNTDOWN, 1) && seconds() == 1);
    assert(s3_tool_tick(COUNTDOWN, 2000) && !left && !running);
    s3_tool_draw(&s, COUNTDOWN);
    assert(s3_tool_key(COUNTDOWN, 'R') && left == 90000);

    assert(s3_tool_typing(PAD) && !s3_tool_typing(COUNTDOWN));
    assert(s3_tool_key(PAD, 'a') && s3_tool_key(PAD, S3_KEY_ENTER));
    assert(s3_tool_key(PAD, 'b') && s3_tool_key(PAD, S3_KEY_UP) && cursor == 1);
    assert(s3_tool_key(PAD, 'c') && note[1] == 'c' && note[3] == 'b');
    assert(s3_tool_key(PAD, S3_KEY_DOWN) && cursor == 4);
    assert(s3_tool_key(PAD, S3_KEY_BACKSPACE) && cursor == 3);
    assert(s3_tool_key(PAD, S3_KEY_LEFT) && s3_tool_key(PAD, 127) && length == 2);
    while (length < sizeof note)
        assert(s3_tool_key(PAD, length % 70 ? 'W' : S3_KEY_ENTER));
    assert(!s3_tool_key(PAD, 'x'));
    s3_tool_draw(&s, PAD);
    while (cursor)
        assert(s3_tool_key(PAD, S3_KEY_LEFT));
    s3_tool_draw(&s, PAD);
    assert(!s3_tool_key(PAD, S3_KEY_BACKSPACE));
    assert(s3_tool_key(COUNTDOWN, S3_KEY_ENTER));
    assert(!s3_tool_tick(HOME, 4000) && left == 86000);
    s3_tools_restore();
    assert(!running && total == 90000 && left == total);
    assert(cursor == sizeof note && length == sizeof note);
    assert(s3_tool_key(PAD, S3_KEY_BACKSPACE));
    s3_tools_restore();
    assert(cursor == sizeof note - 1 && length == cursor);
    assert(s3_save(S3_NOTE, "a\0b", 3));
    assert(s3_save(S3_DURATION, &(uint32_t){1}, 4));
    s3_tools_restore();
    assert(!length && !cursor && total == 60000);
}
#endif
