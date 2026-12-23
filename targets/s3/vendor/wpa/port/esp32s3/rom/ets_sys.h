/* The ROM's timer, laid out like vk_timer_t. */
#pragma once
#include <stdint.h>
typedef void ETSTimerFunc(void *arg);
typedef struct {
    void *next;
    uint32_t expire, period;
    ETSTimerFunc *fn;
    void *arg;
} ETSTimer;
