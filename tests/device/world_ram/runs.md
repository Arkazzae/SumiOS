# Device runs

Cardputer ADV (ESP32-S3FN8), RAM only through the ROM download path,
installed system 0.1.0-alpha.6 with 11 apps. "Restore" means that after the
run the chip was reset and the installed system booted from system_a with
version 0.1.0-alpha.6 and 11 apps listed.

| Time | Variant | Result | Restore |
|---|---|---|---|
| 2026-12-21 14:44 | gate | 8.1 passes; hangs after `#w1-armed` | verified |
| 14:45 | gate (with trail) | hangs; trail: stage 4, no gate reached C | verified |
| 14:46 | nowcl | hangs: VECBASE override on, so the hand-routed vectors of the QEMU mode do not apply on the chip (test artefact) | verified |
| 14:46 | nopms | completes: world switches and gate work with open permissions, 400 cycles per call | verified |
| 14:47 | PMS_MASK 0 / 1 | complete; with IRAM limits, World1 reads ROM as 0 and the IRAM monitor fires | verified |
| 14:47 | PMS_MASK 2 / 4 | hang; trail: gate C runs with every saved word 0, so the data bus stayed in World1 | verified |
| 14:48 | message in SRAM plus a load after it | hangs, same as above | verified |
| 14:48 | message in RTC slow memory plus a load after it | completes with isolation (as `gate` below) | verified |
| 14:49 | message in RTC slow memory, no load | hangs | verified |
| 14:49 | gate (message in RTC slow memory, load after) | 8.1–8.4 pass, see README | verified |
| 14:49 | vector | 8.5: completes as gate | verified |
| 14:55 | gate, attack steps added | 8.6, 8.7 and 8.12 pass; hangs at the first instruction-count case (ICOUNTLEVEL 15) | verified |
| 14:56 | gate, sweep and break control | the World1 break control did not fire: it sat after the ping, whose gate had cleared it | verified |
| 14:57 | gate | break control fires through World1's debug vector; the count case still hangs | verified |
| 14:57 | gate, ICOUNTLEVEL 6 | hangs: the gate's rsil lowered the level from 6 before the count was cleared, so the break fired again and again | verified |
| 14:57 | gate, count cleared before the rsil | all steps pass, `@world-done` | verified |
| 14:58 | vector, same image set | all steps pass, `@world-done` | verified |
| 15:04 | gate, steps 8.7 control, 8.8, 8.11, 8.9 | 8.7 control: loop-back reaches `w0_hijack` (kind 12). 8.8: ASSIST_DEBUG, MMU table, cache registers, SENSITIVE and WCL denied in both passes; ERI readable and writable (performance monitor). 8.11: ROM fetch denied; with ROM opened, ROM memcpy runs with World1's rights. 8.9: World0 reads 0 through the cache, so no result | verified |
| 15:05 | gate, flash diagnostics | SPI1 reads the system slot (`e9` magic); cache still reads 0 | verified |
| 15:05 | gate, data bus enabled for core 0 | cache still reads 0 | verified |
| 15:06 | gate, data cache mode set | cache still reads 0 | verified |
| 15:06 | gate, data-bus flash range set | cache still reads 0 (the range was 0 in download mode) | verified |
| 15:07 | gate, cache owner, MMU and default mode initialised as in a normal boot | 8.9 runs: the ACE denies World1's cache misses (`feebdaed`), but World1 reads lines World0 had already cached, from the system slot and from another app's page. **Hole: cache hits are not checked per world.** Device runs stopped here | verified |
| 15:13 | noeri (gate without the ERI reset) | gate 542 cycles per call; World1's PGM write survives the gate | verified |
| 15:13 | gate (with the ERI reset) | gate 557 cycles (+15); PGM back to 0 after the gate. ASSIST_DEBUG control: World0's 0x3fca5678 reads 0 in World1, World1's write ignored. 8.9 with the ACE set before any fill: cached lines of another app and of the private stand-in read `feebdaed` in World1; launch unmap and invalidate 7027 cycles; gate peek with cleanup 2084 cycles, line gone; without cleanup still denied | verified |
| 15:13 | gate, fill-time check and ASSIST_DEBUG in both passes | a line filled while the ACE allowed World1 stays readable to World1 after the ACE closes; after one invalidation and a refill it is denied. So the 15:07 "hole" came from changing the ACE with lines cached: the cache keeps the permission it had at fill time. ASSIST_DEBUG closed with the peripheral fields alone | verified |
