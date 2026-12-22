# Limits

## An app

| Limit | Value | Set in |
| --- | --- | --- |
| Memory for everything that changes | 49,152 bytes | [app.h](../../sdk/include/sumios/app.h) <!-- OS_MEMORY_MAX = 48 * 1024 --> |
| State of a [large app](app.md#os_memory) | 8,192 bytes | [app.h](../../sdk/include/sumios/app.h) <!-- OS_STATE_MAX = 8 * 1024 --> |
| Block of a large app | 204,800 bytes | [app.h](../../sdk/include/sumios/app.h) <!-- OS_BLOCK_MAX = 200 * 1024 --> |
| Stack, of which drawing takes up to 5 KB | 12,288 bytes | [app_ram.h](../../components/system/src/app_ram.h) <!-- APP_STACK = 12 * 1024 --> |
| Code, constants, icon and cover, in pages of 64 KB | 4 pages | [build.py](../../tools/apps/build.py) <!-- PAGES_MAX = 4 --> |
| Names and icon | 4,096 bytes, with the header | [build.py](../../tools/apps/build.py) <!-- HEAD = 4096 --> |
| `open`, `key` and `draw` | 3 s | [screen.c](../../components/system/src/screen.c) <!-- CALL_US    (3000 * 1000LL) ; / 1000000 --> |
| `close` | 1 s | [screen.c](../../components/system/src/screen.c) <!-- CLOSE_US   (1000 * 1000LL) ; / 1000000 --> |
| Between two pictures | 16,812 µs | [stage.c](../../tools/stage/stage.c) <!-- REFRESH = 16812 --> |

## Screen

| Constant | Value | |
| --- | --- | --- |
| `GFX_W` | 240 | Columns |
| `GFX_H` | 135 | Visible rows |
| `GFX_ROWS` | 136 | Rows in memory |

## Saved values and the card on the home screen

| Limit | Value | Set in |
| --- | --- | --- |
| A saved value | 1,024 bytes | [values.c](../../components/system/src/values.c) <!-- VALUE_MAX = 1024 --> |
| The name of a value | 15 bytes and a zero | [values.c](../../components/system/src/values.c) <!-- NAME = 16 ; - 1 --> |
| Each text of a card | 47 bytes shown | [shell.h](../../components/shell/include/shell/shell.h) <!-- SHELL_CARD_TEXT = 47 --> |
| Apps with a card | 4 | [shell.h](../../components/shell/include/shell/shell.h) <!-- SHELL_CARDS = 4 --> |

The space for all saved values depends on the build: a share of the settings partition on the release system, 12 KB for all apps on the native one.

## Files

| Limit | Value | Set in |
| --- | --- | --- |
| Open files and folders | 4 | [fat.h](../../components/system/src/fat.h) <!-- FILES_OPEN = 4 --> |

| Constant | Value | |
| --- | --- | --- |
| `OS_PATH_MAX` | 511 | Bytes of a path |
| `OS_NAME_MAX` | 255 | Bytes of a name |

## Music and radio

| Constant | Value | |
| --- | --- | --- |
| `OS_TRACKS_MAX` | 32 | Tracks in a list |
| `OS_TRACKS_TEXT` | 4096 | Bytes of all texts of a list |
| `OS_SOURCE_MAX` | 511 | Bytes of an address or a path |
| `OS_SAYS_MAX` | 127 | Bytes of what a stream says |
| `OS_PICTURE_SIZE` | 96 | Side of a track's picture |
| `OS_ALBUM_SIZE` | 76 | Side of a cover from `os_play_album` |

## HTTPS requests

| Limit | Value | Set in |
| --- | --- | --- |
| Declared hosts | 8 | [rules.h](../../targets/s3/svc/rules.h) <!-- RULES_HOSTS = 8 --> |
| Fields of an account | 8 | [rules.h](../../targets/s3/svc/rules.h) <!-- RULES_FIELDS = 8 --> |
| A value of an account | 256 bytes | [rules.h](../../targets/s3/svc/rules.h) <!-- RULES_VALUE = 256 --> |
| Name and value of `auth` in `app.json` | 192 bytes | [rules.h](../../targets/s3/svc/rules.h) <!-- RULES_AUTH_TEXT = 192 --> |
| A URL | 512 bytes | [rules.h](../../targets/s3/svc/rules.h) <!-- SVC_URL_MAX = 512 --> |
| Headers of an answer | 2,048 bytes | [svc.h](../../targets/s3/svc/svc.h) <!-- SVC_HEAD_MAX = 2048 --> |
| Redirects | 3 | [app_http.c](../../targets/s3/svc/app_http.c) <!-- REDIRECTS = 3 --> |
| A whole request with its answer | 60 s | [app_http.c](../../targets/s3/svc/app_http.c) <!-- REQUEST_TIME = 60000 ; / 1000 --> |

A request has at most `OS_REQUEST_MAX` and an answer at most `OS_RESPONSE_MAX` bytes, as below, and [less in an app that uses much memory](http.md#memory).

## Reserved services

| Constant | Value | |
| --- | --- | --- |
| `OS_WEATHER_HOURS` | 6 | Hours of a forecast |
| `OS_REQUEST_MAX` | 9216 | Bytes of a request |
| `OS_RESPONSE_MAX` | 20480 | Bytes of an answer |
| `OS_VOICE_RATE` | 11025 | Samples per second |
| `OS_CHAT_MESSAGES` | 11 | Messages in a conversation |
| `OS_CHAT_CONTEXT` | 2048 | Bytes of a conversation |
| `OS_CHAT_REPLY` | 2048 | Bytes of an answer with its end |
| `OS_VAULT_LIMIT` | 16384 | Bytes to encrypt at once |
| `OS_KDF_ROUNDS` | 600000 | Rounds of the key derivation |

## Interface

| Constant | Value | |
| --- | --- | --- |
| `SUMIOS_API` | 4 | The interface this SDK builds for. The release system runs apps for 1 to 4, the native build only for 4. [Versions](../versioning.md#app-interface) says what each one added |
