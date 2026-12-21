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
