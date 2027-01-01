# Test an app

## Look closely in the simulator

`make sim APP=level` runs an app of this repository, `node tools/sim/sim.mjs ../my-app` any other. It builds again when you save a file, and the app keeps its saved values and its card.

| To see | Use |
| --- | --- |
| Each picture of an animation | **Pause**, then **One picture**, or **Quarter speed** |
| Which pixels got a new colour | **Tint what changed** |
| A missing or full card, an unset clock, a dead sensor | The boxes under **Problems** |
| The device leaning | Drag the dot under **Tilt** |
| The app opening again | Esc or F1, then **Open again** |
| The Russian keyboard | Choose **ru** and open a text field. Press Alt + Shift or click **LAT** to switch. Backquote types ё. |

A mistake with memory stops the app, and the page shows the file and the line. The speed is the computer's, so the simulator does not tell whether the device is fast enough.

## Stop it in a debugger

The simulator prints the number of the app's process each time it starts one. Attach to it, on macOS with `lldb`:

```sh
lldb -p <process>
(lldb) breakpoint set -f app.c -n draw
(lldb) continue
(lldb) print now
(lldb) detach
```

The app's time stands still meanwhile. Saving a file starts a new process, so attach again. In VS Code with the CodeLLDB extension, put this in `launch.json`:

```json
{ "type": "lldb", "request": "attach", "name": "Simulator", "program": "${workspaceFolder}/build/sim/level/app" }
```

## Write a test

A test plays the user and the world, and compares the screen with pictures you approved. The app has to be in `apps/` of a copy of this repository. For the app from [Your first app](../first-app.md), copy the folder to `apps/tally` and save this as `apps/tally/test.c`:

```c test tally
#include "stage/stage.h"
#include "test.h"

extern const os_app_t app_tally;

int main(void)
{
    stage_open(&app_tally);
    for (int i = 0; i < 7; i++)
        stage_press(OS_KEY_ENTER, 0);
    stage_wait(500); /* Milliseconds. The animation ends. */
    CHECK(stage_picture("ring-seven"));

    /* Nothing moves, so nothing is drawn. */
    unsigned drawn = stage_drawn();
    stage_wait(1000);
    CHECK_EQ(stage_drawn(), drawn);

    /* The number is there again after the app was closed. */
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_open(&app_tally);
    CHECK(stage_picture("ring-seven"));
    TEST_END();
}
```

Build and run it from the SumiOS folder:

```sh
make build/host/app_tally && build/host/app_tally
```

The first run fails, because there is no picture to compare with. It prints where the new one is: `build/pictures/apps/tally/pictures/ring-seven.png`. Look at it. If it is right, copy it to `apps/tally/pictures/ring-seven.png` and run the test again. When a change to the app alters the picture, the test fails and leaves the new one in the same place.

Time stands still between the calls, so a test gives the same pictures on every run. It is always 14:05 on Thursday, 17 December 2026, unless you change it.

| To play | Call |
| --- | --- |
| Typing, a held key | `stage_type("Hello\n")`, `stage_hold(OS_KEY_DOWN, 1000)` |
| A file on the card, no card | `stage_file("/notes/a.txt", "text")`, `stage_card_in(false)` |
| No room for saved values, a new user | `stage_values_full(true)`, `stage_forget()` |
| Another language, clock or position | `stage_language("pl")`, `stage_time(NULL)`, `stage_tilt(&tilt)` |
| The network going away | `stage_network(false)` |
| No memory for the large table of [`os_become`](../reference/app.md#os_become), the Portal on | `stage_room(STAGE_NO_ROOM)`, `stage_room(STAGE_PORTAL)` |
| Flash full of apps, or one that fails, for [`os_flash_add`](../reference/flash.md#os_flash_add) | `stage_flash(0, 0)`, `stage_flash_fails(true)` |
| A file from another app, an app for `os_opener` | `stage_opened("/books/a.epub")` before `stage_open`, `stage_opener("epub", &reader)` |
| An answer to `os_http` | `stage_http_text(200, "text/plain", "text")`, [more](internet.md#test-it) |

| To check | Call |
| --- | --- |
| What the app wrote | `stage_file_text("/notes/a.txt")` |
| Its card on the home screen | `stage_home_card()` |
| What it posted with `os_notify` | `stage_notice(0, &waits)`, `stage_mute(true)` for an app the owner has muted |
| What it handed over with `os_open_with` | `stage_asked(&id)`, and the app is closed |
| Which of its tables is open | `stage_app() == &app_viewer` |
| The last tone, the notes of `os_notes` | `stage_tone()`, `stage_notes(notes, &wave)` |

[`stage.h`](../../tools/stage/stage.h) has the rest, and [`apps/level/test.c`](../../apps/level/test.c) is a short example with a sensor and two languages. `make test` runs the tests of all apps and of the system.

Before you give the app to anyone, [build the package](../first-app.md#6-make-the-package): only that finds global variables and functions the device lacks.
