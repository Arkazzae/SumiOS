# Architecture

This is the plan. Nothing here is built yet.

## Foundation

CardOS is one firmware image written in C on ESP-IDF, Espressif's SDK. FreeRTOS, Wi-Fi, Bluetooth, TLS and the file system come from the SDK. The drivers for the board, the renderer, the interface and the apps are our own. There is no Arduino, M5Unified or LVGL.

## Layout

| Path | Contents |
| --- | --- |
| `main/` | Start-up only |
| `components/board/` | Drivers: panel, keyboard, audio, battery, microSD, infrared, motion sensor |
| `components/gfx/` | Surfaces, drawing, text, layers and streaming; assembly for the hot loops |
| `components/ui/` | System look: focus, lists, dialogs, text fields, motion |
| `components/system/` | App lifecycle, input, settings, storage, network, power |
| `apps/<name>/` | One folder per app |
| `tools/` | Font and icon converters, desktop simulator |
| `tests/` | Tests that run on a computer |

Dependencies point one way: `apps` → `ui` → `gfx`, and `system` → `board`. `gfx` and `ui` do not include SDK headers, so they also compile on a computer.

## Apps

Apps are compiled into the firmware, so opening one is instant and needs no restart.

- An app is a table of functions: open, close, event and draw.
- It gets a block of memory when it opens, and the system takes the whole block back when it closes. An app cannot leak.
- It owns the screen and may use any colour. System dialogs appear on a separate layer above it.
- Work that has to outlive the app, such as music playback, belongs to a system service.

The chip cannot isolate apps from each other, so a crash restarts the device. It should be back in the launcher within a second or two, naming the app that failed.

## Tasks

| Core 1 | Core 0 |
| --- | --- |
| Input, sending frames, drawing and app code | Wi-Fi, Bluetooth, TLS, audio, storage |

Input comes from the keyboard controller's interrupt. A slow poll backs it up, because the interrupt alone has been seen to stall. Tasks sleep until they have something to do.

## Simulator

`gfx` and `ui` run in a desktop window with the same pixels as the device. The simulator also renders every system screen to an image, and the tests compare those with approved ones. Most interface work needs no device.

## Order of work

1. **Skeleton.** The firmware builds, starts and logs over USB. Every push is built automatically.
2. **Panel.** Driver and streaming, then the measurements in [rendering.md](rendering.md). The rest waits for the result.
3. **Drawing.** Primitives, text, simulator, image tests.
4. **Interface.** Keyboard, focus, lists, dialogs, motion.
5. **System screens.** Boot, home, launcher, search.
6. **Services.** microSD, settings, Wi-Fi, time, sleep.
7. **First apps.** Files and Notes.

The repository goes public after step 7.
