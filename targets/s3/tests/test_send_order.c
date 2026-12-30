/* The hand-over of send.c in every order of its steps. The display is a stand-in
 * of a few steps a strip, so that one run has some hundred of them. Each run
 * takes the turn away from a CPU at up to two of these steps, wherever they are,
 * beside the places where one waits for the other. */
#include "test.h"
#include "../send.h"
#include "../core1.h"
#include "../clock.h"
#include "../display.h"
#include "ram_plan.h"
#define SEND_MODEL
#include "send_model.h"
#include <string.h>

bool model_g0(void) { abort(); }
void model_restart(void) { abort(); }
unsigned s3_ticks_us = 1;
uint8_t s3_core1_pictures;
_Alignas(16) unsigned char ram_send_high[RAM_SEND_HIGH_SIZE], ram_send_low[RAM_SEND_LOW_SIZE];
_Alignas(64) unsigned char ram_core1[RAM_CORE1_SIZE];
_Alignas(16) uint16_t pixels[GFX_W * PIXEL_ROWS];

enum { NEVER = ~0u, STRIPS = GFX_W / S3_DISPLAY_COLUMNS, OURS = 10 }; /* the strips that CPU0 composes */

/* A run: where the turn goes away, and what fails. */
static struct { unsigned at[2], die, bad; } run;
static unsigned arrived;
static unsigned died; /* the pictures that had arrived when CPU1 stopped */
static unsigned steps, steps1, strips_sent, wrong;
static uint32_t now;

/* The stand-in's display: two strips, of which one is on the wire for a while and
 * one may wait behind it. `sent` is what each held when it was queued. */
enum { WIRE = 9 };
static _Alignas(16) uint8_t strips[2][S3_DISPLAY_STRIP], sent[2][S3_DISPLAY_STRIP];
static struct { unsigned head, queued, taken, arrived; bool flying, handed, lent, failed; uint32_t since; } display;
static uint16_t panel[STRIPS]; /* the pixel that fills each strip, or MIXED */
enum { MIXED = 0xffff };
static uint16_t expected; /* the first strip's, each other one has the next number */

static uint32_t *word(void) { return (uint32_t *)(void *)ram_core1; }

static void complain(const char *what)
{
    if (!wrong++)
        printf("%s: turns at %d %d, dies at %d, strip %d fails\n", what, (int)run.at[0], (int)run.at[1],
               (int)run.die, (int)run.bad);
}

void model_step(void)
{
    ++steps;
    now += 1;
    if (cpu && ++steps1 == run.die)
        for (died = arrived;;) {
            now += 1000;
            cpus_switch();
        }
    if (steps == run.at[0] || steps == run.at[1])
        cpus_switch();
}

void model_row(unsigned y)
{
    if (!(y % 64))
        model_step();
}

uint32_t model_cycles(void) { return now += 1; }

uint32_t model_get(const uint32_t *p)
{
    model_step();
    uint32_t v = *p;
    if (cpu ? v == word()[DONE] : v != word()[ASKED])
        cpus_switch();
    return v;
}

void model_put(uint32_t *p, uint32_t v)
{
    model_step();
    *p = v;
    if (cpu && v && !(v >> 31)) {
        ++arrived;
        if (display.queued || display.arrived != STRIPS)
            complain("done before the last strip has left");
        for (unsigned i = 0; i < STRIPS; ++i)
            if (panel[i] != expected + i)
                complain("not the frame that was handed over");
    }
    model_step();
}

void model_shut(uint32_t a) { (void)a; }

unsigned s3_idle_until(unsigned deadline)
{
    (void)deadline;
    now += 50;
    cpus_switch();
    return 0;
}

/* CPU1 has the display from the lending on until it has said that it is done. */
static void owner(void)
{
    model_step();
    bool asked = cpus.started && word()[ASKED] && (word()[DONE] & ~(1u << 31)) != word()[ASKED];
    if (cpu != (display.lent && asked))
        complain("the display has two owners");
}

bool s3_display_lend(void)
{
    owner();
    if (display.handed)
        complain("lent with a strip half composed");
    if (!display.failed && display.taken != OURS)
        complain("lent after another strip");
    display.lent = true;
    return !display.failed;
}
void s3_display_take(void) { owner(); }
void s3_display_back(bool whole)
{
    display.lent = false;
    owner();
    display.failed |= !whole;
}
bool s3_display_by_cpu(void) { return false; }
bool s3_display_failed(void) { return display.failed; }
unsigned s3_display_error(void) { return display.failed; }
bool s3_display_poll(void)
{
    owner();
    if (display.flying && now - display.since >= WIRE) {
        const uint16_t *p = (const uint16_t *)(const void *)strips[display.head];
        uint16_t pixel = p[0];
        if (memcmp(p, sent[display.head], S3_DISPLAY_STRIP))
            complain("composed into a strip that had been sent");
        for (unsigned i = 0; i < S3_DISPLAY_STRIP / 2; ++i)
            if (p[i] != pixel) {
                pixel = MIXED;
                break;
            }
        if (display.arrived < STRIPS)
            panel[display.arrived++] = pixel;
        display.flying = false;
        display.head = !display.head;
        --display.queued;
        if (strips_sent++ == run.bad)
            display.failed = true;
    }
    if (!display.failed && !display.flying && display.queued) {
        display.flying = true;
        display.since = now;
    }
    return display.flying && !display.failed;
}
uint16_t *s3_display_strip(void)
{
    s3_display_poll();
    if (display.failed || display.queued == 2)
        return NULL;
    display.handed = true;
    return (uint16_t *)(void *)strips[(display.head + display.queued) % 2];
}
int s3_display_window(unsigned x, unsigned columns)
{
    (void)x;
    (void)columns;
    owner();
    if (display.queued)
        complain("a picture begins in the one before");
    display.taken = display.arrived = 0;
    expected = pixels[0];
    return 0;
}
bool s3_display_send(unsigned columns)
{
    owner();
    unsigned slot = (display.head + display.queued) % 2;
    if (!display.handed || columns != S3_DISPLAY_COLUMNS || display.queued == 2)
        complain("sent without a strip");
    memcpy(sent[slot], strips[slot], S3_DISPLAY_STRIP);
    display.handed = false;
    ++display.taken;
    ++display.queued;
    s3_display_poll();
    return !display.failed;
}

bool s3_core1_free(void) { return !cpus.started; }

bool s3_core1_start(unsigned who, void (*entry)(void))
{
    (void)who;
    cpus_start(entry);
    return true;
}
void s3_core1_stop(unsigned who) { (void)who; cpus_stop(); }
void s3_send_core1(void);
void s3_send_entry(void);
void s3_send_entry(void)
{
    memset(ram_send_high + (0x3FCEB710 - 0x3FCE9C00), 0xEE, 0x2000);
    s3_send_core1();
}
bool s3_plain(const desktop_t *d) { (void)d; return true; }

/* The app's next frame, over the one that was handed over. */
static void draw(uint16_t frame)
{
    for (unsigned part = 0; part < 4; ++part) {
        model_step();
        for (unsigned i = 0; i < GFX_W * PIXEL_ROWS / 4; ++i)
            pixels[part * GFX_W * PIXEL_ROWS / 4 + i] = (uint16_t)(frame << 8 | i % GFX_W / S3_DISPLAY_COLUMNS);
    }
}

/* A game of three pictures with a pause in it. Returns its steps. */
static unsigned game(void)
{
    steps = steps1 = strips_sent = arrived = 0;
    died = 3;
    memset(&display, 0, sizeof display);
    s3_core1_pictures = 0;
    s3_send_open(false);
    draw(1);
    bool fine = s3_send(NULL);
    draw(2);
    fine = s3_send(NULL) && fine;
    draw(3);
    s3_send_lost();
    s3_send_pause();
    if (cpus.started)
        complain("CPU1 runs in a pause");
    fine = fine && s3_send(NULL);
    draw(4);
    s3_send_close();
    if (cpus.started)
        complain("CPU1 runs after the game");
    if (display.lent)
        complain("the display is lent after the game");
    if (!run.die && run.bad == NEVER && (!fine || arrived != 3))
        complain("a picture is missing");
    if ((died < 2 || run.bad < 2 * STRIPS) && fine)
        complain("a failure went unseen");
    return steps;
}

int main(void)
{
    run.at[0] = run.at[1] = run.bad = NEVER;
    unsigned all = game();
    CHECK(all > 200 && all < 1500);
    for (unsigned i = 1; i <= all; ++i) {
        run.at[0] = i;
        run.at[1] = NEVER;
        game();
        /* The second one anywhere behind it, all of the near ones. */
        for (unsigned j = i + 1; j <= all; j += j < i + 12 ? 1 : 29) {
            run.at[1] = j;
            game();
        }
    }
    /* CPU1 stops at any of its steps, or the display does at any strip. */
    for (unsigned at = 1; at < 2 * STRIPS * 5; ++at)
        for (unsigned i = 1; i <= all; i += 13) {
            run.at[0] = i;
            run.at[1] = NEVER;
            run.die = at;
            game();
            run.die = 0;
            if (at <= 3 * STRIPS) {
                run.bad = at - 1;
                game();
                run.bad = NEVER;
            }
        }
    CHECK_EQ(wrong, 0);
    TEST_END();
}
