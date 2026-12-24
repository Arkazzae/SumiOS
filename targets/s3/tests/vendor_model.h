/* Between the two halves of the model under vendor/air.c: vendor_path.c is the
 * chip, the other CPU's port, the lent memory and the test's hands on it, and
 * vendor_network_library.c is Espressif's Wi-Fi library in its own task. What
 * the library's half keeps in static data goes at every cut, as on the chip. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Where something can go wrong: at the entry of each of the library's calls,
 * and at the turns of a connection. */
typedef enum {
    AT_NONE, AT_INIT, AT_MODE, AT_START, AT_SCAN, AT_SCANNING, AT_RECORD, AT_CONFIG, AT_CONNECT, AT_AUTH,
    AT_ASSOC, AT_KEY, AT_JOINED, AT_SEND, AT_RECEIVE, AT_FREE, AT_SIGNAL, AT_LEAVE, AT_STOP, AT_DEINIT, AT_POWER,
    AT_POINTS,
} model_point_t;
/* And how. */
typedef enum {
    GOES_WELL,
    FAILS,              /* the call returns an error, a turn does nothing */
    HANGS,              /* its task computes for ever */
    FAULTS,             /* CPU1 stops */
    SLEEPS,             /* its task waits for what never comes */
    LATE,               /* it does what it should, 50 ms later */
    UNSAID,             /* and never tells that a link has ended */
    EVERY_TIME = 16,    /* and not only once */
} model_how_t;
/* True where the point has to fail. For the others it does not return. */
bool model_trouble(unsigned point);
extern bool model_unsaid;

typedef struct {
    uint8_t data[1600];
    unsigned size, channel;
    int rssi;
} model_frame_t;
/* The oldest frame of the air, NULL without one. CPU1. */
const model_frame_t *model_hears(void);
/* A copy as large as the frame, so that reading on is seen, until the next call. CPU1 may be cut
 * off while it has one, and forgets it then. */
uint8_t *model_copy(const uint8_t *frame, unsigned size);
/* A frame leaves the antenna on the channel that model_tunes() gave. CPU1. */
void model_sends(const uint8_t *frame, size_t size);
void model_tunes(unsigned channel);             /* 0: the receiver is off */
bool model_supplied(void);
_Noreturn void model_wrong(const char *what);   /* a rule of the library is broken */

/* The library's side. The interrupt of its receiver, and with it a frame. */
void library_interrupt(void *unused);
/* Its transmit buffers do not empty. */
extern bool model_jam;

/* Counted over all starts. */
typedef struct {
    uint32_t starts, searches, joins;
    uint32_t delivered, freed;  /* received frames handed over, and given back */
    uint32_t no_buffer;         /* received frames that found none */
    uint32_t taken, full;       /* frames to send, and refusals of one */
    uint32_t most_held;         /* received frames in use at once */
} model_counts_t;
extern model_counts_t model_counts;
