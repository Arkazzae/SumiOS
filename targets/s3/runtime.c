#include "desktop.h"
#include "panel.h"
#include "keys.h"
#include "app.h"

#define REG(a) (*(volatile unsigned *)(a))
#define FIFO REG(0x60038000)
#define STATUS REG(0x60038004)
#define CLOCK REG(0x600c0060)
enum { PER_MS = 40000 };
extern volatile unsigned stack_guard[];

static inline unsigned cycles(void)
{
    unsigned v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

/* One short USB Serial/JTAG packet per marker. */
static void send(const char *s)
{
    unsigned start = cycles();
    while (!(STATUS & 2))
        if (cycles() - start > 100 * PER_MS)
            return;
    while (*s)
        FIFO = *s++;
    STATUS = 1;
}

static void report(char tag, unsigned a, unsigned b, unsigned c)
{
    unsigned values[] = {a, b, c};
    char line[29] = {tag};
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned j = 0; j < 8; ++j)
            line[1 + i*9 + j] = "0123456789abcdef"[(values[i] >> (28 - j*4)) & 15];
        line[9 + i*9] = i == 2 ? '\n' : ' ';
    }
    send(line);
}

static unsigned checksum(void)
{
    const unsigned char *p = (const unsigned char *)pixels;
    unsigned crc = ~0u;
    for (unsigned i = 0; i < sizeof pixels; i++) {
        crc ^= p[i];
        for (unsigned j = 0; j < 8; j++)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return ~crc;
}

static bool guarded(void)
{
    for (unsigned i = 0; i < 16; ++i)
        if (stack_guard[i] != 0xace0face)
            return false;
    return true;
}

static void interact(desktop_t *d)
{
    unsigned last = cycles(), button_since = last;
    bool raw = s3_button(), pressed = raw;
    for (;;) {
        unsigned now = cycles(), ms = (now - last) / PER_MS;
        if (!ms)
            continue;
        last += ms * PER_MS;
        unsigned before = d->elapsed / 100;
        if (d->running)
            d->elapsed = (d->elapsed + ms) % 6000000;
        int key = d->keyboard ? s3_key_typing(s3_qr_typing()) : 0;
        bool sample = s3_button();
        if (sample != raw) {
            button_since = now;
            raw = sample;
        } else if (pressed != raw && now - button_since >= 25 * PER_MS) {
            pressed = raw;
            if (pressed)
                key = GO_HOME;
        }
        if (dispatch(d, key) || (d->view == STOPWATCH && d->elapsed / 100 != before)) {
            render(d);
            if (!guarded() || !s3_panel_draw(pixels))
                return;
        }
    }
}

void probe(unsigned entry)
{
    if (CLOCK & 0xfff) {
        send("!clock\n");
        return;
    }
    send("@ready\n");
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    if (!s3_panel_init()) {
        send("!panel\n");
        return;
    }
    unsigned id = s3_panel_probe();
    unsigned madctl = s3_panel_madctl();
    desktop_t d = {.selection = STOPWATCH, .keyboard = s3_keys_init(), .panel = madctl == 0x6c};
    report('P', id, madctl, d.keyboard);
    for (unsigned i = 0; i < (DEMO ? 1 : FRAME_COUNT); ++i) {
        if (!exercise(&d, i)) {
            send("!navigation\n");
            return;
        }
        unsigned start = cycles();
        render(&d);
        unsigned draw = cycles();
        if (!s3_panel_draw(pixels) || !guarded()) {
            send("!frame\n");
            return;
        }
        unsigned end = cycles();
        if (i == 0) {
            send("@first\n");
            report('T', end - entry, draw - start, end - draw);
        }
        if (i == 4) {
            uint32_t a, b, c;
            if (!s3_panel_read(0, 0, &a) || !s3_panel_read(68, 15, &b) ||
                !s3_panel_read(73, 20, &c)) {
                send("!frame\n");
                return;
            }
            report('R', a, b, c);
        }
        report('F', checksum(), draw - start, end - draw);
        while (!DEMO && cycles() - end < 300 * PER_MS) {}
    }
    send("@interactive\n");
    interact(&d);
    send("!frame\n");
}
