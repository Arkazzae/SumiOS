#pragma once

#include "../common/service.h"

enum { CHANNELS = 14, HISTORY = 54, GAP = -128, ECHOES = 4, HOST_MAX = 254 };
typedef enum { CONNECTION, BANDS, MONITOR, PING, DNS, WAKE, TOOLS } tool_t;
typedef enum { MENU, EDIT, CONFIRM, REPORT } screen_t;
typedef enum { INFO, LEVEL, CHANNEL_MAP, ECHO, LOOKUP, SEND } request_t;

typedef struct {
    char name[33], security[8], address[16], mask[16], gateway[16], dns[16];
    int channel, rssi;
} connection_t;

typedef struct {
    int8_t samples[HISTORY];
    int count;
    unsigned drops;
    bool offline, slow;
} monitor_t;

typedef struct {
    char address[16];
    int latency[ECHOES], count, received, sum;
} ping_t;

typedef struct {
    screen_t screen;
    tool_t tool;
    request_t request;
    int status;
    int64_t due, asked; /* The next request, and when the tool was started. */
    char host[HOST_MAX + 1], mac[18];
    bool invalid;
    connection_t wifi;
    monitor_t monitor;
    ping_t ping;
    int levels[CHANNELS], channel;
    char reply[1505]; /* Up to 32 rows of 47 bytes from the Wi-Fi service. */
} toolkit_t;

void toolkit_view(const toolkit_t *a, gfx_surface_t *s, int64_t now);
