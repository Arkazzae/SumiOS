/* Our Bluetooth host (ble/host.h) on a controller that speaks HCI, the closed
 * one on the other CPU. Written from the Core Specification, Vol 4 Part E.
 *
 * One step apart from what ble/controller.h says: a command has not happened
 * yet when its function returns true. It is queued, they go to the controller
 * in the order they were given, one at a time, and an answer that the host has
 * to know about comes later as an event. An answer that must not be ends in
 * VH_BROKEN with its reason. After that nothing goes in or out, and the
 * controller has to be stopped and started again. Data does not wait for
 * commands.
 *
 * Everything here runs in the host's task. */
#pragma once
#include "../ble/controller.h"
#include "ring.h"

typedef enum { VH_OFF, VH_STARTING, VH_READY, VH_BROKEN } vh_state_t;

typedef enum {
    VH_FINE,
    VH_NO_ANSWER,       /* to the command in `opcode`, in time */
    VH_NO_CREDIT,       /* the controller took no more commands, `opcode` was next */
    VH_REFUSED,         /* the command in `opcode`, with `status` */
    VH_NO_END,          /* a link was closed, but its end was never reported */
    VH_HARDWARE,        /* the controller reported a fault of its own, `status` */
    VH_BAD_PACKET,      /* one that says another length than it has */
    VH_LOST,            /* packets were lost on the way, in either direction */
    VH_FULL,            /* more commands than the queue holds */
    VH_UNSUITABLE,      /* the controller has no buffers for us, or would send too strongly */
} vh_reason_t;

enum {
    VH_QUEUE = 768,             /* bytes: ble_on() and ble_pair() with four bonds take 380 */
    VH_ANSWER_MS = 1000,        /* from the turn of a command to its answer */
    VH_END_MS = 1000,           /* beyond the link's own supervision timeout */
    VH_QUIET_MS = 10000,        /* then a question whether the controller is alive */
    VH_STUCK_MS = 30000,        /* packets that nobody takes: the link goes */
};

typedef struct {
    uint8_t state, reason, status;
    uint16_t opcode;
    /* Read Local Version Information */
    uint8_t hci, lmp;
    uint16_t revision, maker, subversion;
    int8_t power;               /* dBm that it advertises with, as it says itself */
    bool paced;                 /* the controller keeps to our buffers */
    uint32_t commands, events, packets_in, packets_out;
    uint32_t forgiven;          /* refusals that change nothing */
    uint32_t unknown;           /* events nobody asked for */
    uint32_t excess;            /* packets reported as sent that never were */
    uint32_t stuck;             /* links closed because nobody took their packets */
    uint32_t links, ends;       /* that began and that ended */
    uint8_t end;                /* why the last one did, Vol 1 Part F */
} vh_facts_t;

typedef struct {
    ble_controller_t controller;        /* for ble_init(). Its sizes are set once ready. */
    vh_facts_t facts;
    /* From here on private. */
    ble_host_t *host;
    vh_ring_t *to, *from;
    void (*kick)(void);
    uint32_t last, clock;       /* the clock of the time limits, see vh_poll */
    uint32_t turn, heard, moved, closed;
    uint8_t step, credits, in_flight, owed;
    bool asked, up, closing;
    uint16_t handle, queued;
    uint32_t timeout;           /* of the link, ms */
    uint32_t lost;              /* what `from` had refused before the start */
    uint8_t queue[VH_QUEUE];    /* opcode, size, parameters. The first is the one under way. */
    uint8_t packet[VH_PACKET];
} vh_t;

/* Resets the controller behind the rings and asks what it can do. Events from
 * before that reset are dropped. `kick` tells the other CPU that there is
 * something to read. The host may begin once the state is VH_READY. */
void vh_start(vh_t *h, ble_host_t *host, vh_ring_t *to, vh_ring_t *from, void (*kick)(void), uint32_t now);
/* Takes in all that arrived, which calls the host, and watches the time. Call
 * it whenever the other CPU has pushed something, and after as many ms as it
 * returned. */
uint32_t vh_poll(vh_t *h, uint32_t now);
/* The controller is gone. Its reason stays in the facts, no packet and no key. */
void vh_end(vh_t *h);
