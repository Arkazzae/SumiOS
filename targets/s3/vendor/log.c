#include "log.h"
#include <stdio.h>

/* A word for the step and one for each number, # for a hexadecimal one. With
 * three numbers 24 characters fit. */
static const char *const WORDS[VL_STEPS] = {
    [VL_MISSED] = "missed lines",
    [VL_STARTS] = "starts count",
    [VL_RUNS] = "runs after",
    [VL_POWER] = "power quarters allowed",
    [VL_STOPS] = "stops state",
    [VL_OFF] = "off after",
    [VL_CUT] = "cut why during step",
    [VL_ERROR] = "error code# cuts",
    [VL_FAULT] = "fault kind cause pc#",
    [VL_PLACE] = "place at# before#",
    [VL_HEAP] = "heap free least refused",
    [VL_STACK] = "stack least stray task",
    [VL_FRAMES] = "frames dropped unsent",
    [VL_FLASH] = "flash holds answer still",
    [VL_BUS] = "bus wait held missed",
    [VL_JOIN] = "join channel least try",
    [VL_LINK] = "link why reason reached",
    [VL_ANSWER] = "answer code# sae",
    [VL_SIGNAL] = "signal channel dbm",
    [VL_UP] = "up channel dbm wpa",
    [VL_SEARCH] = "search names ours hidden",
    [VL_ADDRESS] = "address state tries dns",
    [VL_CLOCK] = "clock set",
    [VL_SERVER] = "server step result ms",
    [VL_FAILED] = "failed reason code again",
    [VL_HCI] = "hci why code# status#",
    [VL_PACKETS] = "packets in out commands",
    [VL_ADVERTISES] = "advertises window bonds",
    [VL_LINKED] = "linked count known",
    [VL_TIMING] = "timing every skips limit",
    [VL_REFUSED] = "refused reason theirs",
    [VL_SECURED] = "secured size new",
    [VL_BONDS] = "bonds now before",
    [VL_ENDED] = "ended reason# seconds",
};
enum { LEAST = -9999, MOST = 999999 };  /* so that every line fits */

typedef struct {
    uint32_t at;
    int32_t value[3];
    uint32_t step;
} entry_t;
/* In the small state, not with the driver: it outlives it. */
static struct {
    entry_t entry[VL_ROOM];
    uint32_t first, count, missed;
} vendor_log;

void vl_add(uint32_t now, unsigned step, int32_t a, int32_t b, int32_t c)
{
    if (vendor_log.count == VL_ROOM) {
        vendor_log.first = (vendor_log.first + 1) % VL_ROOM;
        --vendor_log.count;
        ++vendor_log.missed;
    }
    vendor_log.entry[(vendor_log.first + vendor_log.count++) % VL_ROOM] = (entry_t){now, {a, b, c}, step};
}

bool vl_waits(void) { return vendor_log.count; }

bool vl_next(char line[VL_LINE])
{
    if (!vendor_log.count)
        return false;
    entry_t e = vendor_log.entry[vendor_log.first];
    if (vendor_log.missed) {
        /* Before the first one left. */
        e.step = VL_MISSED | (e.step & VL_BLE);
        e.value[0] = vendor_log.missed < MOST ? (int32_t)vendor_log.missed : MOST;
        vendor_log.missed = 0;
    } else {
        vendor_log.first = (vendor_log.first + 1) % VL_ROOM;
        --vendor_log.count;
    }
    int at = snprintf(line, VL_LINE, "@%s %lu ", e.step & VL_BLE ? "ble" : "wifi", (unsigned long)e.at);
    const char *w = WORDS[e.step & (VL_BLE - 1)];
    for (unsigned i = 0;; ++i) {
        char last = 0;
        while (*w && *w != ' ') {
            last = *w++;
            if (last != '#')
                line[at++] = last;
        }
        if (i) {
            int32_t v = e.value[i - 1];
            size_t left = (size_t)(VL_LINE - at);
            at += last == '#' ? snprintf(line + at, left, " %lx", (unsigned long)(uint32_t)v)
                              : snprintf(line + at, left, " %ld", (long)(v < LEAST ? LEAST : v > MOST ? MOST : v));
        }
        if (!*w)
            break;
        line[at++] = *w++;
    }
    line[at++] = '\n';
    line[at] = 0;
    return true;
}
