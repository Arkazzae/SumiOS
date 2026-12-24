/* The CPU under vendor/kernel.c for host tests. Every task is a thread, and
 * one of them runs at a time. The clock stands still unless a test spends
 * time or every task waits. An interrupt comes only where the test puts one:
 * when its time is reached, or as soon as nothing is masked. */
#pragma once
#include "../vendor/kernel.h"

enum { VENDOR_MHZ = 80 };

/* A new machine whose cycle counter starts there. */
void vendor_host_start(uint32_t cycles);
/* vk_run in the caller's thread until a task calls the second. */
void vendor_host_run(void);
void vendor_host_end(void);
/* Or this CPU beside the caller's: vk_run() returns at once, and the tasks run
 * for that long while the caller waits. One of the two runs at a time. */
void vendor_host_beside(void);
void vendor_host_pass(uint32_t us);
/* Into its reset, wherever it is. */
void vendor_host_off(void);
/* The running task computes for that long. Interrupts and higher tasks come
 * in between. */
void vendor_host_spend(uint32_t us);
/* An interrupt: now or as soon as it can come, or at a time. */
void vendor_host_raise(void (*fn)(void *), void *arg);
void vendor_host_at(uint64_t us, void (*fn)(void *), void *arg);
bool vendor_host_masked(void);
/* How often a task left its stack, instead of stopping the system. */
extern unsigned vendor_host_broken;
