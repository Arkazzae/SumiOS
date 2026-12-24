/* Espressif's Bluetooth controller in the place of our own radio, ble/board.h,
 * under Bluetooth's task (ble/system.c). The controller has CPU1 and the memory
 * of the closed Wi-Fi driver, which cannot run beside it: whoever owns the PHY
 * (radio/owner.h) has both. The caller owns it from before a start until
 * s3_ble_radio_stop() has returned, or a start has failed.
 *
 * What it does goes into the log (log.h). Everything runs on CPU0, on the
 * scheduler's stack. */
#pragma once
#include "../ble/host.h"

/* The task's memory, ram_ble of the RAM plan. */
typedef struct {
    ble_host_t host;
    ble_controller_t controller;    /* the adapter's while the radio is on */
    uint32_t again, due, until;     /* next look for the radio, next poll, end of a linger or a goodbye */
    uint8_t breaks;
    bool lingers, unsaved;
} s3_ble_memory_t;

/* 0: call again after S3_BLE_LOOK ms. 1: it runs, and m->controller is filled in
 * for ble_on(). -1: it failed and is off. */
int s3_ble_radio_start(s3_ble_memory_t *m, uint32_t now);
/* Takes in what came, which calls the host. Again after as many ms as it says,
 * or once s3_ble_radio_told(). */
uint32_t s3_ble_radio_poll(uint32_t now);
bool s3_ble_radio_told(void);
/* It stopped working. Stop it. */
bool s3_ble_radio_broken(void);
/* An orderly stop, for a host that is off: true once it has happened. */
bool s3_ble_radio_end(uint32_t now);
/* Silence at once, from any state. Nothing is left in the memory. */
void s3_ble_radio_stop(void);

/* Between two sectors of a longer change of the flash. CPU1 stands still for
 * some 45 ms while one is erased, and with the next right behind it the other end
 * of a link hears nothing until it gives up. So with a link this waits for one
 * of its events: 35 ms at most intervals that computers choose. */
void s3_ble_radio_rest(void);

enum {
    S3_BLE_LOOK = 10,
    S3_BLE_REST = 5,            /* ms for what the event brings, on top of the interval */
    S3_BLE_REST_MOST = 100,
};
