#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What is known of the last hang or fault. The handler writes it to RTC
 * slow memory, which a reset of the digital core keeps, and never touches
 * flash: the fault may have come in the middle of a flash command, and a
 * watchdog may not wait for an erase. The next start of the same build
 * reads it once and keeps a copy in the settings volume, as the reset
 * button and a flat battery clear RTC memory.
 *
 * It holds no stack, no memory and no register but the three below, and
 * those only while they point into the chip's memory map. */
/* A new kind goes last: an older build reads the kept copy after a
 * rollback, and drops a record of a kind that it does not know. */
enum { S3_CRASH_NONE, S3_CRASH_HANG, S3_CRASH_FAULT, S3_CRASH_DOUBLE, S3_CRASH_BREAK,
       S3_CRASH_STOP, S3_CRASH_STACK, S3_CRASH_KINDS };
enum { S3_CRASH_MAGIC = 0x31524353 /* SCR1, one for each layout */, S3_RUN_MAGIC = 0x314e5552 };
typedef struct {
    uint32_t magic;
    uint8_t kind;
    uint8_t cause;    /* EXCCAUSE of a fault, DEBUGCAUSE of a break or stack. */
    uint8_t task;     /* The scheduler's task, from 1. 0 between two. */
    uint8_t zero;
    uint32_t pc;      /* 0 when not known. */
    uint32_t caller;  /* Where the function returns to. */
    uint32_t address; /* What a load or store asked for. */
    uint32_t seconds; /* Since the start. */
    uint32_t build;   /* The first word of the resident image's SHA-256. */
    char app[16], app_version[16], version[32];
    uint32_t check;
} s3_crash_t;
_Static_assert(sizeof(s3_crash_t) == 96, "crash record");

/* The run in progress, kept up to date for a watchdog that leaves nothing
 * but its reset cause. */
typedef struct {
    uint32_t magic, build, ms, task;
    char app[16], app_version[16], version[32];
    uint32_t boundary, spent; /* The guard's, see guard.h. */
    bool guarded;
} s3_run_t;
typedef struct {
    s3_crash_t crash;
    s3_run_t run;
} s3_kept_t;
_Static_assert(sizeof(s3_kept_t) == 188, "RTC memory map in README.md");
#ifdef __XTENSA__
/* After the loader's trial record and its handoff (update/ota.h). */
#define S3_KEPT ((s3_kept_t *)0x50000100)
#else
extern s3_kept_t s3_kept;
#define S3_KEPT (&s3_kept)
#endif

/* First thing in a start, with the reset cause. Keeps a sound record of
 * this very build, or makes one from the run that a watchdog ended, and
 * begins a new run. */
void s3_crash_boot(uint32_t reset, uint32_t build, const char version[32]);
/* The record once, then never again. */
bool s3_crash_take(s3_crash_t *out);
/* The app in front, NULL for none. */
void s3_crash_app(const char *id, const char *version);

/* The copy in the settings volume, which later builds can read too. */
void s3_crash_keep(const s3_crash_t *crash);
bool s3_crash_last(s3_crash_t *out);
/* Five short lines for a bug report: app, what happened, where, at which
 * address in which build, and the system's version. */
enum { S3_CRASH_TEXT = 180 };
void s3_crash_text(const s3_crash_t *crash, char out[S3_CRASH_TEXT]);

/* DEBUGCAUSE bit of a DBREAK match (ESP-IDF v6.1.1,
 * components/xtensa/include/xtensa/corebits.h:142). */
enum { S3_DEBUGCAUSE_DBREAK = 0x04 };

/* The debug vector reports a BREAK instruction and a hit of the stack's
 * watchpoint alike, as S3_CRASH_BREAK with DEBUGCAUSE as the cause.
 * Inlined into the fault handler, which may not call into flash. */
static inline __attribute__((always_inline)) unsigned s3_fault_kind(unsigned kind, uint32_t cause)
{
    return kind == S3_CRASH_BREAK && cause & S3_DEBUGCAUSE_DBREAK ? S3_CRASH_STACK : kind;
}

/* From the fault handler, in internal RAM and without constants in flash. */
void s3_fault_record(unsigned kind, uint32_t pc, uint32_t caller, uint32_t cause, uint32_t address);
