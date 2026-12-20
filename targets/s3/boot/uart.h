#pragma once

/* ESP32-S3 UART0. The boot ROM has already set up the console. */
static inline void emit(const char *text)
{
    volatile unsigned *fifo = (volatile unsigned *)0x60000000;
    volatile unsigned *status = (volatile unsigned *)0x6000001c;
    while (*text) {
        unsigned tries = 100000;
        while (((*status >> 16) & 1023) >= 127)
            if (!--tries)
                return;
        *fifo = (unsigned char)*text++;
    }
}
