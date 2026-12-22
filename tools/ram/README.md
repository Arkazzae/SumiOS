# RAM plan

`plan.py` gives every large static buffer one address. Two buffers share memory only if no allowed
mode has both alive. It needs Python 3 and nothing else.

    python3 tools/ram/plan.py                         report on the terminal
    python3 tools/ram/plan.py --write DIR             ram_plan.ld and ram_plan.h for the build
    python3 tools/ram/plan.py --map primary.map       compare with a link map
    python3 tools/ram/plan.py --map primary.map --strict
                                                      and exit 1 on any difference
    python3 tools/ram/plan.py --without rom-stack     leave a range out, can be repeated
    python3 tools/ram/plan.py --data DIR              read the three JSON files from another folder

Exit 0: a plan. 1: it does not fit, or `--strict` found a difference. 2: wrong input. 3: the plan failed
its own check, a bug in the tool.

## Files

JSON, read strictly: unknown and repeated keys are errors. Names are lower case letters, digits and `-`.
Addresses are strings such as `"0x3FC88000"`, sizes are bytes.

- `chip.json`: `ranges` (`name`, `start`, `end`, `use` out of `data` `dma` `code`, `tested`, `note`) and
  `holes` (`name`, `start`, `end`, `note`). `end` is exclusive. Ranges that touch and have equal `use`
  count as one block. Code may lie in any range with `code`.
- `modes.json`: `flags` (name and meaning), `one-of`, `never`, `needs`.
- `buffers.json`: `buffers`, as below.

## Add a buffer

    {"name": "player", "owner": "playback.c", "size": 49008, "align": 16, "when": ["music"],
     "dma": false, "symbols": ["37-playback.c.o:.bss.p"], "why": "one sentence with file:line"}

- `when` lists the flags that make it alive; any one is enough. `["always"]` for a permanent buffer.
- `symbols` names it in the link map as `object:section`. The build's running number in the object
  name is ignored. `*` as the object matches by section alone and must find exactly one: use it for
  objects with a random name such as `ccJ40OiN.o`. Leave the list empty for a new buffer.
- Optional: `"use": "code"` for resident code, `"at": "0x..."` for a fixed address,
  `"grow": true` for a buffer that gets the largest block left in its modes (`size` is its least).
- Optional: `"rest": true`, on one buffer only, with empty `symbols`. It stands for all static data
  below 256 bytes that no other buffer names. Its `size` is a budget, and `--map` reports a difference
  only when the sum is over it.

The sum of the rest buffer includes the padding that the linker puts in front of each counted section,
because that memory is spent too. Padding in front of a larger section is not counted: the planner
aligns those buffers itself. Fill behind the last section, such as the room for the stack, never counts.

A shared address is only safe if the code treats the buffer as lost once its flags are off.

## Modes that cannot happen

A `never` pair lets two buffers share memory, so the code has to guarantee it. A change to the
functions named here has to keep the rule.

| Never together | What guarantees it |
|---|---|
| `portal`, `music` | `dispatch_event` calls `s3_play_stop` when it opens the card view. Only `card_key`, the key handler of that view, calls `s3_portal_open`. While the view or the Portal is open, `dispatch_event` returns from their handlers, so no key reaches a player. |
| `transfer`, `music` | The same, with `s3_transfer_open` and the transfer handler `transfer_key`. |
| `game`, `wifi` | Nothing yet. No radio driver is linked and no buffer has the flag. |
| `game`, `ble` | The same. |
| `game`, `music` | Nothing yet, see below. |
| `game`, `job-1` | Nothing yet, see below. |
| `game`, `job-2` | Nothing yet, see below. |

The first pair holds only while the Portal has no app windows. With them a paired browser can start an
album through `play_nami` while the Portal is open. Remove the pair before that is linked.

`game` means an app that asks for the large arena. No such app exists, so no buffer has the flag today
and nothing is shared because of these pairs. Whoever adds the first one must enforce the rules when it
opens: stop the player and end or wait for the service jobs before the arena is used. A music player or
a job started by an earlier app otherwise lives on into the game.

## Read the report

"Modes" has a line for each different result, the tightest first: bytes alive, data bytes free,
the largest free block, and one mode that gives this. "Buffers by address" shows who holds what;
`untested` marks a range that no device test has proved. A grow buffer is followed by a bound that
no arrangement can exceed, so "short of it by 0" means it cannot be larger.

With up to seven movable buffers every arrangement is tried, so "no arrangement exists" is a proof.
With more, "no arrangement was found" means that the search gave up, not that there is none.

## Output for the build

`--strict` needs `--map` and fails if anything stands under "differs", "not in the map" or "no buffer
names". It then writes no files. The build uses it so that `buffers.json` cannot fall behind the code.

`ram_<name>` is the data-bus address. A code buffer also gets `iram_<name>`, the address of the same
memory on the instruction bus, and only that one if it lies in a range without a data bus.
`ram_plan.h` has `RAM_<NAME>_SIZE` for a static assert that a type fits. Both files are build output.
