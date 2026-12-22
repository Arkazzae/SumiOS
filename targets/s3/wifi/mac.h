/* Receive side of the ESP32-S3 Wi-Fi MAC. It sets up the RX descriptor
 * ring, puts the MAC in promiscuous (sniffer) mode, polls the ring and
 * hands frames on. It never transmits: send() refuses every frame, no
 * TX register is written, and the address filters that make the
 * hardware acknowledge frames stay off in every slot.
 *
 * The PHY must already be powered, calibrated and tuned. The caller
 * passes a tune() hook for channel changes. Register facts and their
 * sources are in ../radio/notes/wifi-mac.md. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "driver.h"

enum {
    WIFI_MAC_BASE = 0x60033000u,
    WIFI_MAC_META = 48,          /* RX header before the 802.11 frame */
    WIFI_MAC_BUFFER = 1600,      /* bytes per buffer, header included */
    WIFI_MAC_CANARY = 0xdeadbeefu,
    WIFI_MAC_SPIN = 100000,      /* polls before a handshake times out */
};

/* One RX descriptor in device memory (lldesc layout). The hardware
 * reads and writes it; `next` and `buffer` are device addresses. */
typedef struct {
    volatile uint32_t word;
    uint32_t buffer;
    volatile uint32_t next;
} wifi_mac_desc_t;

/* Register access for tests. NULL in wifi_mac_config_t means direct
 * 32-bit loads and stores at WIFI_MAC_BASE. `offset` is from that base. */
typedef struct {
    uint32_t (*read)(void *context, unsigned offset);
    void (*write)(void *context, unsigned offset, uint32_t value);
} wifi_mac_io_t;

/* One received frame. `frame` excludes the FCS. `meta` is the 48-byte
 * RX header the hardware wrote before it. `channel` is 0 if two retunes
 * passed while the frame waited in the ring. */
typedef struct {
    const uint8_t *frame;
    unsigned size;
    int rssi;
    unsigned channel;
    const uint8_t *meta;
} wifi_mac_rx_t;

typedef struct {
    void *context;            /* passed to every hook except receive */
    void *sink;               /* passed to receive */
    const wifi_mac_io_t *io;
    /* Device address of a RAM pointer. NULL: the pointer itself. */
    uint32_t (*address)(void *context, const void *pointer);
    /* Pulse the MAC reset (SYSTEM_WIFIMAC_RST in SYSCON WIFI_RST_EN) with
     * the PHY left as it is. Called first by wifi_mac_start. The MAC
     * leaves reset with RX on and a stale ring base, so a MAC that ran
     * before must be reset. phy_mac_reset() does this with the
     * transmitter held off and no filter on. May be NULL. */
    void (*reset)(void *context);
    /* Called on every poll of a hardware handshake. May be NULL. */
    void (*spin)(void *context);
    /* Retune the PHY to channel 1 to 13. The MAC sleeps meanwhile. */
    void (*tune)(void *context, unsigned channel);
    void (*receive)(void *sink, const wifi_mac_rx_t *rx);
    uint32_t (*milliseconds)(void *context);
    bool (*random)(void *context, uint8_t *out, unsigned size);
} wifi_mac_config_t;

typedef struct {
    uint32_t frames;    /* delivered */
    uint32_t bad_state; /* rx_state not 0 */
    uint32_t bad_size;  /* length out of range */
    uint32_t split;     /* frame spread over several descriptors */
    uint32_t canary;    /* trailing canary overwritten */
    uint32_t filtered;  /* dropped by the software BSSID filter */
    uint32_t refills;   /* hardware ran out; base written again */
    uint32_t timeouts;  /* a reload or sleep handshake never finished */
    uint32_t laps;      /* times the ring index wrapped */
} wifi_mac_stats_t;

typedef struct {
    wifi_mac_config_t config;
    wifi_mac_desc_t *desc;
    uint8_t *buffers;
    unsigned count, size, head, tail;
    unsigned channel;
    /* Descriptors in the ring from before the last retune, and the channel
     * of their frames: 0 if they are from more than one. */
    unsigned old, old_channel;
    bool skipping;      /* inside a frame that spans descriptors */
    bool have_bssid;
    uint8_t bssid[6];
    wifi_mac_stats_t stats;
} wifi_mac_t;

/* Errors from wifi_mac_start. */
enum {
    WIFI_MAC_OK = 0,
    WIFI_MAC_BAD_ARGS = -1,
    WIFI_MAC_NO_READY = -2,   /* the MAC never reported ready */
    WIFI_MAC_ACK_ON = -3,     /* an address filter slot reads enabled */
};

/* Bytes of buffer memory for `count` buffers of `size`: each buffer
 * carries a trailing canary word. */
#define WIFI_MAC_BUFFERS(count, size) ((count) * ((size) + 4u))

/* Take over the MAC and start receiving. `desc` holds `count`
 * descriptors; `buffers` holds WIFI_MAC_BUFFERS(count, size) bytes,
 * 4-byte aligned. Both must lie in DRAM 0x3fc00000 to 0x3fcfffff.
 * `size` is at most 4092 and a multiple of 4. */
int wifi_mac_start(wifi_mac_t *m, const wifi_mac_config_t *config, wifi_mac_desc_t *desc,
                   uint8_t *buffers, unsigned count, unsigned size);
/* Handle at most `budget` finished descriptors. Returns how many. */
unsigned wifi_mac_poll(wifi_mac_t *m, unsigned budget);
/* Retune and remember the channel for received frames. Frames that wait in
 * the ring keep the channel they arrived on. */
void wifi_mac_channel(wifi_mac_t *m, unsigned channel);
/* NULL: every frame. Otherwise only frames from that BSSID, in software. */
void wifi_mac_filter(wifi_mac_t *m, const uint8_t *bssid);
/* Stop receiving and leave sniffer mode. Only after a wifi_mac_start() on
 * this `m`: before one it has no register hooks and writes to the MAC. */
void wifi_mac_stop(wifi_mac_t *m);
/* True if no address filter slot is enabled, that is, the hardware
 * acknowledges nothing. Reads the registers. */
bool wifi_mac_quiet(wifi_mac_t *m);
/* Descriptors the hardware has finished, counted from the head. Any
 * finished descriptor after an unfinished one counts as out of order. */
unsigned wifi_mac_ready(wifi_mac_t *m, unsigned *out_of_order);
/* Fill a station driver. send() refuses, install_key is NULL. */
void wifi_mac_driver(wifi_mac_t *m, wifi_driver_t *driver);

/* A receive hook that hands frames to a station. Pass the station as
 * the config sink. */
static inline void wifi_mac_to_station(void *station, const wifi_mac_rx_t *rx)
{
    wifi_receive((wifi_station_t *)station, rx->frame, rx->size, rx->rssi, rx->channel, false);
}
