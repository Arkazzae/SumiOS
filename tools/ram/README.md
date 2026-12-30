# RAM plan

`plan.py` gives every large static buffer one address. Two buffers share memory only if no allowed
mode has both alive. It needs Python 3 and nothing else.

    python3 tools/ram/plan.py                         report on the terminal
    python3 tools/ram/plan.py --write DIR             ram_plan.ld, ram_plan.h, ram_link.opts
    python3 tools/ram/plan.py --map primary.map       compare with a link map
    python3 tools/ram/plan.py --map primary.map --strict
                                                      and exit 1 on any difference; the build uses it
    python3 tools/ram/plan.py --room 1536             with room for test data, see below
    python3 tools/ram/plan.py --data DIR              read the three JSON files from another folder

Exit 0: a plan. 1: not placed (also with `--room`), or `--strict` found a difference. 2: wrong input. 3: the plan failed
its own check, a bug in the tool.

The search is simple: a few orders, first free place, and what finds none goes first next time. It can
miss a layout that exists, or give a `grow` buffer less than it could get. It cannot give a wrong one,
as a separate function checks each result. If it says "does not fit" and you know a place, set `at`.
Each buffer goes to the first free place from below or from above, or into the smallest free stretch
that holds it, which leaves the large stretch to a `grow` buffer. The layout that gives most wins.

## Room for test data

An emulator session links the product's objects and test data of its own. `--room BYTES`, a multiple
of 64, keeps the product's plan and makes the `rest` buffer BYTES larger. The fixed buffer that
starts at its end, the stack, moves up by as much. Only a buffer that one of the two now covers gets
a new place. A covered `grow` buffer does not move: its start goes up to the first aligned address
behind what covers it, its end stays, and it must keep its `size`. The output starts with what
differs from the product's plan, and marks those as covered. A change to any other buffer is exit 3,
so a build cannot take it. With `--map`, large data that no buffer names counts into the budget of
`rest` and is no difference by itself. It works with `--write` and `--map`.

## Files

Addresses are strings such as `"0x3FC88000"`, sizes are bytes. Unknown keys are errors.

- `chip.json`: `ranges` (`name`, `start`, `end`, `use` out of `data` `dma` `code`, `note`) and `holes`
  (`name`, `start`, `end`, `note`). `end` is exclusive. Ranges that touch and have equal `use` count as
  one block. Code may lie in any range with `code`.
- `modes.json`: `flags` (name and meaning), `one-of`, `never`, `needs`.
- `buffers.json`: `buffers`, as below.

## Add a buffer

    {"name": "player-work", "owner": "playback.c", "size": 43744, "align": 16, "when": ["music"],
     "dma": false, "symbols": ["37-playback.c.o:.bss.work"], "why": "one sentence with file:line"}

- `when` lists the flags that make it alive; any one is enough. `["always"]` for a permanent buffer.
- `symbols` names it in the link map as `object:section`. The build's running number in the object
  name is ignored. `*` as the object matches by section alone and must find exactly one: use it for
  objects with a random name such as `ccJ40OiN.o`. Leave the list empty for a new buffer.
- A buffer with `symbols` is placed by the build. It must be data, aligned to 4 or more, and its
  sections `.bss`.
- Optional: `"use": "code"` for resident code, `"at": "0x..."` for a fixed address,
  `"grow": true` for a buffer that gets the largest block left in its modes (`size` is its least, one
  such buffer in a mode).
- Optional: `"rest": true`, on one buffer only, with empty `symbols`. It stands for all static data
  below 256 bytes that no other buffer names. Its `size` is a budget, which `--map` compares with the
  sum, including the linker's padding in front of each counted section.
- Optional: `"assert"`, a linker expression for a fixed buffer without `symbols`, in which `{at}`
  and `{end}` are its first address and the one after it. It says that another linker script stayed
  inside the entry. Four entries use it: `small-state` (`.data` and the small
  `.bss`), `stack` right behind it, and two places for the code that stays in internal RAM
  ([resident.list](../../targets/s3/boot/resident.list)): `resident-code`, the window, and
  `resident-sram0`, which only an instruction bus reaches. The link takes the length of both and the
  data's address from `small-state` through `ram_link.opts`, so change them here only. `--map`
  also holds the code sections in each place against its `size`. If small static data outgrows its
  budget the link stops; raise the `size` of `small-state` and move `at` of `stack` by the same
  amount. Large data that such a script puts inside the entry needs no name of its own.

An image with Espressif's closed radio driver has its own plan: `targets/s3/vendor/ram_plan.py`
writes these three files with the changes of `ram_plan.json` beside it, for `--data`.

A shared address is only safe if the code treats the buffer as lost once its flags are off.

Two buffers with `symbols` never share an address, whatever their modes: both are linker sections,
and `ld` and `image.py` refuse sections that overlap. For a large block that lies over others, such
as memory for a game, add a `grow` buffer with empty `symbols`. It gets `ram_<name>` and
`RAM_<NAME>_SIZE`, and no section, so it can lie over any buffer that is never alive with it. Take
the flags of its mode out of the `when` of the buffers it may use. `portal-net` does the same with a
fixed size and place: it lies over the player. An image without a plan gets that symbol from `ram.ld`
and `ram_portal.c`.

## Modes that cannot happen

A `never` pair lets two buffers share memory, so the code has to guarantee it. A change to the
functions named here has to keep the rule.

| Never together | What guarantees it |
|---|---|
| `portal`, `music` | `s3_portal_open` and `s3_portal_open_wifi` (`begin` in `targets/s3/net/portal.c`) call `s3_play_refuse(true)` and `s3_play_stop` before it uses its memory. `s3_portal_close` has zeroed it when it calls `s3_play_refuse(false)`. |
| `portal`, `game` | `s3_app_open` and `s3_app_opening` (`targets/s3/app_host.c`) refuse a large app while `s3_portal_on` is true, before the take. Both refuse while an app is open or waits. |
| `portal`, `install` | The card view and Settings, Update start a check or an update. While the Portal runs, that view shows only the Portal's page (`d->portal` in `targets/s3/desktop.c`), which has two keys, `Esc` and `G0`, and `s3_home_update` (`targets/s3/home.c`) answers with a dialog (`s3_home_wait`). `s3_home_left` closes the card as soon as another page shows, so the Portal's row is never beside a check. `s3_home_air` does not start the one over Wi-Fi while the card's view is open. |
| `portal`, `transfer` | The same, with `s3_home_usb` for the row in Settings, which asks `s3_home_wait` before `s3_transfer_open`. |
| `portal`, `drive` | `s3_home_key` (`targets/s3/home.c`) does not pass the shell's wish on while the Portal runs. Both refuse while `blocks_lent` is true, and `s3_home_air` tells the one over Wi-Fi not to start while `s3_drive_pending` is. |
| `transfer`, `music` | `dispatch_event` calls `s3_play_stop` when it opens the card view. `s3_home_usb` calls it before it opens a transfer from Settings. Only that and `card_key`, the key handler of the card view, call `s3_transfer_open`. While the view or the transfer is open, `dispatch_event` returns from their handlers, so no key reaches a player. |
| `drive`, `music` | `drive.c` calls `s3_play_stop` just before it lends the card. From then on `request` in `playback.c` refuses every list (`blocks_lent`). |
| `game`, `wifi` | `s3_arena_take` (`targets/s3/arena.c`) hands the arena out only after `s3_wifi_close(S3_WIFI_FOR_ARENA)` has returned true. `s3_arena_give` calls `s3_wifi_open` after it has zeroed it. |
| `game`, `ble` | `s3_arena_take` hands the arena out only after `s3_ble_close(S3_BLE_FOR_ARENA)` (`targets/s3/ble/system.c`) has returned true, and `s3_arena_give` calls `s3_ble_open`. Only a build with `S3_BLE_ON` has either, and no other code uses the buffer. |
| `game`, `music` | `s3_arena_take` calls `s3_play_refuse(true)` and `s3_play_stop`, and waits until `s3_play_open` is false. |
| `game`, `job-1` | `s3_arena_take` calls `svc_tasks_hold`, `svc_vpn_pause`, `svc_tasks_end` until no task lives and `svc_stack_drop`, and waits until the heap blocks, the connections, the leases and the TCP handles are free. |
| `game`, `job-2` | The same. |

With the Portal's app windows a paired browser could start an album through `play_nami`. It is refused
like any other list, so the first pair would still hold.

`game` means an app that asks for the large arena, `arena` in the plan. The arena lies over the memory
of the player, the service jobs, Wi-Fi and the app page, so it is taken with `s3_arena_take` before
the app opens and given back with `s3_arena_give` after it has closed. Both are called only by
`targets/s3/app_host.c`, in `s3_app_opening` and `s3_app_close`.

## Output

The report lists the modes, the tightest first (bytes alive, data bytes free, largest free block, one
mode that gives this), then the buffers by address.

## Build

`targets/s3/sources.sh` writes `ram_plan.h` into `build/s3/ram` for every build, as the flash driver
takes `RAM_DATA_RANGES` in all of them. The product's image from flash and the emulator's `session`,
`ota`, `transfer`, `hid` and `arena` also take the addresses: they link with `-T ram_plan.ld`, compare
their own map with `--strict` and clear `RAM_PLAN_BUFFERS` at their start (`targets/s3/ram_start.c`).
A session writes its plan with `--room` into a folder of its own. The rescue, the RAM images and the
test fixtures keep the layout of `ram.ld`, with a code window of 64 KiB and data at 0x3fca0000, and
so does a session without a plan that runs from flash, but with 8 KiB less for code. There `RAM_DATA_RANGES`, which is the
product's, reaches into the larger code window, so the flash driver would accept a buffer at the data
address of code; only test images are built like that.

Link with `-T ram_plan.ld` before `-T ram.ld`, so that the plan takes its input sections first.

- Each buffer with `symbols` is an output section `.ram.<name>`, `NOLOAD`, at its address. In the
  input patterns the build's running number is one to three digits, and a directory must stand in
  front of the object name. A size assert stops the link if a buffer changed, is gone, was aligned
  higher than `align` or was matched twice.
- A buffer without `symbols` gets the absolute symbol `ram_<name>`, the data-bus address, and
  `ram_<name>_end`, the first address after it. A code buffer also gets `iram_<name>` on the
  instruction bus, and only that one if its range has no data bus.
- An object compiled with the product's `ram_plan.h` can be linked with a plan that `--room` made. A
  size that `--room` may change, that of a `grow` buffer, is therefore taken from the linker:
  `ram_<name>_end` minus `ram_<name>`.
- `ram_plan.h` has `RAM_<NAME>_SIZE` for a static assert, `RAM_PLAN_BUFFERS(X)` with address and size
  of what to clear, and `RAM_DATA_RANGES(X)` with start and end of the data RAM without the holes and
  the buffers with use `code`. Nothing clears a placed buffer unless the program does.
- A row of `RAM_PLAN_BUFFERS` is one or more buffers with `symbols`, in whole words. Neighbours with
  fewer than 16 bytes between them share a row, which keeps the table short. A row does not go on
  into a hole or into a buffer without `symbols`, except one that lies over buffers with `symbols`.

`--write` leaves a file that would not change as it is, and replaces another by a rename, so that a
compile running next to it never reads half of one.

`ram_link.opts` has the two numbers that `memory.ld` needs before it reads a script, as options of
the compiler.

All three files are build output. A shared address needs nothing more from the linker, as sections never
share: what lies over a section, such as the arena, is only a symbol.
