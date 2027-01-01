# Reference

Every function, type and constant an app can use. `#include "sumios.h"` brings in all of it.

| Page | What is in it |
| --- | --- |
| [The app](app.md) | [`os_app_t`](app.md#os_app_t), when each function is called and how long it may take, [`os_memory`](app.md#os_memory) for a large app, [`os_become`](app.md#os_become) for the network and that memory in turns, [display handover](app.md#os_frame_acquire), [readiness](app.md#os_frame_ready) and [line scaling](app.md#os_frame_bgr555) |
| [Keys](key.md) | [`os_key_t`](key.md#os_key_t), [`os_typing`](key.md#os_typing), [`os_key_text`](key.md#os_key_text) |
| [Surface and colour](gfx-surface.md) | [`gfx_rgb`](gfx-surface.md#gfx_rgb), [`gfx_clear`](gfx-surface.md#gfx_clear), [`gfx_surface_clip`](gfx-surface.md#gfx_surface_clip), writing pixels |
| [Shapes, pictures and icons](gfx-shapes.md) | [`gfx_rect`](gfx-shapes.md#gfx_rect), [`gfx_round`](gfx-shapes.md#gfx_round), [`gfx_image`](gfx-shapes.md#gfx_image), [`gfx_icon`](gfx-shapes.md#gfx_icon), [`gfx_arc`](gfx-shapes.md#gfx_arc) and other outlines |
| [Text and numbers](gfx-text.md) | [`gfx_text`](gfx-text.md#gfx_text), measuring and cutting text, [`gfx_number`](gfx-text.md#gfx_number) |
| [System](system.md) | [`os_font`](system.md#os_font), [`os_time`](system.md#os_time), [`os_save`](system.md#os_save), [`os_card`](system.md#os_card), [`os_notify`](system.md#os_notify), [`os_tone`](system.md#os_tone), [`os_tilt`](system.md#os_tilt), [`os_random`](system.md#os_random), cities, language |
| [Files](files.md) | [`os_open`](files.md#os_open), folders, [`os_error`](files.md#os_error), a file in another app with [`os_open_with`](files.md#os_open_with) |
| [Data in flash](flash.md) | [`os_flash_room`](flash.md#os_flash_room), [`os_flash_start`](flash.md#os_flash_start), [`os_flash_add`](flash.md#os_flash_add) for some hundred KB that an app only reads |
| [Music and radio](play.md) | [`os_play`](play.md#os_play) and its controls |
| [Weather](weather.md) | [`os_weather_request`](weather.md#os_weather_request), [`os_weather_read`](weather.md#os_weather_read) |
| [Notes](devices.md#os_notes) | [`os_notes`](devices.md#os_notes), up to eight at once |
| [HTTPS requests](http.md) | [`os_http`](http.md#os_http), [`os_http_stream`](http.md#os_http_stream), [`os_http_read`](http.md#os_http_read), [`os_account`](http.md#os_account) |
| [C library](c-library.md) | What works from `string.h`, `stdlib.h`, `stdio.h` and `math.h` |

Reserved for official apps. Yours is refused on the device:

| Page | What is in it |
| --- | --- |
| [Microphone, infrared, keyboard and gyroscope](devices.md) | `os_voice`, `os_ir`, `os_hid`, `os_turn`, [`os_steps`](devices.md#os_steps) |
| [Requests of the network apps](connect.md) | `os_request`, `os_response` |
| [Chat](chat.md), [VPN](vpn.md), [Encryption for Passwords](vault.md) | One app each |

Around the code: [app.json](app-json.md), [limits](limits.md), [build errors](build-errors.md).

## Simulator and device

An entry says so when the two differ.

- **Simulator** runs your code on the computer, compiled for the computer. Tests use the same stand-in for the system.
- **Device** is [the system for the Cardputer](../../targets/s3/README.md). It asks its owner before it starts [an app from outside](../owner/apps.md#apps-from-outside-sumios). [What works](../owner/README.md#what-works) says how much of it has run on a real board.
