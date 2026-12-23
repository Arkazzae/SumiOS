/* The chip under the whole path of Wi-Fi as the product would run it: the
 * system's part, the manager, the station, both drivers and the PHY code, with
 * made-up transmit data. wifi_manager_bridge.c is above it, built with
 * WIFI_PATH, and test_wifi_path.py around both. */
#pragma once
#include "../wifi/radio.h"

typedef enum {
    PATH_LOSS,      /* of so many attempts the last one is lost; 0: none */
    PATH_DEAF,      /* nobody acknowledges */
    PATH_KEEPS,     /* the hardware keeps the next frame */
    PATH_LINE,      /* what a transmit line reads back */
    PATH_LINE_CLEARS, /* and whether it can be set to zero by hand */
    PATH_WARM,      /* the sensor's reading */
    PATH_GUARD,     /* the watchdog runs */
    PATH_DATA,      /* the made-up data, or what ships */
    PATH_NO_LOCK,   /* the PLL does not start */
} path_knob_t;

typedef struct {
    uint32_t attempts, lost, acked, missed; /* frames to us with and without an ACK */
    uint32_t most, most_air;                /* attempts and us on the air in a second */
    uint32_t dropped, warmed, writes;
} path_counts_t;

extern uint8_t s3_wifi_model_memory[65536];

void path_reset(void);
s3_radio_port_t path_port(const uint8_t mac[6]);
void path_step(uint32_t ms);             /* the time, at least */
bool path_on(void);                      /* it receives */
unsigned path_channel(void);
void path_arrives(const uint8_t *frame, unsigned size, int rssi, unsigned channel);
void path_turn(unsigned knob, unsigned value);
path_counts_t path_counts(void);
unsigned path_broken(void);              /* rules of the hardware not kept */

/* From the chip to the bridge. */
void path_sent(const uint8_t *frame, unsigned size);

/* The PHY's half, wifi_path_phy.c. */
void phy_model_reset(void);
uint32_t phy_model_read(uint32_t a);
void phy_model_write(uint32_t a, uint32_t v);
uint32_t *phy_model_slot(uint32_t a);
void phy_model_turn(unsigned knob, unsigned value);
unsigned phy_model_loud(void);           /* the baseband started while something was open */
