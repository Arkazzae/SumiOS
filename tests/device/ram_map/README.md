# RAM range probe

Are four ranges of internal RAM that the native port does not use ordinary
RAM, untouched while the flash caches work? Everything runs from RAM through
the ROM download path. Flash is mapped read-only through the cache, nothing
is written or erased, this code sets no permission or lock bit, and a reset
puts the chip back as it was.

    sh tests/device/ram_map/build.sh      # the image and its layout check
    python3 tests/device/ram_map/run.py   # the same, plus the image check
    python3 tests/device/ram_map/run.py PORT --expect-version V --expect-apps N
    python3 tests/device/ram_map/results.py build/ram_map/last.log
    make build/host/test_s3_ram_map build/host/test_s3_ram_map_results

With a port the runner loads the image, prints the lines, keeps them in
`build/ram_map/last.log`, decides each range again on the host, then resets
the chip and checks the installed system. It needs an installed image in the
first system slot (flash 0x20000).

## Ranges

| Name | Addresses, end exclusive | Free when | Access |
|---|---|---|---|
| `sram0` | 0x40374000–0x40378000 | instruction cache 16 KB | instruction bus, 32-bit |
| `low` | 0x3FC88000–0x3FC90000 (also 0x40378000–0x40380000) | always | both buses |
| `rom-stack` | 0x3FCE7000–0x3FCE9700 and 0x3FCE9710–0x3FCEEE34 | after the ROM has started the system | data bus |
| `high` | 0x3FCF0000–0x3FCF8000 | data cache 32 KB | data bus |

The four ABI words at 0x3FCE9700 are left out: the probe never reads or
writes them, so it says nothing about them. It writes nothing from 0x3FCEEE34
up, which is the ROM's.

The end 0x3FCEEE34 is the ROM's own boundary (`dram0_rtos_reserved_start` in
its layout table, the value ESP-IDF's heap uses), and 0x3FCED710–0x3FCEEE34
holds the ROM's UART receive buffer, SPI download state and its exception and
interrupt tables with the level 4 and 5 stacks, which ESP-IDF's
`bootloader.ld` calls not easily reclaimable. So once the probe has filled the
range, an exception through the ROM's vectors ends in an undefined place
instead of the ROM's own dump: a hang is a possible symptom of any exception,
not only of the caches.

The probe's code is at 0x40380000 and its data and stack at 0x3FCA0000, so
none of it lies in a range. `layout.py` checks that in the ELF file and the
probe checks it again before it starts. `start.S` leaves the ROM's register
frames live, and a window overflow would spill them to the ROM's stack, so
`entry.S` first marks every older frame dead.

## Result

On 2026-12-22 all four ranges passed on a Cardputer ADV: no word changed in any
round with a 16 KB instruction and a 32 KB data cache, and each larger cache damaged
only the range it takes. The CPU ran at 40 MHz, so the times of that run say nothing
about the speed of a normal start.

## What download mode does not tell

The first lines report the reset reason, clocks, watchdogs, SPI0 and cache
registers **as the ROM's download mode left them**. A normal boot from flash
goes through another path and can leave other values. The clocks, and with
them the miss times in cycles, are not the release's. Which cache banks are
connected is not reported: that register is in the permission block, which
the probe does not name.

## Steps

1. Report the registers, then check where the probe itself lies.
2. Attach the flash, map the system slot eleven times at MMU entries 64–503,
   set the instruction cache to 16 KB and the data cache to 32 KB, both with
   32-byte lines, and read the modes back.
3. `#mem`: each range holds the address, its complement, then a mix of
   address and range tag; the whole range is written before it is read.
4. `#alias`: the low range written through one bus and read through the other.
5. `#stress`: all ranges filled, checked, then checked again after both caches
   worked, twice with opposite patterns.
6. `#time`: 256 cold and warm accesses to flash, data and instruction.
7. Controls. `switch`: both caches made larger and small again with no work.
   `data64`: the same with a 64 KB data cache at work, which must damage
   `high` and nothing else. `instr32`: with a 32 KB instruction cache at
   work, which must damage `sram0` and nothing else. Each fills the ranges in
   the normal sizes and checks them after the sizes are back.
8. `restored`: step 5 once more, then `#verdict`.

A range is `failed` if it lost a word anywhere it should not, if the cache
work was too little, if the data cache control damaged nothing (then the
method is not shown to see anything), or if its own control damaged nothing.
No hang is expected from the controls, which run after the other tests: they
hand the caches two banks that hold nothing of the probe's.

## The cache work

Data: 512 KB of flash is read line by line, again in a stride of 65 lines,
and then sixteen lines 16 KB apart in every set.

Instructions: no code of ours is in flash. The probe looks in the installed
system for aligned words holding exactly `entry a1, 32; retw.n`
(36 41 00 1d f0), checks the five bytes again before every call and calls
them through the instruction bus. The cache looks lines up by virtual address,
so each of the eleven mappings makes new lines. A system has only some tens
of such functions, which may not reach every set, so the probe also always
runs the ROM's manual preload (`Cache_Start_ICache_Preload`, 16 KB at a
time, 512 KB twice), which fills lines without running them. `#funcs` says how
many functions and sets there were, and `#work` the calls, preloads and the
cache's own miss counters.

## Registers

Read only: reset reason 0x60008038, RTC clock 0x60008074, RTC watchdog
0x60008098, core 1 control 0x600C0000, CPU clock 0x600C0010 and 0x600C0060,
cache clocks 0x600C0048, SPI0 0x60003008, 0x60003014–0x60003020 and
0x600030EC, cache state 0x600C4130, MMU owner 0x600C4148, cache control
0x600C4000 and 0x600C4060.

Written:

| Register | Why |
|---|---|
| 0x600080AC, B0, B4, B8 | feed the RTC and super watchdogs (`usb.h`) |
| 0x60038000, 04 | USB Serial/JTAG output |
| 0x600C4004, 4064 bit 0 | open core 0's data and instruction bus to the cache |
| 0x600C40B4–40C0 | address windows of the access and miss counters |
| 0x600C40C4 | clear the counters (read at 0x600C40C8–40D8) |
| 0x600C5000 + 4n | MMU entries 64–503 |

Sources: `soc/esp32s3/register/soc/{extmem,rtc_cntl,system,spi_mem}_reg.h`
and `reg_base.h` of ESP-IDF v5.5.

## ROM routines

Addresses from `components/esp_rom/esp32s3/ld/esp32s3.rom.ld`, declarations
from `components/esp_rom/esp32s3/include/esp32s3/rom/cache.h` of ESP-IDF
v5.5. The effects named here were read in the disassembly of Espressif's
`esp32s3_rev0_rom.elf` (esp-rom-elfs 20260528).

| Address | Routine | Note |
|---|---|---|
| 0x40000AEC | `spi_flash_attach(0, 0)` | pins and slow read mode; sends the flash "release from power-down" command; no write, erase or status register change with a second argument of 0 |
| 0x4000186C, 1884 | `Cache_Disable_ICache`, `DCache` | wait for the cache to be idle |
| 0x40001890 | `Cache_Enable_DCache(0)` | no autoload |
| 0x40001974 | `Cache_Owner_Init` | 0x600C4148 |
| 0x40001998 | `Cache_MMU_Init` | every MMU entry invalid |
| 0x40001A1C | `rom_config_instruction_cache_mode(size, 8, 32)` | connects the bank, sets the mode, invalidates, enables |
| 0x40001A28 | `rom_config_data_cache_mode(size, 8, 32)` | connects the bank, sets the mode, invalidates; does not enable |
| 0x400016D4, 16E0 | `Cache_Invalidate_ICache_All`, `DCache_All` | before timing |
| 0x4000174C, 1758, 1764 | instruction cache preload start, done, end | manual preload |

The two `rom_config_*` routines are declared only in ESP-IDF's
`esp_system/port/cpu_start.c`, which calls them in this order with the data
cache suspended; the probe disables both caches instead. To connect the banks
they write 0x600C1004 and 0x600C1014 in the permission (SENSITIVE) block.
They write no lock register, and a reset clears the connection.

## If it stops

A `#stage` line is printed before each step that could hang. The ROM waits
for the cache without a limit, and an exception can hang as described under
Ranges, so the log then just ends; the runner reports the last stage, resets
the chip and checks the installed system. `#abort` names a failed
precondition: `overlap`, `cache-mode` or `no-image`.
