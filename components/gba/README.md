# Game Boy Advance

A compact C port based on the SolOS ARM7TDMI interpreter, display and high-level
BIOS. The [public API](include/gba/gba.h) takes a caller-owned block, a ROM reader
and an optional backing store. The [SumiOS app](../../apps/gba) supplies both from
microSD. There is no global mutable state.

- Keep 32 KiB IWRAM and 96 KiB VRAM in the block. The rest holds processor and
  peripheral state, palettes, OAM and a shared pool of pages of 512 bytes, a
  sector of the card. A game touches 170 to 250 of them in a frame.
- A repeating 32-bit pattern stands in for a uniform page. Unchanged cartridge
  data is discarded. Once a page has survived 28 cache misses without a
  second use, the cache prefers to evict it over a reused page of similar
  age. This protects working memory during sequential reads. After more
  than 48 reads in a frame without writes the cache looks for a clean page
  seen only once. It keeps the first clean candidate as a fallback. If the
  previous frame also ended with more than 48 reads and no writes, the search
  starts after just two reads. This limits repeated reads when a ROM traversal
  spans several frames.
- With a backing file and room for more than 112 pages, [pages.c](src/pages.c)
  reserves 3 KiB for compressed copies of evicted EWRAM and save pages.
  It keeps the shortest records in RAM. The last 260 bytes can hold a
  pending record until a second compressed page fits beside it in one
  512-byte temporary sector. A failed write leaves the pending page in RAM.
  A checksum per half and bounds on every match protect reads from damaged
  records. Replacing one page leaves the sector with the other owner.
  The temporary file can grow to 384 KiB. Each eviction writes at most
  one sector. A resident copy whose backing is removed becomes dirty
  again. Saves read the backing without releasing either half or displacing
  another page. The 5000-transfer guard counts actual page transfers.
- Save in 32 KiB SRAM, Flash of 64 or 128 KiB or a serial EEPROM of 512 bytes or
  8 KiB. The header does not name the chip: the caller tells `gba_chip`. The app
  looks for the version text of Nintendo's save library in the file.
- Interpret ARM and Thumb code from the cartridge or RAM. Straight code runs
  through a pointer into its page, with the flags unpacked, until the clock
  reaches the next event: a line, an interrupt of a timer, a DMA. Timers are
  worked out when a program reads them. [The decoder](src/cpu.c) uses a
  table of labels (GNU C). It checks the event deadline and code window
  before fetching the next instruction. A Thumb left shift can defer its
  flag updates if a following right shift or register addition replaces
  them. ARM can handle a one-bit shift and carry branch together, or a
  byte load and pre-incrementing store through the usual bus helpers.
  In the S3 build the assembler can receive a direct register jump at
  the end of a handler. The build tool folds a jump to a local label only
  if its first instruction is that register jump. Other branches can still
  use the original label.
  Thumb moves, comparisons and indirect jumps through high registers have
  separate handlers. A forward branch within its fetch window bypasses
  the checks for loops. The two halves of a long call can still be interrupted.
  A timer switched to the undivided clock includes any ticks left over
  from its old divisor. Only active timers can set the next deadline.
- On the ESP32-S3 a [block compiler](src/jit.c) translates frequently
  reached runs of 5–24 ARM or Thumb instructions into Xtensa LX7 code.
  It keeps low guest registers in native registers and omits flag updates
  overwritten before the end of the run. The code has no guest-controlled
  branches. The interpreter retains control of jumps, I/O and exceptions.
  Before entry, the core checks the original instruction bytes, resolves up
  to six memory transfers to checked pointers and verifies the cycle budget.
  A stale block, a page miss or a pending event falls back to the interpreter.
  The interpreter skips the compiler for a rejected site unless it still
  holds a compiled block with a colliding key.
- The compiler uses a fixed 6 KiB arena at the end of the caller's block
  when enough internal SRAM is available. The S3 app can also copy the CPU,
  bus access and machine routines and their literal pool to internal SRAM.
  Page replacement, the mixer and the [timer polling path](src/timer.c)
  stay in flash to leave more room for cartridge pages.
  The package builder checks relocations against a second link of the same
  bytes before allowing this. Both optimizations trade cartridge cache
  space for faster execution. Smaller allocations can run without either.
- The ARM and Thumb handlers share the memory access code to keep more
  instructions in the LX7's 16 KiB instruction cache. Reads return both
  the value and the remaining clocks. The common interrupt path saves and
  restores six registers directly when the stack fits on one IWRAM page.
  ARM register branches inside the same IWRAM window can keep the
  current mapping after paying the pipeline refill cost.
  [HBlank dispatch](src/hblank.c) can batch a register save and priority
  checks when all instructions match and there is time before the next
  event. A direct halfword store to IF acknowledges HBlank and ends the
  slice. A matching MRS, BIC, ORR and MSR sequence in privileged IWRAM
  code uses the normal status and bank switch at the same clock.
- [Copy loops](src/copy.c) in ARM and Thumb code can run several iterations
  at once. The handlers stay in flash, leaving more SRAM for page data.
  Byte copies and strided ARM halfword stores preserve forward overlap.
  The halfword path accounts for the conditional adjustment of each value.
  A copy within a uniform page needs no slot if its distance preserves
  the repeating word. The interpreter handles page boundaries, events, watched
  rounds and the last iteration.
- Sixteen pages each for reads and writes are linked: an access there is a compare
  and a pointer. DMA, CpuSet and LDM move whole runs within a page.
  BIOS LZ77 matches between two VRAM pages reuse a source lookup when
  neither range crosses a page boundary. Copies still proceed forward
  for overlapping ranges, with one read charged per byte.
- A loop that waits for an interrupt may call functions and use the stack. One round
  of it is watched. When registers, flags and memory come back as they were and it
  read nothing that goes on by itself, the processor sleeps until something happens
  and then makes up for the time in whole rounds, to the clock.
  If the same branch returns with the same fetch timing and changed registers
  or flags after 64 clocks, the interpreter stops watching and samples again
  later. A keypad read shortens the delay before the next observation.
  Other branches in nested loops retain the longer observation window.
- Many games mix their sound themselves, in a few loops of ARM code in IWRAM that take
  a quarter to three quarters of the processor's time. [mix.c](src/mix.c) does fourteen
  of these loops in C, whole rounds at a time, with the same registers, flags, memory
  and clocks. A loop is known by its length and a 64-bit hash that is taken at every
  entry, so a game may replace its code at any time. The interpreter has the rounds at
  an event, at the end of a page and at the end of a sample. Three
  loops accumulate packed samples in IWRAM. These stop before a page
  change, a write to the loop itself or a watched round.
- The display composes modes 0–5, objects, windows and colour effects one row
  at a time, from the back to the front and eight dots of a tile at once. Only a row
  with blending keeps the layer of a dot and the dot below it. A solid
  four-bit tile row needs one palette lookup for all eight pixels.
  A run of transparent tiles can skip two entries at once within the same
  map row. The key ignores palette changes and horizontal flips, but keeps
  the vertical flip. Each object priority covers only the columns between
  its first and last visible object, still clipped by the windows.
  Unrotated affine layers look up each tile once per span at unit scale.
  Horizontal scaling in mode 4 uses a single source row and keeps index
  zero transparent, including when a window clips the bitmap.
  On S3, vector instructions fill the compositing buffers and clear bit
  15 on eight pixels at once. The buffers are local and 16-byte aligned.
  When the caller supplies `gba_rows_t`, the core can draw up to ten rows
  together. Each row keeps its own display registers and affine origins.
  A write to the palette, video RAM or object memory first draws the
  pending rows. The last visible line drains the queue. A skipped
  frame still advances CPU, DMA, timers and IRQs.

Bus timing and BIOS services are approximate. With the prefetch bit of WAITCNT
set, straight-line code in the cartridge runs without waits. There is no audio
emulation, no cartridge clock and no motion sensor.

Run `make build/host/app_gba && build/host/app_gba`. Tests exercise the minimum
block, interrupted instruction pairs, IRQ stacks and registers, timer events,
wait loops, copies across pages, 6000 rows of made-up scenes, writes between
rows, a working set larger than RAM, card access, the save chips and a scripted
flight. The loops in C run against the interpreter with a mixer made up for
the test. The host tests also decode the generated Xtensa instructions and
compare register and flag results against the interpreter for 2048 randomized
blocks. Separate checks cover modified code, event deadlines, memory accesses
and returning to the launcher from the game list after saving.
[Sun Run](../../games/sunrun.py) has cumulative frame hashes from the Rust core.
The app and simulator use the checked-in cartridge. Only rebuilding the game
needs Clang's ARM assembler.
