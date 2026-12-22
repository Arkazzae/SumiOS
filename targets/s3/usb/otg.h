#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Shared EP0, interrupt IN 1 and an optional pair of bulk endpoints. */
enum { USB_STALL = -1, USB_OUTPUT = -2, USB_CONTROL = 160, USB_INTERRUPT = 16 };
typedef struct {
    int (*setup)(const uint8_t setup[8], uint8_t reply[USB_CONTROL]);
    bool (*output)(const uint8_t *packet, unsigned count);
    void (*reset)(void);
    void (*suspend)(bool suspend);
    void (*receive)(const uint8_t *packet, unsigned count);
} otg_function_t;

bool otg_start(const otg_function_t *function);
void otg_connect(bool on);
void otg_release(void);
bool otg_poll(void);
void otg_address(unsigned value);
bool otg_interrupt(bool on, bool halted);
bool otg_ready(void);
void otg_send(const uint8_t *packet, unsigned count);
bool otg_bulk(bool on);
bool otg_bulk_halt(bool in, bool halted);
bool otg_bulk_ready(void);
void otg_bulk_send(const uint8_t *packet, unsigned count);
void otg_bulk_listen(void);

/* Only these operations differ between the board and the two bus models. */
uint32_t otg_read(uint32_t address);
void otg_write(uint32_t address, uint32_t value);
void otg_delay(unsigned us);
uint64_t otg_chip(void); /* This chip's own number. Never show it to a computer. */
