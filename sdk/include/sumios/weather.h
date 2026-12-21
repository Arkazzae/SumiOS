/* A forecast requested by the user. Reading it never starts Wi-Fi. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { OS_WEATHER_HOURS = 6 };

typedef struct {
    char name[32]; /* Displayed locally. Only the coordinates go to Open-Meteo. */
    int32_t latitude, longitude; /* Thousandths of a degree. North and east are positive. */
} os_place_t;

typedef struct {
    int8_t temperature; /* Celsius, rounded to the nearest degree. */
    uint8_t rain;       /* Probability of precipitation in percent. */
    uint8_t code;       /* WMO weather code. */
} os_hour_t;

typedef struct {
    os_place_t place;
    uint32_t first; /* First hour, seconds since 1970 UTC. Zero until the first success. */
    os_hour_t hours[OS_WEATHER_HOURS];
} os_forecast_t;

typedef enum {
    OS_WEATHER_IDLE, OS_WEATHER_LOADING, OS_WEATHER_OFFLINE, OS_WEATHER_FAILED
} os_weather_state_t;

/* Starts a request in the background. False for an invalid place or a request already running.
 * The last successful forecast stays readable while a new one loads and if the request fails. */
bool os_weather_request(const os_place_t *place);
/* `out` may be NULL, for the state alone. */
os_weather_state_t os_weather_read(os_forecast_t *out);
