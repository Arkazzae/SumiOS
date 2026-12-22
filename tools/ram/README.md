# RAM plan

`plan.py` gives every large static buffer one address. Two buffers share memory only if no allowed
mode has both alive. It needs Python 3 and nothing else.

    python3 tools/ram/plan.py                         report on the terminal
    python3 tools/ram/plan.py --write DIR             ram_plan.ld and ram_plan.h for the build
    python3 tools/ram/plan.py --map primary.map       compare with a link map
    python3 tools/ram/plan.py --without rom-stack     leave a range out, can be repeated
    python3 tools/ram/plan.py --data DIR              read the three JSON files from another folder

Exit 0: a plan. 1: it does not fit. 2: wrong input. 3: the plan failed its own check, a bug in the tool.

## Files

- `chip.json`: memory ranges and holes. Ranges that touch and have equal `use` count as one block.
- `modes.json`: flags, and which of them can be on together (`one-of`, `never`, `needs`).
- `buffers.json`: the buffers.

## Add a buffer

    {"name": "player", "owner": "playback.c", "size": 49008, "align": 16, "when": ["music"],
     "dma": false, "symbols": ["37-playback.c.o:.bss.p"], "why": "one sentence with file:line"}

- `when` lists the flags that make it alive; any one is enough. `["always"]` for a permanent buffer.
- `symbols` names it in the link map as `object:section`. The build's running number in the object
  name is ignored. `*` as the object matches by section alone and must find exactly one. Leave the
  list empty for a new buffer.
- Optional: `"use": "code"` for resident code, `"at": "0x..."` for a fixed address,
  `"grow": true` for a buffer that gets the largest block left in its modes (`size` is its least).

A shared address is only safe if the code treats the buffer as lost once its flags are off.

## Read the report

"Modes" has a line for each different result, the tightest first: bytes alive, data bytes free,
the largest free block, and one mode that gives this. "Buffers by address" shows who holds what;
`untested` marks a range that no device test has proved. A grow buffer is followed by a bound that
no arrangement can exceed, so "short of it by 0" means it cannot be larger.

With up to seven movable buffers every arrangement is tried, so "no arrangement exists" is a proof.
With more, "no arrangement was found" means that the search gave up, not that there is none.

## Output for the build

`ram_<name>` is the data-bus address. A code buffer also gets `iram_<name>`, the address of the same
memory on the instruction bus, and only that one if it lies in a range without a data bus.
`ram_plan.h` has `RAM_<NAME>_SIZE` for a static assert that a type fits. Both files are build output.
