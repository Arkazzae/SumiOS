/* The two CPUs of send.c's tests: threads of which one runs at a time. A CPU can
 * lose its turn at each step, that is before each word it shares, each row it
 * copies and whatever else the test calls a step. The test says when.
 *
 * send.c sees the hooks at the top. One test file defines SEND_MODEL and gets the
 * rest. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

bool model_g0(void);
void model_restart(void);
uint32_t model_cycles(void);
void model_step(void);
void model_row(unsigned y);
void model_shut(uint32_t address);
uint32_t model_get(const uint32_t *word);
void model_put(uint32_t *word, uint32_t value);

#ifndef SEND_MODEL
#define ROW(y) model_row(y)
#define SHUT(address) model_shut(address)
static inline uint32_t cycles(void) { return model_cycles(); }
static inline uint32_t get(const uint32_t *p) { return model_get(p); }
static inline void put(uint32_t *p, uint32_t v) { model_put(p, v); }
#else
#include <pthread.h>
#include <stdlib.h>

/* send.c's shared words, as idle.S and CPU1 know them. */
enum { ASKED, DONE, FAULT = 4, PC, CALLER, CAUSE };

static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    void (*entry)(void);
    int turn;          /* the CPU that runs */
    bool started, held; /* CPU1 has a thread; it is in its reset */
    unsigned starts, stops;
} cpus = {.lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER, .held = true};

static _Thread_local int cpu; /* which one this is */

static void cpus_give(int to)
{
    pthread_mutex_lock(&cpus.lock);
    cpus.turn = to;
    pthread_cond_broadcast(&cpus.changed);
    while (cpus.turn != cpu)
        pthread_cond_wait(&cpus.changed, &cpus.lock);
    pthread_mutex_unlock(&cpus.lock);
    if (cpu && cpus.held)
        pthread_exit(NULL);
}

/* The other one's turn, if there is another. */
static void cpus_switch(void)
{
    if (!cpus.held)
        cpus_give(!cpu);
}

static void *cpus_one(void *arg)
{
    (void)arg;
    cpu = 1;
    pthread_mutex_lock(&cpus.lock);
    while (cpus.turn != 1)
        pthread_cond_wait(&cpus.changed, &cpus.lock);
    pthread_mutex_unlock(&cpus.lock);
    if (!cpus.held)
        cpus.entry();
    return NULL;
}

/* The reset takes CPU1 wherever it stands. */
static void cpus_stop(void)
{
    if (!cpus.started)
        return;
    cpus.held = true;
    pthread_mutex_lock(&cpus.lock);
    cpus.turn = 1;
    pthread_cond_broadcast(&cpus.changed);
    pthread_mutex_unlock(&cpus.lock);
    pthread_join(cpus.thread, NULL);
    cpus.turn = 0;
    cpus.started = false;
    ++cpus.stops;
}

static void cpus_start(void (*entry)(void))
{
    cpus_stop();
    cpus.entry = entry;
    cpus.held = false;
    cpus.started = true;
    ++cpus.starts;
    if (pthread_create(&cpus.thread, NULL, cpus_one, NULL))
        abort();
}
#endif
