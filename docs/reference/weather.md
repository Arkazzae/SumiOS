# Weather

[`sumios/weather.h`](../../sdk/include/sumios/weather.h). The system fetches a forecast of 6 hours and keeps the last one, also through a restart. All apps share it. **Interface 4** and later.

<!-- frame
typedef struct { int count; os_forecast_t forecast; os_weather_state_t state; } state_t;
-->

A request ends as `OS_WEATHER_OFFLINE` in the simulator, and on the device when it cannot join a network.

## os_place_t

```c type
typedef struct {
    char name[32];
    int32_t latitude, longitude;
} os_place_t;
```

- `name`: UTF-8, 1 to 31 bytes. It stays on the device.
- `latitude`, `longitude`: in 1/1000 of a degree, north and east positive. Only these go to Open-Meteo.

## os_forecast_t

```c type
typedef struct {
    int8_t temperature;
    uint8_t rain;
    uint8_t code;
} os_hour_t;

typedef struct {
    os_place_t place;
    uint32_t first;
    os_hour_t hours[OS_WEATHER_HOURS];
} os_forecast_t;
```

- `place`: what the forecast is for, which may be a place another app asked for.
- `first`: the start of the first hour, in seconds since 1970 UTC. 0 until there has been a forecast.
- `hours`: `OS_WEATHER_HOURS` (6) of them. `temperature` is in °C, `rain` is the chance of rain in percent, and `code` is the WMO weather code, such as 0 for a clear sky and 61 for light rain.

## os_weather_request

```c
bool os_weather_request(const os_place_t *place);
```

Fetches the forecast for a place in the background. It turns Wi-Fi on, unless the user has switched Wi-Fi off in Settings, and goes on after the app has closed.

**Returns** `false` when a request is already running, or for a place without a name or outside ±90° and ±180°. `true` does not mean that it will succeed: follow the state.

```c
os_place_t place = {"Kraków", 50062, 19937};
if (key->code == OS_KEY_ENTER && key->kind == OS_PRESS)
    os_weather_request(&place);
```

## os_weather_read

```c
os_weather_state_t os_weather_read(os_forecast_t *out);
```

Copies the last forecast that arrived and says how the request is doing. It never starts Wi-Fi. With `NULL` you get only the state.

| Returns | Meaning |
| --- | --- |
| `OS_WEATHER_IDLE` (0) | Nothing is running |
| `OS_WEATHER_LOADING` (1) | On its way |
| `OS_WEATHER_OFFLINE` (2) | Wi-Fi is off or did not connect |
| `OS_WEATHER_FAILED` (3) | The service did not answer, or not enough memory |

While one loads, and after it failed, the previous forecast stays in `out`. So always look at `first`:

```c
a->state = os_weather_read(&a->forecast);
if (!a->forecast.first)
    return a->state == OS_WEATHER_LOADING ? now + 500000 : OS_NEVER;
```
