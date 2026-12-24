# ESP32-S3 Bluetooth LE controller hardware

This note maps the BLE controller hardware for a native link layer.
It uses ESP-IDF v6.1.1 C sources and headers, and disassembly of
`libbtdm_app.a` (`bt/controller/lib_esp32c3_family/esp32s3/`) and
`libbtbb.a` (`esp_phy/lib/esp32s3/`). Nothing here is measured. Its first use is the [passive receiver](#passive-receiver) in [core.c](../../ble/core.c).
Register offsets were compared with public RivieraWaves headers from
other chips (see [RivieraWaves](#rivierawaves-hypothesis)). Only facts
were taken from them: offsets, field positions, sizes. No header text.

External sources, read-only:

| Key | Source | IP generation |
| --- | --- | --- |
| [BK3633] | Beken BK3633 SDK, `platform/mcu/bk3633/beken/ip/ble/ll/import/reg/` (`reg_blecore.h`, `reg_em_ble_cs.h`, `reg_em_ble_rx_desc.h`), `ip/sch/import/reg_em_et.h` | RW BLE 5.x |
| [BK7231N] | OpenBK7231N, `platforms/bk7231n/bk7231n_os/beken378/driver/ble/ble_pub/plf/refip/src/build/ble_full/reg/fw/` (`reg_blecore.h`, `reg_ble_em_cs.h`, `reg_ble_em_rx_desc.h`, `reg_common_em_et.h`) | RW BLE 4.2 |
| [DA14580] | Dialog DA14580 SDK, `reg_blecore.h`. No official public copy; only register offsets are used here | RW BLE 4.x |
| [OER-315] | Public research on undocumented ESP32 radio internals, issue 315 | — |

[BK3633]: https://github.com/bekencorp/bk3633_mesh_sdk
[BK7231N]: https://github.com/openshwprojects/OpenBK7231N
[OER-315]: https://github.com/ermacv/open-esp-radio/issues/315

In BK3633 the core registers start at block offset `0x800`. Offsets
from that header are given here relative to the block start.

Evidence tags: `[header]` open ESP-IDF source, `[static]` disassembly,
`[external]` public document, `[hypothesis]` inference.
Object references are `object.o:function` from `libbtdm_app.a`, unless
`libbtbb` is named.

MMIO tables come from scanning every `l32r` literal in the objects for
`0x6000_0000..0x600F_FFFF`. Table-call targets come from resolving each
function's literal pool to its relocation symbol.

## Summary

| Finding | Evidence |
| --- | --- |
| The BLE link-layer core is at `0x60031000`, not at `DR_REG_BT_BASE`. `0x60011000` is the Espressif BT baseband/AGC block. | `[static]` table below |
| The controller is a RivieraWaves BLE 5.x stack (rwip, sch_arb/sch_prog, lld_/llc_/llm_, ke, co, EM, CS, ET). The core is a RivieraWaves core between the public 4.2 and 5.x header generations, with Espressif additions. No public header matches it exactly. | `[static]` names, access patterns; `[external]` comparison in [RivieraWaves](#rivierawaves-hypothesis) |
| The exchange memory (EM) is not a fixed RAM. An Espressif mapping unit at `0x60031204..` maps 1 KiB-aligned EM offsets onto internal SRAM words. | `[static]` `emi.o` |
| Most link-layer code runs from mask ROM (about 160 KB by the size of the library copies) and calls itself through function tables. The library patches 91 slots and adds about 77 KB of its own code. | `[static]` ROM scripts, `*_funcs.o`; sizes `[hypothesis]` |
| CRC, whitening and access-address matching are hardware. Software writes sync word and CRC init into the control structure. | `[static]` `lld_scan.o:r_lld_scan_start`; `[external]` CRC and whitening disable bits in RWBLECNTL ([BK3633], [BK7231N]) |
| On a port without IDF startup, the BT clock bits 11, 16, 17 of `SYSCON_WIFI_CLK_EN` are probably clear and must be set explicitly. | `[header]` startup code; need for it `[hypothesis]` until oracle stage N |

## Location

### Register blocks

| Base | Size seen | Name used here | What touches it | Evidence |
| --- | --- | --- | --- | --- |
| `0x60031000` | 225 words (`0x000..0x383`) backed up; accesses up to `+0x38C` | BLE core ("LC") | rwip, lld, sch_prog, emi, rwble | `[static]` `arch_main.o:btdm_ble_power_down_dma_copy` copies `0x60031000`, 225 words (buffer `lc_mem_addr`); `mmio_scan.py` |
| `0x60031204..0x600312A0` | up to 40 words + second bank | EM mapping registers | `emi.o:*` | `[static]` |
| `0x60011000` | 56 words backed up (`0x000..0x0DF`) | BT baseband (`DR_REG_BT_BASE`) | `intc.o` BB interrupt, `libbtbb` | `[header]` `soc/esp32s3/register/soc/reg_base.h`; `[static]` backup copy (`bb_mem_addr`) |
| `0x60011800` | 45 words backed up (`0x800..0x8B3`) | BT baseband AGC | `libbtbb:bt_bb_gain_set`, `bt_bb_target_set` | `[static]` backup copy (`bb_agc_mem_addr`) |
| `0x60042000` | 4 words seen (`+0x0..+0xC`) | BT low-power / sleep timer (hypothesis: "RW_BTLP") | `rwip_driver.o:r_rwip_sleep`, `r_rwip_wakeup`, `rwip_time_get_us`, `arch_main.o:btdm_sleep_clock_sync` | `[static]`; name `[hypothesis]` from `SYSTEM_RW_BTLP_RST` in `[header]` `syscon_reg.h` |
| `0x6001C000` | `+0x058..+0x1A4` seen | Shared baseband/AGC block (not in `reg_base.h`) | `libbtbb:bt_bb_detect_set`, `bt_bb_restart_set`, `coex_pti_v2` | `[static]` |
| `0x6000E0C4` | 1 word | Analog I2C master area (`I2C_MST_ANA_CONF0_REG` is `0x6000E040`) | `libbtbb:bt_set_chn`, `bt_get_channel_pwr_set` | `[header]` `soc/esp32s3/include/soc/regi2c_defs.h`; `[static]` |
| `0x600060FC` | 1 word | FE | `libbtbb:bt_bb_v2_init_cmplx` | `[static]` |
| `0x60033C18`, `0x60035084..0x60035100` | few words | Wi-Fi MAC: coexistence and PTI | `libbtbb:coex_pti_v2`, `force_coex_timer*` | `[static]`; MAC block `[header]` `wdev_reg.h` (`0x6003507C` RNG), `esp_coex` test app (`0x60035084` coex conf) |
| `0x60026010/14/18` | 3 words | SYSCON: modem clock enable and reset | bt.c, phy, `arch_main.o:ble_deepsleep_*` | `[header]` `syscon_reg.h` |
| `0x600C0028/2C` | 2 words | SYSTEM `BT_LPCK_DIV_INT`, `BT_LPCK_DIV_FRAC` (sleep clock) | `arch_main.o:btdm_lpclk_set_div`, `btdm_lpclk_select_src` | `[header]` `system_reg.h`; `[static]` |
| `0x60008090/94` | 2 words | RTC `DIG_PWC`, `DIG_ISO` (modem power domain) | `esp_phy/src/phy_init.c:esp_wifi_bt_power_domain_on` | `[header]` |

NRX (`0x6001CC00`), BB (`0x6001D000`) and FE2 (`0x60005000`) are not
referenced by `libbtdm_app.a` or `libbtbb.a` `[static]`. They may still
be set by `libphy` during PHY init (see the Wi-Fi notes).

### BLE core registers at `0x60031000`

Names are roles derived from access patterns. The last column gives
the register at the same offset in the public headers `[external]`:
"4.2" is [BK7231N], "5.x" is [BK3633]. A name without a generation
means both agree. "none" means neither header has a matching register
there. Field meanings from the headers still need confirmation on the S3.

| Offset | Role | How it is used | Evidence | Public header register `[external]` |
| --- | --- | --- | --- | --- |
| `+0x000` | Core control | Init writes `((x+1)>>1) \| 0x100600`; radio init ORs `0xF` | `[static]` `lld.o:r_lld_core_init`, `bt_rw_v9.o:r_rf_rw_v9_le_init` | RWBLECNTL. Init bits 3:0, 9, 10 fit 5.x (RXWINSZDEF, ADVERTFILT_EN, ANONYMOUS_ADV_FILT_EN); bit 20 is MD_DSB in 5.x, NESN_DSB in 4.2 |
| `+0x004` | Version | Core init asserts `0x09001B00` | `[static]` `lld.o:r_lld_core_init` | VERSION |
| `+0x00C` | Interrupt enable mask | Init writes `0x00040166` or `0x00640166`; timer code sets/clears bit 11; AES clears bit 7 | `[static]` `r_lld_core_init`, `rwip_driver.o:r_rwip_timer_hus_set`, `rwip_aes_encrypt_sync` | INTCNTL (4.2); INTCNTL0 (5.x) |
| `+0x010` | Interrupt status | Read at ISR entry | `[static]` `rwble.o:r_rwble_isr_hack` | INTSTAT (4.2); INTSTAT0 (5.x) |
| `+0x018` | Interrupt acknowledge, write 1 to clear | Every handled bit is written here | `[static]` `rwip_driver.o:r_rwip_isr` | INTACK (4.2). In 5.x INTACK0 is at `+0x014` and `+0x018` is INTCNTL1 |
| `+0x01C` | Half-slot clock (312.5 µs), bits 27:0; bit 31 = sample request | Set bit 31, poll until clear, then read | `[static]` `rwip_driver.o:r_rwip_time_get` | BASETIMECNT (4.2, sample bit 31). 5.x has SLOTCLK at `+0xF8` with the same fields |
| `+0x020` | Fine counter within half slot | Time = `0x270 - value` half-µs (624 = half slot − 1) | `[static]` `r_rwip_time_get` | FINETIMECNT (4.2). 5.x has it at `+0xFC` |
| `+0x024` | RX descriptor pointer | Written at init and on RX buffer update | `[static]` `lld.o:r_lld_update_rxbuf*` | Hypothesis: the 4.2 ET_CURRENTRXDESCPTR (`+0x2C`) moved down by the removed BDADDRL/BDADDRU at `+0x24/+0x28`. 5.x has CURRENTRXDESCPTR at `+0x28` |
| `+0x040`, `+0x044` | Wake-up correction | Written on wake-up | `[static]` `rwip_driver.o:r_rwip_wakeup` | FINECNTCORR, CLKNCNTCORR |
| `+0x048` | Scan continuation / coexistence status | Read by scan and PTI code | `[static]` `lld_scan.o:r_lld_scan_try_sched_hack`, `libbtbb:coex_pti_v2` | none |
| `+0x050` | Diagnostic port select | Written `0x83828180`, `0x87828180`, `0x80808080` before reading `+0x054` | `[static]` `rwble.o:r_rwble_isr_hack`, `arch_main.o:btdm_sleep_clock_sync` | DIAGCNTL |
| `+0x054` | Diagnostic port value | Read after `+0x050` | `[static]` same | DIAGSTAT |
| `+0x060` | Error type status | Read on status bit 8 and passed to `r_rwble_isr_hw_fixed`; its bits 21 and 22 select extra reads of `+0x2CC` (14-bit field) and `+0x2DC` | `[static]` `r_rwble_isr_hack` | ERRORTYPESTAT |
| `+0x070..+0x07C` | Radio control 0..3 | Init: `+0x70 = 0`, `+0x74 \|= 0x1020`, `+0x78 = 0x0CC00100` then bit 16 | `[static]` `r_rf_rw_v9_le_init` | RADIOCNTL0..3 |
| `+0x080..+0x08C` | Four radio power-up registers | Each gets 100 in bits 7:0 and 100 in bits 23:16 | `[static]` `r_rf_rw_v9_le_init` | RADIOPWRUPDN0..3 (TXPWRUP 7:0, RXPWRUP 23:16 in both) |
| `+0x090..+0x09C` | Four radio TX/RX timing registers | Low byte 13, the transmit path delay; later `+0x94 = 0x20202`, `+0x98 = +0x9C = 0x0F020202`. See [Radio timing](#radio-timing) | `[static]` `r_rf_rw_v9_le_init`, `lld.o:r_lld_reset_reg` | RADIOTXRXTIM0..3. The `0x0F` in bits 31:24 fits the 4.2 placement of SYNC_POSITION; 5.x moves it to RADIOPWRUPDN |
| `+0x0B0` | AES control, bit 0 = start, self-clearing | Polled until clear | `[static]` `rwip_driver.o:rwip_aes_encrypt_sync` | AESCNTL (5.x; 4.2 has it at `+0xE0`) |
| `+0x0B4..+0x0C0` | AES key, 4 little-endian words | Key byte 0 in bits 7:0 of `+0xB4` | `[static]` same | AESKEY31_0..AESKEY127_96 (5.x) |
| `+0x0C4` | AES data pointer (EM offset) | Written `0x128`; ciphertext read at EM `0x138` | `[static]` same | AESPTR (5.x) |
| `+0x0D0` | RF test control | Bit 12 cleared at init | `[static]` `r_lld_core_init`, `lld_test.o:r_lld_test_start` | RFTESTCNTL (5.x: INFINITETX 15, INFINITERX 31; 4.2 at `+0x100`) |
| `+0x0E0` | Prefetch timing | Bits 8:0 and 25:16, in half-µs; radio init writes 250 and 446 | `[static]` `r_lld_core_init`, `r_rf_rw_v9_le_init` | TIMGENCNTL (5.x: PREFETCH_TIME 8:0, PREFETCHABORT_TIME 25:16; 4.2 at `+0x110`) |
| `+0x0E4` | 10 ms timer target | — | `[static]` `rwip_driver.o:r_rwip_timer_10ms_set` | FINETIMTGT (5.x) |
| `+0x0E8` | Half-slot timer target | — | `[static]` `r_rwip_timer_hs_set` | CLKNTGT1 (5.x) |
| `+0x0EC`, `+0x0F0` | Half-µs timer: half-slot target and `624 - hus` | Then ack and enable bit 11 | `[static]` `r_rwip_timer_hus_set` | Partial: 5.x has HMICROSECTGT1 at `+0xEC` and CLKNTGT2/HMICROSECTGT2 at `+0xF0/+0xF4`, so the S3 pair is 4 bytes lower than timer 2 |
| `+0x0F8` | Phase between the core and the baseband, bits 10:8 and 6:4. Bit 0 starts a comparison, bit 12 = they match | `0x211` in reset `[measured]`. The library tries 16 and waits 1 µs for each. With the ROM's delay on the wrong scale, about 1/12 µs `[static]`, none matched, `0x331` stayed, and the first event never began `[measured]` | `[static]` `bt_rw_v9.o:r_cali_phase_match_p` | none (5.x SLOTCLK) |
| `+0x100` | Event program kick | Written last when an event is pushed: bits 3:0 = exchange-table index (asserted < 16), bit 31 = start | `[static]` `sch_prog.o:r_sch_prog_ble_push_hack` | ACTSCHCNTL (5.x: START_ACT bit 31, ENTRY_IDX 3:0). Exact |
| `+0x120` | Advertising timing | Init `0xFFFF02D9` | `[static]` `r_lld_core_init` | ADVTIM (5.x: TX_AUXPTR_THR 31:24, RX_AUXPTR_THR 23:16, ADVINT 13:0) |
| `+0x130`, `+0x134` | White list control and current pointer | Init `0x000C0C00` and `0xC00`: 12 entries at EM `0xC00` | `[static]` `r_lld_core_init` | WPALCNTL (5.x: count 23:16, base 13:0), WPALCURRENTPTR. The init value decodes to the 12 × 8 B list in segment `+0x20C` |
| `+0x138`, `+0x13C` | Second list with the same init values | Init `0x000C0C00` and `0xC00` | `[static]` `r_lld_core_init` | none. From here up the S3 registers sit `+0x10` above their 5.x offsets |
| `+0x148` | Search timeout | Init 16 | `[static]` `r_lld_core_init` | SEARCH_TIMEOUT (5.x `+0x138`, reset value 16) |
| `+0x170`, `+0x174` | Resolving list control and current pointer | Init `0xA0C60` and `0xC60`: 10 entries at EM `0xC60` | `[static]` `r_lld_core_init` | RALCNTL (5.x `+0x160`: count 23:16, base 13:0), RALCURRENTPTR |
| `+0x150`, `+0x15C`, `+0x160` | Wi-Fi coexistence interface | — | `[static]` `rwip.o:r_rwip_wlcoex_set` | COEXIFCNTL0, BLEMPRIO0, BLEMPRIO1 (5.x `+0x140/+0x14C/+0x150`, shift `+0x10`) |
| `+0x178`, `+0x17C` | RPA renew timing, bit 31 set, 22-bit value | — | `[static]` `lld.o:lld_rpa_renew_start` | RAL_LOCAL_RND, RAL_PEER_RND (5.x `+0x168/+0x16C`: INIT bit 31, value 21:0) |
| `+0x204..+0x2A0` | EM mapping registers | See [Exchange memory](#exchange-memory) | `[static]` `emi.o` | Espressif |
| `+0x2C4`, `+0x2C8` | EM mapping enable bitmaps (entries 0–31, 32+) | — | `[static]` `emi.o:r_emi_em_base_init` | Espressif |
| `+0x2D0`, `+0x2D4` | RX buffer handling | — | `[static]` `lld.o:r_lld_update_rxbuf` | Espressif? |
| `+0x2D8` | Error/AGC control, bit 31 and bits 1–4 set at init | — | `[static]` `r_lld_core_init`, `r_rwble_isr_hack` | Espressif? |
| `+0x2CC`, `+0x2DC` | Error detail, read in error path | — | `[static]` `r_rwble_isr_hack` | — |
| `+0x360`, `+0x364` | Software CCA, scan upper limit | — | `[static]` `rwble.o:r_ble_sw_cca_check_isr`, `lld_scan.o:r_lld_scan_start` | Espressif |
| `+0x38C` | Mirror write of acknowledged bits (`0x800`) when a flag is set | Beyond the backed-up range | `[static]` `r_rwip_timer_hus_set`, `r_rwip_isr` neighbours | Espressif? |

### Exchange memory

| Fact | Evidence |
| --- | --- |
| EM is addressed by 16-bit offsets. Code converts an offset to a CPU pointer with `r_emi_get_mem_addr_by_offset` (plf table slot `0xBC`). | `[static]` `emi.o`, `plf_funcs.o` |
| Mapping register `m` is at `0x60031204 + 4*m` for `m <= 47`, `0x60031220 + 4*m` above. Bits 31:18 = EM start offset / 4. Bits 17:0 = SRAM word address. CPU pointer = `0x3FC00000 \| ((reg << 2) & 0xFFFFC)` + (offset − start). | `[static]` `emi.o:r_emi_get_mem_addr_by_offset` |
| So every EM segment must lie in `0x3FC00000..0x3FCFFFFF`, which is internal SRAM in the data bus view. | `[hypothesis]` from the address math |
| A lookup table indexed by offset bits 15:10 selects the register. The code asserts index ≤ 50, so EM spans at most 51 KiB of offsets. | `[static]` same |
| `r_emi_em_base_init` allocates each segment from the heap (`r_osi_funcs_p` malloc), clears it, writes its mapping register and sets its enable bit in `+0x2C4`/`+0x2C8`. | `[static]` `emi.o:r_emi_em_base_init` |
| `bt.c` names a failure mode "EM BASE MISMATCH" when module reset is unbalanced. | `[header]` `bt/controller/esp32c3/bt.c` comment in `esp_bt_controller_init` |

Segments set up by `r_emi_em_base_init` `[static]`. Roles are from
other functions.

| Reg | EM offset | Size | Role | Evidence |
| --- | --- | --- | --- | --- |
| `+0x204` | `0x0000` | `0x148` | Exchange table, 16 entries × 16 B at `0x000..0x0FF`; frequency table, 40 B at `0x100`; AES plain text at `0x128`, cipher text at `0x138`. These fill `0x148` exactly. | `[static]` `sch_prog.o:r_sch_prog_ble_push_hack` (index < 16), `bt_rw_v9.o:r_rf_em_init` (copy to offset `0x100`), `rwip_aes_encrypt_sync` |
| `+0x208` | `0x0400` | `0x438` | 12 control structures × 90 B | `[static]` `lld_scan.o:lld_scan_sched_optimize`, `r_lld_scan_start`, `lld_con.o:r_lld_con_enc_key_load` (base `0x400`, stride 90) |
| `+0x20C` | `0x0C00` | `0x268` | White list, 12 × 8 B at `0xC00`; resolving list, 10 × 52 B at `0xC60` (fills the rest exactly) | `[static]` `r_lld_core_init` (clears the 12 × 8 B, programs `+0x130` and `+0x170`); entry sizes `[external]`: 4.2 RAL entry 52 B, 5.x WPAL entry 10 B with a 2 B SID that the S3 seems to lack |
| `+0x210` | `0x1000` | `0xC8` | RX descriptor ring, 10 × 20 B, word 0 = next descriptor offset | `[static]` `r_lld_core_init` loop |
| `+0x214` | `0x1400` | `0x4EC` | Transmit descriptors, 14 B each | `[static]` `r_lld_scan_start`, `r_lld_con_tx_prog` |
| `+0x218` | `0x1C00` | `0x21C` | Small transmit buffers for control PDUs, also at odd offsets | `[static]` `ble_util_buf.o` |
| `+0x21C` | `0x2000` | `0x2EE` | Advertising buffers | `[static]` `lld_adv.o` |
| `+0x220` | computed | computed | Buffers sized from configuration | `[static]` |
| `+0x248` | `0x7400` | `0x66` | Further buffer | `[static]` |
| `+0x24C..+0x26C` | `0x7800 + 0x400*i` | `0x110` each | Nine receive buffers, data from octet 5 | `[static]` `ble_util_buf.o:r_ble_util_buf_init` |
| `+0x2A0` | `0xCC00` | — | End marker, never enabled | `[static]` |

Fixed segments total about 4.7 KiB before the configurable buffers
`[static]`. A native controller can place EM in one static array
and program the same registers `[hypothesis]`.

### Control structure fields seen (stride 90 B, base EM `0x400`)

| CS offset | Written value | Meaning | Evidence |
| --- | --- | --- | --- |
| `+2` (half-word) | `r_lld_con_rx_enc` toggles bit 8, `r_lld_con_tx_enc` toggles bit 9 | RX and TX encryption enable. 4.2 has RXCRYPT_EN 8 and TXCRYPT_EN 9, but in LINK at `+4` | `[static]` `lld_con.o`; `[external]` [BK7231N] |
| `+12`, `+14` | `0xBED6`, `0x8E89` | Access address (sync word) low and high | `[static]` `lld_scan.o:r_lld_scan_start` |
| `+16`, `+18` | `0x5555`, `0x55` | CRC init low 16 bits and high 8 bits | `[static]` same |
| `+32` | event duration | Written by scan scheduling optimisation | `[static]` `lld_scan.o:lld_scan_sched_optimize` |
| `+44..+59` | 16-byte session key | Loaded for encryption | `[static]` `lld_con.o:r_lld_con_enc_key_load` |
| `+60..` | IV | Loaded with the key | `[static]` same |
| `+68..+78` | Zeroed when a key is loaded | Packet counters `[hypothesis]` | `[static]` same |
| `+70` | Zeroed by scan start | — | `[static]` `r_lld_scan_start` |

The S3 fields from the sync word on sit exactly 4 bytes above the 4.2
layout: sync word `+8` → `+12`, CRC init `+12` → `+16`, MAXEVTIME `+28`
→ `+32`, key `+40` → `+44`, IV `+56` → `+60` `[external]` [BK7231N].
The 5.x layout does not fit (sync word `+14`, key `+56`, IV `+72`, size
108 B) `[external]` [BK3633]. The 4.2 CS is 92 B; the S3 CS is 90 B.

S3 layout. The names come from the 4.2 and 5.x headers `[external]`, the
offsets are the 4.2 offset plus 4. The library's own accesses confirm the
rows marked with a star `[static]` `r_lld_scan_start`, `r_lld_con_start`,
`r_lld_con_enc_key_load`. The rest is `[hypothesis]`.

| S3 offset | Field | Bits in the public headers |
| --- | --- | --- |
| `+0` * | CNTL | FORMAT 4:0 (event type), DNABORT 8, RXBSY_EN 9, TXBSY_EN 10 |
| `+2` * | LINK-like | LINKLBL, RXCRYPT_EN 8, TXCRYPT_EN 9 (4.2 bit positions) |
| `+4` * | THRCNTL_RATECNTL | TXRATE 1:0, RXRATE 3:2, RXTHR 15:12 |
| `+6..+11` * | Local address | 5.x holds a 6-byte LEBDADDR before the sync word. Dropping the 4.2 FCNTOFFSET (2 B) and adding these 6 B gives the +4 shift exactly |
| `+12`, `+14` * | SYNCWL, SYNCWH | Access address |
| `+16`, `+18` * | CRCINIT0, CRCINIT1 | 24-bit CRC init |
| `+20` | FILTPOL_RALCNTL | RAL_EN 0, RAL_MODE 1, filter policy 15:8 |
| `+22` * | HOPCNTL | CH_IDX 5:0 (channel for scan and advertising), HOP_INT 12:8, FH_EN 15; 5.x adds HOP_MODE 14:13 for CSA#2 |
| `+24` | TXRXCNTL | TXPWR 7:0, NESN 12, SN 13, LASTEMPTY 14, RXBUFF_FULL 15 |
| `+26` * | RXWINCNTL | 13:0 in units of 2 µs in a scan (`20261222-071912-full`) `[measured]`. Bit 15 selects another form, not simply slots of 625 µs |
| `+28` * | TXDESCPTR | TX descriptor EM pointer |
| `+30` | WINOFFSET / MINEVTIME | — |
| `+32` * | MAXEVTIME | Slots of 625 µs |
| `+34..+38` * | CHMAP0..2 | Channel map for connections |
| `+40`, `+42` | RXMAXBUF, RXMAXTIME | — |
| `+44` * | SK | Session key. In a scan `+52` is a second transmit descriptor |
| `+60` * | IV | — |
| `+68..+78` | TXCCMPKTCNT0..2, RXCCMPKTCNT0..2 | Two counters of 39 bits |
| `+80` | EVTCNT | — |

### Exchange table and RX descriptors

The exchange-table entry (16 B) holds the CS pointer in half-words at
`+8` (`(0x400 + 90*i) / 2`) `[static]` `r_sch_prog_ble_push_hack`.
This matches the 5.x entry: 16 B, CSPTR at `+8` `[external]` [BK3633].
The 4.2 entry is 4 B and does not match `[external]` [BK7231N].

5.x entry fields, to confirm on the S3 `[external]` [BK3633]:
`+0` mode 2:0, status 5:3, ISO 6, priority 15:11; `+2..+5` raw
timestamp (half-slot); `+6` fine timestamp; `+8` CSPTR; `+10` PRIOBW;
`+12` PRIOLVL; `+14` PTI and channel.

RX descriptors are 20 B on the S3, 12 B in 4.2 and 28 B in 5.x
`[external]`. Both headers agree on the first four half-words:
`+0` RXCNTL (next pointer 14:0 or 13:0, RXDONE 15), `+2` RXSTAT (sync error bit 0,
length error bit 2, CRC error bit 3; other bits differ), `+4` RXPHADV (PDU type 3:0,
TxAdd 6, RxAdd 7, length 15:8), `+6` RXCHASS (RSSI 7:0, channel index
13:8). The data pointer is at `+18` on the S3, at `+8` in 4.2 and at
`+20` in 5.x. All S3 fields are in [Descriptors](#descriptors). The S3 RX ring uses word 0 as the next link, which fits
RXCNTL `[static]`.

## Power-on

Order used by ESP-IDF on the S3 (`esp_bt_controller_init`,
`esp_bt_controller_enable` in `bt/controller/esp32c3/bt.c`) `[header]`.
Steps 0 and 4 are where a native port differs.

| Step | Action | Registers | Evidence |
| --- | --- | --- | --- |
| 0 | IDF startup ORs `0x00FB9FCF` into `SYSCON_WIFI_CLK_EN`. This sets BT clock bits 11 (baseband) and 16, 17 (LC). The reset value `0xFFFCE030` has them clear. The S3 `SYSTEM_WIFI_CLK_BT_EN_M` is 0, so nothing else sets them. **A native port must set bits 11, 16, 17 itself.** | `0x60026014` | `[header]` `esp_system/port/soc/esp32s3/clk.c`, `syscon_reg.h` |
| 1 | `esp_phy_modem_init` (sleep bookkeeping only) | — | `[header]` |
| 2 | Modem power domain on: clear `RTC_CNTL_WIFI_FORCE_PD` (bit 17), wait 10 µs, enable common clocks (`0x78078F`), pulse `MODEM_RESET_FIELD_WHEN_PU` (bits 0, 1, 2, 3, 4, 9, 11, 13), clear `RTC_CNTL_WIFI_FORCE_ISO` (bit 28), disable common clocks | `0x60008090`, `0x60026014`, `0x60026018`, `0x60008094` | `[header]` `esp_phy/src/phy_init.c:esp_wifi_bt_power_domain_on`; `soc_caps.h` has `SOC_PM_SUPPORT_MODEM_PD`, not `SOC_PM_SUPPORT_BT_PD`, so the `RTC_CNTL_BT_FORCE_PD/ISO` code in bt.c is not built for the S3 |
| 3 | ROM data init (`btdm_controller_rom_data_init`) | ROM `.data/.bss` | `[header]`; not needed natively |
| 4 | `periph_module_enable(PERIPH_BT_MODULE)`: clock mask is 0 on the S3. `periph_module_reset`: pulse bits 3, 9, 10, 11, 12, 13 (BTBB, RW_BTMAC, RW_BTLP and their register resets) | `0x60026018` | `[header]` `esp_hal_clock/esp32s3/include/hal/clk_gate_ll.h` |
| 5 | Sleep clock: select source bit in `0x600C002C` (bits 25–28: 8M, XTAL, XTAL32K, RTC) and divider `0x600C0028[11:0]`. With main XTAL, divider = XTAL MHz (40), giving 1 µs per sleep-clock cycle. | `0x600C0028/2C` | `[header]` bt.c `btdm_low_power_mode_init`, `system_reg.h`; `[static]` `arch_main.o:btdm_lpclk_*` |
| 6 | Controller init: EM mapping (`r_emi_em_base_init`), core init (`r_lld_core_init`), radio-interface init (`r_rf_rw_v9_le_init`), interrupt allocation (`r_intc_init`) | `0x60031xxx` | `[static]` |
| 7 | `esp_phy_enable(PHY_MODEM_BT)`: common clocks, `phy_module_enable`, PHY calibration and init from `libphy`, PLL tracking | many | `[header]` `phy_init.c` |
| 8 | `coex_enable`, `btdm_controller_enable`, then `coex_pti_v2` (`libbtbb`) | Wi-Fi MAC coex regs | `[header]` bt.c; `[static]` |
| 9 | `btdm_rf_bb_init_phase2` must follow PHY enable; `bt_bb_v2_init_cmplx` runs from `arch_main.o` | `0x60011xxx`, `0x6001Cxxx`, `0x6000E0C4`, `0x600060FC` | `[header]` bt.c comment; `[static]` |

Sleep and power-down: before modem power-down the library DMA-copies the
three blocks above to RAM and waits for `0x60042000` bit 7
`[static]` `btdm_ble_power_down_dma_copy`. The first milestones should
keep the modem powered and never sleep `[hypothesis]`.

## Radio side

| Topic | Finding | Evidence |
| --- | --- | --- |
| PHY init | BLE needs the shared PHY initialised and calibrated by `libphy` (`esp_phy_enable`). There is no BLE-only PHY init. | `[header]` `phy_init.c`, bt.c |
| BT parts of ROM PHY | `rom_bt_index_to_bb`, `rom_bt_bb_to_index`, `rom_bt_tx_dig_gain`, `rom_bt_get_tx_gain`, `rom_bt_set_tx_gain`, `rom_bt_filter_reg`, `rom_bt_track_pll_cap`, `rom_bt_track_tx_power`, plus shared `rom_chan_to_freq`, `rom_write_chan_freq`, `rom_set_chan_reg` | `[static]` `rom_phy` group of `esp32s3.rom.ld` |
| BT parts of libphy | `bt_tx_gain_init`, `bt_tx_pwctrl_init`, `bt_txdc_cal`, `bt_txiq_cal`, `bt_chan_pwr_interp`, `bt_txpwr_freq`, `phy_bt_power_track`, `ant_btrx_cfg`, `ant_bttx_cfg`, `btbb_wifi_bb_cfg2` | `[static]` `nm libphy.a` |
| libbtbb (33 functions) | RX/TX path setup (`bt_bb_v2_rx_set`, `bt_bb_v2_tx_set`), gain and AGC targets, detection and restart thresholds, correlator (`bt_bb_corr_set`), DPO, filter select, channel power measurement, TX CCA, coexistence PTI | `[static]` `nm`, `mmio_scan.py` |
| Channel tuning | `bt_set_chn(ch)` sets bit 25 of `0x6000E0C4` then calls `set_chan_freq_sw_start` (libphy) | `[static]` `libbtbb:bt_set_chn` |
| Frequency table | 40 bytes at EM offset `0x100`: 0, 2, … 78 (MHz above 2402, by RF channel). Arithmetic, not calibration data. `r_rw_v9_init_em_radio_table` would write an 80-byte variant at EM offset 0, but it sits in modules-table slot `0x1BC`, no library code loads that slot, and the ROM has no direct caller, so it appears unused. | `[static]` `bt_rw_v9.o:r_rf_em_init` (called from `r_rw_rf_init` via modules slot `0x1E4`) |
| Channel index to RF channel | The table is linear in RF channel, so BLE channel index (37 → 2402, 38 → 2426, 39 → 2480) must be mapped to RF index somewhere. Software writes the index, so the core does it (answer 12). Both public headers have a HOP_REMAP_DSB bit in RWBLECNTL (bit 12 in 5.x, 16 in 4.2); the S3 init value leaves both clear. The name may refer to channel-map remapping in the hop algorithm rather than index-to-RF mapping, so this is not settled. | `[external]` [BK3633], [BK7231N]; reading `[hypothesis]` |
| 40 channels, 2 MHz spacing | Matches table above | `[static]` |
| Whitening | No software whitening or CRC routine exists in the library or ROM symbol lists. The public headers have WHIT_DSB and CRC_DSB in RWBLECNTL (bits 14 and 13 in 5.x, 18 and 17 in 4.2), clear by default. | `[static]` symbol search; `[external]` [BK3633], [BK7231N] |
| TX power | 16 levels, −24 to +20 dBm in 3 dB steps (`ESP_PWR_LVL_N24..P20`). Per-activity level is converted to a CS power index (`r_rf_txpwr_cs_get_hack`) via tables `cs_rf_pwr_tbl_chip` (12 B) and `cs_bt_pwr_tbl_idx2dbm_chip` (16 B) in `rf_txpwr.o`. Tables flagged, not copied. | `[header]` `esp_bt.h`; `[static]` `nm -S rf_txpwr.o` |
| TX power apply | Candidates by name only: `bt_bb_get_tx_pwr_table`, `bt_bb_tx_pwr_table_get`. `bt_get_channel_pwr_set` touches `0x60011004` and `0x6000E0C4`, role unknown. | `[hypothesis]` from names; addresses `[static]` |
| Coexistence | PTI priorities written into Wi-Fi MAC coex registers `0x60035084`, `0x60035098`, `0x6003509C`, timers at `0x600350A8/B0/0x60035100`; core-side coex interface at `+0x150/+0x15C/+0x160` and status at `+0x048` and `+0x530` (`0x60031530`, read by `coex_pti_v2` and `coex_pti_print`) | `[static]` `libbtbb:coex_pti_v2`, `rwip.o:r_rwip_wlcoex_set` |
| Shared with Wi-Fi | RF front end, PLL, analog I2C, AGC block at `0x6001C000`, PHY calibration, modem power domain and common clocks. BLE alone still needs these. With Wi-Fi active, coexistence arbitration is mandatory. | `[static]`, `[header]` |

## Hardware versus software

| Function | Side | Evidence |
| --- | --- | --- |
| T_IFS turnaround (150 µs) | Hardware `[hypothesis]`. Radio power-up (`+0x80..+0x8C`) and path delays (`+0x90..+0x9C`) are programmed once; no software path runs between RX end and TX start. | `[static]` `r_rf_rw_v9_le_init`; no per-packet ISR before response |
| CRC generation and check | Hardware. Software writes CRC init (`0x555555`) into the CS. | `[static]` `r_lld_scan_start`; `[external]` CRC_DSB bit in RWBLECNTL |
| Whitening | Hardware. No software routine. | `[static]` absence; `[external]` WHIT_DSB bit in RWBLECNTL |
| Access address match | Hardware correlator. Software writes `0x8E89BED6` into CS `+12/+14`; `libbtbb:bt_bb_corr_set` tunes the correlator. | `[static]` |
| Advertising event timing | Hardware executes each event from the ET entry and CS; software (`sch_arb`, `lld_adv`) programs the next event before its start time, bounded by the prefetch time at `+0xE0`. | `[static]` `sch_prog.o`, `r_lld_core_init` |
| Connection event scheduling | Same model: software arbitration (`sch_arb`, `sch_plan`) on the half-slot clock, hardware runs anchor timing and packet exchange inside an event. | `[static]` names; `[hypothesis]` for inside-event behaviour |
| AES-128 block | Hardware block at `+0xB0..+0xC4`, operand in EM. Used for key derivation and `ah()`. | `[static]` `rwip_aes_encrypt_sync` |
| AES-CCM per packet | Hardware `[hypothesis]`: software loads session key, IV and zeroes counters in the CS and toggles enable bits. The public CS has CCM packet counters and crypt enable bits, and RWBLECNTL has CRYPT_DSB `[external]`. No software CCM was found on the link-layer path. Callers of `aes_ccm.o` were not traced. | `[static]` `lld_con.o:r_lld_con_enc_key_load`, `r_lld_con_tx_enc` |
| Address resolution | Hardware likely `[hypothesis]`: a 10-entry resolving list in EM (`0xC60`, 52 B entries, the 4.2 RAL size) is programmed into RALCNTL-like `+0x170`, with RPA renew random values at `+0x178/+0x17C`. Software still keeps a copy (`lld_priv_rpa_res`, `lld_wl_rpa_res` use `memcmp`). | `[static]` `r_lld_core_init`, `lld_rpa_renew_start`; `[external]` [BK3633], [BK7231N]; Q6 |
| Whitelist filtering | Hardware likely `[hypothesis]`: a 12-entry list at EM `0xC00` is programmed into WPALCNTL-like `+0x130`. `lld_wl_search` maintains the list in software. | `[static]`; `[external]` [BK3633] |
| Duplicate filtering, reports | Software (`llm_scan`, `lld_scan_process_pkt_rx_*`) | `[static]` |

## Interrupts

Sources and CPU routing `[header]` `soc/esp32s3/include/soc/interrupts.h`,
bt.c `interrupt_alloc_wrapper` (level 3):

| Source | No. | Used | Evidence |
| --- | --- | --- | --- |
| `ETS_RWBLE_INTR_SOURCE` | 8 | Always: main core interrupt | `[static]` `intc.o:r_intc_init` (source 8) |
| `ETS_BT_BB_INTR_SOURCE` | 5 | When a config flag is set (CCA / BB recorrection) | `[static]` `r_intc_init` (source 5) |
| `ETS_RWBLE_NMI_SOURCE`, `ETS_BT_BB_NMI_SOURCE`, `ETS_RWBT_*` | 10, 6, 7, 9 | Not seen | `[static]` |

BT baseband interrupt: mask `0x60011084`, status `0x6001108C`, clear
`0x60011090` `[static]` `intc.o:r_bt_bb_*`.

Core status bits (`+0x010`, ack `+0x018`). The handler is verified by
resolving each literal pool to its table symbol.

| Bit | Handler | Meaning | Latency class |
| --- | --- | --- | --- |
| 0 | `r_rwip_wakeup_end` (modules table) | Wake-up complete | Tick |
| 1 | `r_sch_prog_tx_isr` (ip table) | Packet transmitted | ISR (connections) |
| 2 | `r_sch_prog_rx_isr` | Packet received | ISR soon: frees RX descriptors (ring of 10) |
| 3 | `r_rwip_wakeup_hack` | Sleep timer wake-up | ISR |
| 5 | `r_sch_prog_end_isr` | Event end | ISR: next event must be pushed before prefetch |
| 6 | `r_sch_prog_skip_isr` | Event skipped | ISR |
| 7 | `r_rwip_crypt_isr_handler` | AES done | Tick (can poll `+0xB0`) |
| 8 | Acks `0x100`, reads `+0x060`, calls `r_rwble_isr_hw_fixed` (ip-table slot `0x90C`, library only). That treats error types `0x20000` and `0x400001` as recoverable and returns 0; any other value sets an error state and returns −1, and the ISR then dumps diagnostics (`+0x50/+0x54`, `0x6001106C..0x60011080`) | Error interrupt | Tick (log), but the event is lost |
| 9 | `r_rwip_timer_10ms_handler` | 10 ms timer | Tick |
| 10 | `r_rwip_timer_hs_handler` | Half-slot timer target | ISR (scheduler arbitration) |
| 11 | `r_rwip_timer_hus_handler_hack` | Half-µs timer target | ISR |
| 12 | `r_rwip_sw_int_handler` | Software interrupt | Tick |
| 18 | `r_lld_update_rxbuf_isr` | RX buffer update (Espressif) | ISR |
| 19 | `r_ble_sw_cca_check_isr` (ip table `+0x118`) | Software CCA (Espressif) | Optional |
| 22 | flag-gated Espressif path at ISR entry: reads and rewrites `+0x2D8` | Unknown | Unknown |
| 21 | enabled with bit 22 when the flag is set; no handler identified | Unknown | Unknown |

Init enables bits 1, 2, 5, 6, 8, 18 (`0x40166`), plus 21, 22 when a flag
is set `[static]` `r_lld_core_init`.

The ROM `r_rwble_isr` has the same error flow without the
`r_rwble_isr_hw_fixed` call `[static]`. In the error path, ERRORTYPESTAT
bit 21 adds a read of `+0x2CC` (14 bits) and a dump of the EM mapping
registers (`r_emi_em_base_reg_show`, `r_emi_base_reg_lut_show`), so it
probably reports an EM access outside a mapped segment. Bit 22 adds a
read of `+0x2DC` `[static]` `r_rwble_isr_hack`. Public names for these
ERRORTYPESTAT bits: 5.x bit 17 RAL_UNDERRUN, bit 21 FIFOINTOVF, bit 22
DFCNTL_EMACC_ERROR; 4.2 bit 0 TXCRYPT_ERROR, bit 17 CONCEVTIRQ_ERROR
`[external]` [BK3633], [BK7231N]. The S3 meanings are not confirmed.

The status bit order matches neither public header `[external]`. 4.2
uses one INTSTAT with CSCNT 0, RX 1, SLP 2, EVENT 3, CRYPT 4, ERROR 5,
GROSSTGTIM 6, FINETGTIM 7, EVENTAPFA 8, SW 9. 5.x splits status into
INTSTAT0 (error), INTSTAT1 (CLKN, SLP, CRYPT, SW, FINETGT, two timestamp
targets) and ACTFIFOSTAT (START, END, SKIP, TX, RX). The S3 has the 4.2
register positions and the 5.x event set (TX, RX, end, skip, two timer
targets) in one register, in its own order.

Scheduler fit `[header]` `targets/s3/scheduler.c`, `targets/s3/README.md`:
the native scheduler is cooperative with millisecond resolution, input
polling every 4 ms and unbounded callbacks (flash, SD, drawing). Its only
interrupt use is CCOMPARE1 at level 3 for idle wake-up. There is no 1 ms
tick. Consequences `[hypothesis]`:

- Passive scan can run as one long RX event. Each received PDU uses one
  of 10 RX descriptors. A short advertising PDU lasts about 0.1 ms, so a
  busy channel can fill the ring in roughly 1–4 ms. Polling every 1 ms
  might keep up; a long flash erase or SD transfer will not.
- A real level-3 handler for source 8 that drains RX descriptors and
  re-arms the scan event is a prerequisite for milestone 1.
- Connections need the event-end and timer interrupts within the
  prefetch window (`+0xE0`: 250 half-µs = 125 µs) of the next anchor.
  This must be interrupt-driven.

## Link layer in ROM

| Measure | Value | Evidence |
| --- | --- | --- |
| BT symbols in ROM scripts | 880 in `bt_funcs.ld`, 123 in `ble_*.ld`, 141 in the `bluetooth` group; 1108 unique | `[static]` `esp_rom/esp32s3/ld/` |
| By prefix (bt_funcs) | lld_ 290, llc_ 117, hci_ 63, ke_ 51, llm_ 42, sch_ 41, bt_ 34, rwip_ 26, ll_ 23, ble_ 21, h4tl_ 20, co_ 20, aes_ 14, emi_ 7 | `[static]` |
| Library copies | `libbtdm_app.a` defines 920 of those names too. When `CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY` is off, `esp_rom/CMakeLists.txt` adds `bt_funcs.ld` and the ROM addresses win. `libbtdm_app_flash.a` is the all-flash variant. | `[header]` `esp_rom/CMakeLists.txt` |
| `ble_*.ld` | Map disabled features to `0x40000000` stubs (feature strip), not extra code | `[static]` `esp32s3.rom.ble_scan.ld` |
| Function tables | ROM code calls through `r_ip_funcs_p` (633 slots), `r_modules_funcs_p` (244), `r_plf_funcs_p` (70), `r_cca_funcs` (39), `r_osi_funcs_p`, `r_hli_funcs_p`. Of 915 relocated slots, 758 name ROM functions. | `[static]` `ip_funcs.o`, `modules_funcs.o`, `plf_funcs.o` |
| Patching | `ble_*_funcs_reset` (`arch_main.o`) replace 91 slots with `_hack`/`_eco` versions: base 24, con 19, 42_adv 12, scan 12, ext_adv 9, enc 7, ext_scan 3, dtm 2, cca 2, init 1 | `[static]` |
| Size estimate | Library copies of ROM-named functions: about 160 KB of code (lld about 76 KB). Library-only code: about 77 KB. | `[hypothesis]` from `nm -S` of `libbtdm_app.a` |

Verdict: the whole link layer (lld_, llc_, llm_, sch_, rwip_, ke_, hci_) lives
in ROM or in the library. The rules exclude both, so the controller must
be written from scratch. Only the hardware behaviour can be reused.

## RivieraWaves hypothesis

| Evidence for | Type |
| --- | --- |
| Object and function names: `rwip`, `rwble`, `rwip_driver`, `sch_arb`, `sch_prog`, `sch_plan`, `sch_alarm`, `sch_slice`, `lld_*`, `llc_*`, `llm_*`, `ke_*`, `co_list`, `co_utils`, `h4tl`, `dbg_trc`, `nvds`, `emi`, `bt_rw_v9.o` | `[static]` `ar t libbtdm_app.a` |
| Time read: sample bit 31 of `+0x1C`, wait, read half-slot count, then `624 − fine counter` | `[static]` `r_rwip_time_get` |
| AES block: key in four words, operand pointer into EM, start bit self-clears, result 16 B after the operand | `[static]` `rwip_aes_encrypt_sync` |
| Control structures and exchange-table entries in EM, CS pointer stored in half-word units, RX descriptor ring with next-offset links | `[static]` |
| Four radio power-up and four TX/RX timing registers, one set per PHY rate | `[static]` `r_rf_rw_v9_le_init` |
| Diagnostic port select/read pair at `+0x50/+0x54` | `[static]` |

### Comparison with public headers

Each fingerprint was compared with the 5.x header [BK3633] and the 4.x
headers [BK7231N] and [DA14580]. All rows are `[external]` against the
`[static]` S3 facts above.

| # | S3 fingerprint | 5.x | 4.x | Result |
| --- | --- | --- | --- | --- |
| 1 | Clock at `+0x1C` (sample bit 31, count 27:0), fine counter `+0x20` | SLOTCLK `+0xF8`, FINETIMECNT `+0xFC`, same fields | BASETIMECNT `+0x1C` (sample bit 31, count 26:0), FINETIMECNT `+0x20` | 4.x position, 5.x field width |
| 2 | AESCNTL `+0xB0`, keys `+0xB4..+0xC0`, AESPTR `+0xC4` | Same offsets, start bit 0 | 4.2 `+0xE0..+0xF4`; DA14580 `+0xC0` | 5.x |
| 3 | DIAGCNTL/DIAGSTAT `+0x50/+0x54`, ERRORTYPESTAT `+0x60` | Same | Same | Both |
| 4 | RADIOPWRUPDN0..3 `+0x80`, RADIOTXRXTIM0..3 `+0x90` | Same offsets; SYNC_POSITION in PWRUPDN 31:24 | Same offsets in 4.2, SYNC_POSITION in TXRXTIM 31:24; DA14580 has one set | Offsets both; field placement 4.2 |
| 5 | TIMGENCNTL `+0xE0`, fields 8:0 and 25:16 | Same offset and fields | 4.2 `+0x110`, same fields | 5.x |
| 5a | Timers `+0xE4`, `+0xE8`, `+0xEC/+0xF0` | FINETIMTGT `+0xE4`, CLKNTGT1 `+0xE8`; second target pair at `+0xF0/+0xF4` | GROSSTIMTGT/FINETIMTGT `+0x114/+0x118` | 5.x for `+0xE4`, `+0xE8`; pair shifted by 4 |
| 5b | Event kick `+0x100`: bit 31 start, 3:0 ET index | ACTSCHCNTL, same bits | No match (RFTESTCNTL) | 5.x, exact |
| 6 | INTCNTL `+0x0C`, INTSTAT `+0x10`, INTACK `+0x18`, one register; bit order (see [Interrupts](#interrupts)) | INTCNTL0/INTSTAT0/INTACK0 at `+0x0C/+0x10/+0x14` plus INTSTAT1 and ACTFIFOSTAT | INTCNTL/INTSTAT/INTRAWSTAT/INTACK at `+0x0C/+0x10/+0x14/+0x18` | 4.2 positions; bit order matches neither |
| 7 | CS 90 B; sync word `+12`, CRC init `+16`, key `+44`, IV `+60` | 108 B; `+14`, `+18`, `+56`, `+72` | 4.2: 92 B; `+8`, `+12`, `+40`, `+56` | 4.2 layout + 4 bytes |
| 8 | ET entry 16 B, CS pointer at `+8` in half-words | 16 B, CSPTR `+8` | 4 B | 5.x |
| 9 | List block `+0x120..+0x17C`: init values for a 12-entry list at `0xC00` and a 10-entry list at `0xC60`, RPA random values | ADVTIM, WPALCNTL at the same offsets; COEXIFCNTL0, BLEMPRIO, SEARCH_TIMEOUT, RALCNTL, RAL_*_RND `+0x10` lower | ISO, coexistence and RAL registers elsewhere | 5.x, shifted by `+0x10` above `+0x138` |

Other offsets that match both headers: RADIOCNTL0..3 at `+0x70`,
FINECNTCORR and CLKNCNTCORR at `+0x40/+0x44`, VERSION at `+0x04`.
RFTESTCNTL at `+0xD0` matches 5.x only.

The list block matches 5.x by field and init value: ADVTIM, WPALCNTL and
WPALCURRENTPTR at the 5.x offsets `+0x120..+0x134`; then, after two
extra S3 registers at `+0x138/+0x13C`, SEARCH_TIMEOUT, COEXIFCNTL0,
BLEMPRIO0/1, RALCNTL, RALCURRENTPTR and RAL_LOCAL_RND/RAL_PEER_RND all
sit `+0x10` above their 5.x offsets. The decoded init values point at
the white list and resolving list in EM segment `+0x20C`. The mapping is
`[hypothesis]` built on `[external]` offsets and `[static]` values.

Offsets that match neither: `+0x048`, `+0x0F8`, `+0x138/+0x13C` and
everything from `+0x200` (EM mapper and other Espressif registers).
`+0x024` fits 4.2 only if BDADDRL/BDADDRU were removed.

[OER-315] holds no S3 register facts. It treats the producer of the
Espressif BLE hardware IP as unknown.

### Verdict

The core is RivieraWaves `[external]`. Its generation sits between the
public 4.2 and 5.x headers, which fits the `bt_rw_v9` naming in the
library `[hypothesis]`:

- Register positions from `+0x00` to `+0x9C` follow 4.2. Fields are
  mixed: RWBLECNTL init bits fit 5.x, RADIOTXRXTIM fits 4.2.
- AES, timer generator, timer targets and the event kick from `+0xB0`
  to `+0x100` follow the 5.x layout.
- The control structure is the 4.2 layout shifted by 4 bytes. The
  exchange table is the 5.x layout.
- The list, coexistence and RAL block from `+0x120` follows 5.x, with
  two extra registers that shift the rest up by `+0x10`.
- The interrupt bit order and everything from `+0x200` are Espressif's
  own.

No public header is an exact map. Both headers are a strong field
reference for the matching registers, and every use of a header field
on the S3 needs an oracle confirmation first.

## Staged plan

| Stage | Hardware pieces | Unknowns |
| --- | --- | --- |
| 1. Passive scan, RX only, channels 37/38/39 | Modem power and clocks (steps 0–4), PHY init and calibration (shared with Wi-Fi work), BT baseband RX setup (`libbtbb` RX path equivalents), EM mapping with segments 0–3, frequency table, one CS (sync word, CRC init, channel, RX window), ET entry and kick (`+0x100`), RX descriptor ring, interrupts on source 8 bits 2, 5, 6 at level 3 | Confirm the predicted CS fields (FORMAT value for passive scan, CH_IDX, RXWINSZ) and the 5.x ET entry fields; which baseband/AGC writes are needed for RX sensitivity; whether `bt_set_chn` is needed with the core driving the radio |
| 2. Advertising (planned, no TX now) | TX power index in CS, TX descriptors and buffers in EM, advertising channel map, TX interrupt bit 1 | TX descriptor format; TX power table meaning; regulatory checks |
| 3. Peripheral connections | Connection CS (access address, CRC init, channel map, hop, CSA#2), anchor timing, half-slot and half-µs timers (bits 10, 11), event-end handling within prefetch, sleep clock if sleeping | Window widening and drift handling registers; CSA#2 in hardware or software; ack/flow bits in descriptors |
| 4. Encryption and pairing | AES block (`+0xB0`), CS key/IV/counters, encryption enable bits, P-256 in software (ROM `ecc` excluded) | Exact CCM enable bits and counter layout; MIC failure reporting |
| 5. HID over GATT | No new hardware; ATT/GATT/HID in software over stage 3–4 | Throughput limits from descriptor count |

### From the receiver to a connection

The product is a peripheral. As a keyboard it advertises and accepts a connection, and needs
no scan. The host ignores advertising reports, and no call of it takes one.
Only a tool that shows the Bluetooth traffic around the device would use scan.c.
Until then it is a test of the receiver, linked into no product image. What it
proved carries over:

| From | Carries over | Does not |
| --- | --- | --- |
| core.c | Reset and version, memory mapping, event entries and the kick, clock, status bits, the receive ring, the checks for a stalled event and an overrun | The control structure of a scan. `ble_core_quiet()`, which refuses everything but a scan |
| scan.c | Coexistence, receive path, gain ladder, the receive half of the timing words | The step from channel to channel |

**Tuning is the big difference.** In an advertising event the core sends on the channel
and listens 150 µs later, with the PLL 2 MHz higher `[hypothesis]`. Software cannot retune the PLL in that
time. So the core must own the frequency (`0x6000E0C4` bit 25 clear), and the hop
module's memory needs entries for all 40 channels and for 2 MHz above each.

Steps in order. Steps 1 to 3 transmit nothing.

1. Done, see [Peripheral driver](#peripheral-driver). On the computer: a driver behind [radio.h](../../ble/radio.h), made from core.c, with
   transmit descriptors and the control structures of FORMAT 4 and 3, against the
   model. Transmitting stays off at compile time.
2. Done in run 8. Device, receive only: the passive scan with bit 25 clear and the
   hop memory filled. The core steps up by 2 MHz itself.
3. Done in runs 9 and 11. Device, receive only: interrupt source 8 instead of polls, the lead, the clock's error and
   an event that starts at a given microsecond.
4. **Needs the maintainer's approval, like every step after it.** The transmit half of the PHY for
   Bluetooth: calibration, power, the transmit half of the baseband. A calibration
   drives the transmit chain with tones, so treat it as radiating.
5. **The first packet on the air.** One ADV_NONCONN_IND on one channel at the
   lowest power, a few times, watched by a second receiver: frequency, content, power.
6. Radiating: ADV_IND on three channels. A phone sees the name. The scan response shows
   whether the core answers by itself and keeps 150 µs.
7. Radiating: accept a CONNECT_IND and hold the connection with empty PDUs.
8. Radiating: encryption by the core, pairing and the HID reports, with the host
   and link layer that exist.

## Oracle list

Capture on a lab board with the IDF controller; dump only, no TX.
Stage A: after `esp_bt_controller_init`. Stage B: after
`esp_bt_controller_enable`. Stage C: during a passive scan with
received advertisements (scan is RX only; scan requests stay off).
Stage N: native boot before any radio init.

| Range | Stages | Hypothesis tested |
| --- | --- | --- |
| `0x60026014`, `0x60026018` | N, A | BT clock bits 11, 16, 17 needed; reset bits released |
| `0x60008090`, `0x60008094` | N, A | Modem power domain and isolation state |
| `0x600C0028`, `0x600C002C` | N, A | Sleep clock source and divider 40 |
| `0x60031000..0x60031383` (225 words) | A, B, C | Register roles above; init values from `r_lld_core_init` and `r_rf_rw_v9_le_init` |
| `0x60031204..0x600312A0`, `0x600312C4`, `0x600312C8` | A, C | Mapping format; offsets 0, 0x400, 0xC00, 0x1000 … |
| EM via each mapping (segments 0–3 at least) | B, C | ET at `0x000`, frequency table at `0x100`; predicted CS layout; RX descriptor fields and received PDUs |
| `0x60011000..0x600110DF`, `0x60011800..0x600118B3` | A, B, C | Baseband RX state, AGC settings, interrupt mask |
| `0x6001C000..0x6001C1FF` | B, C | Shared AGC block settings used by BLE |
| `0x60042000..0x6004200F` | A, B | Low-power block; bit 7 state |
| `0x600350A0..0x60035120` | B, C | Coexistence PTI state |

Read with side effects, or registers not to touch blindly:

| Register | Effect | Evidence |
| --- | --- | --- |
| `0x60031018` INTACK | Write 1 clears status; reads harmless | `[static]` |
| `0x6003101C` bit 31 | Writing starts a clock sample | `[static]` |
| `0x600310B0` bit 0 | Writing starts AES | `[static]` |
| `0x60031050` | Writing changes what `+0x054` returns | `[static]` |
| `0x60031100` | Write programs an event | `[static]` |
| `0x6003138C` | Write-only mirror? Outside the backup range; do not read | `[static]` |
| `0x600312C4/C8`, mapping registers | Writing remaps EM under a running core | `[static]` |
| `0x60011090` | BB interrupt clear | `[static]` |
| `0x60026018` | Writes reset the modem | `[header]` |

Reads of `0x60031000..0x60031383`, `0x60011000..0x600110DF` and
`0x60011800..0x600118B3` are done by IDF itself through backup DMA, so
reading them while the core is idle is expected to be safe
`[static]` `btdm_ble_power_down_dma_copy`. Reads while an event runs are
untested.

## Answers for the link layer

The [link layer](../../ble/README.md) asks its driver 18 questions. Here
is what the library shows. "Measure" is the smallest run that settles
what is left, and "TX" says whether that run transmits.

| # | Answer | Evidence | Measure | TX |
| --- | --- | --- | --- | --- |
| 1 | FORMAT is bits 4:0 of CS `+0`. 2 central and 3 peripheral connection, 4 legacy advertising, 5 high-duty directed, 6 extended advertising, 8 passive and 9 active scan, 10 and 11 their auxiliary variants. | `[static]` `lld_con.o:r_lld_con_start`, `lld_adv.o:r_lld_adv_start_set_cs`, `lld_scan.o:r_lld_scan_start` | 8 is confirmed by the first reception | no |
| 2 | The advertising receive handler acts on CONNECT_IND and can report a SCAN_REQ. No software path sends a SCAN_RSP, so the core must. Both PDUs come as receive descriptors of the same event. That it answers only a request to our address is `[hypothesis]`. | `[static]` `lld_adv.o` receive path, by absence | Advertise next to a scanner that also asks for another address | yes |
| 3 | See [Descriptors](#descriptors). The core sets bit 15 of a transmit descriptor's first half-word when the PDU is acknowledged, and the handler then frees it. | `[static]` `lld_con.o:r_lld_con_tx_prog`, `r_lld_con_tx_isr`; `ble_util_buf.o:r_ble_util_buf_init` | Receive half: first reception. Transmit half: one connection | no / yes |
| 4 | CS `+24` is written once at connection start. No event handler touches its NESN, SN and LASTEMPTY bits, so they live there across events. That an unacknowledged PDU goes first again is `[hypothesis]`. | `[static]` `r_lld_con_start`; bit names `[external]` [BK3633] | Connection to a peer that withholds one acknowledgement | yes |
| 5 | In a scan the event goes on, raises its interrupts and ends in time (run 11). For a connection unknown. Only the name RXBUFF_FULL (CS `+24` bit 15) is known. | `[external]` [BK3633] | Full ring in a passive scan shows whether the event ends. NESN needs a connection | no / yes |
| 6 | Software sets MD, bit 4 of the transmit descriptor's header, when another PDU follows. | `[static]` `r_lld_con_tx_prog` | — | — |
| 7 | The key lies in CS `+44..+59` with octet 0 of the FIPS-197 order first, the IV in `+60..+67` in air order. Counters of 39 bits: transmit `+68..+72`, receive `+74..+78`, zeroed with the key. Software writes no direction bit, so the core derives it from FORMAT. Plain empty PDUs are `[hypothesis]`. | `[static]` `r_lld_con_enc_key_load` | One encrypted connection | yes |
| 8 | The length in a descriptor includes the 4 octets of the MIC, in both directions. Software subtracts them on receive. A wrong MIC is bit 4 of the receive status. Whether the octets reach the buffer is open: keep room. | `[static]` `lld_con.o` receive path | One encrypted connection | yes |
| 9 | The timestamp marks the end of the access address, late by the receive path delay. At 1 Mbit/s the library subtracts 40 µs and the delay in `+0x90` bits 14:8 to get the start of the preamble. The end of a packet is timestamp − delay + (2 + length + 3) × 8 µs. | `[static]` `r_lld_core_init`, `r_lld_con_rx_sync_time_update` | The true delay: a sender with a known start | by the sender |
| 10 | CS `+26`: up to 16,383 units of 2 µs, or another form with bit 15 set. The event's start is the start of the window, not its centre. Measured for a scan in run 11, open for a connection | `[static]` `r_lld_con_start`, `r_lld_scan_start` | — | — |
| 11 | CS `+32` counts slots of 625 µs. Whether the core stops a packet that would cross the end is unknown. | `[static]` `lld_scan.o:lld_scan_sched_optimize` | A short event on a connection with long PDUs | yes |
| 12 | CS `+22` takes the channel index. With FH_EN (bit 15) set the core steps first, so the library writes the channel before the wanted one: 39 for 37, 37 for 38, 38 for 39. In a connection software writes the last unmapped channel and the core adds the hop and applies the map in CS `+34..+38`. | `[static]` `lld_scan.o:r_lld_scan_start_hook`, `r_lld_con_start` | The receive descriptor names the channel used | no |
| 13 | The library starts no event less than 350 half-µs (175 µs) ahead. The core fetches 125 µs before the start. The driver's lead is 175 µs plus the longest interrupt delay. | `[static]` `sch_prog.o:r_sch_prog_ble_push_hack`, `r_rf_rw_v9_le_init` | Interrupt delay with a core timer, also during a flash write | no |
| 14 | Bit 24 of `+0x000` ends a scan, bit 25 advertising. Bits 5:3 of the event entry tell what became of it: 0 waiting, 3 ended, 4 aborted, 6 skipped. No abort of a running connection event was found. | `[static]` `coex_lld_scan_stop`, `lld_adv.o:r_lld_adv_stop`, `sch_prog.o`; names `[external]` [BK3633] | Scan abort: passive scan. Connection: let it run out | no / yes |
| 15 | Not in the library. | — | Half-slot clock against the computer's clock for 10 minutes. The computer's own error counts too | no |
| 16 | µs = (half slots × 625 + 624 − `+0x020`) / 2. The fine counter runs down from 624 in half-µs. The half-slot count has 28 bits and wraps after 23.3 h, so the driver must extend it. | `[static]` `rwip_driver.o:r_rwip_time_get` | — | — |
| 17 | The registers are known (`+0x080..+0x09C`), the values that give 150 µs are not. The power index comes from tables in `rf_txpwr.o`, which are flagged and not copied. | `[static]` `r_rf_rw_v9_le_init` | T_IFS and power with a second receiver | yes |
| 18 | The library uses data pointers at odd offsets, so buffers need no alignment. It writes a control structure between events, and transmit descriptors also during one. | `[static]` `ble_util_buf.o`, `r_lld_con_tx_prog` | — | — |

None of this contradicts [radio.h](../../ble/radio.h). The full driver has
to respect these limits:

* `limit` exists only in slots of 625 µs, so the driver rounds it down.
* What a window with bit 15 set means is open, so windows stay below 32.7 ms where they can.
* One advertising event covers up to three channels unless the channel
  map names one.
* Descriptor lengths include the MIC.
* Lead is 175 µs plus the interrupt delay, never less.

### Descriptors

Offsets are in octets. All rows are `[static]` unless tagged. Sources:
`ble_util_buf.o:r_ble_util_buf_init` and `r_ble_util_buf_rx_free`,
`lld_con.o`, `lld_scan.o`, `lld_adv.o`, `sch_prog.o`.

Transmit descriptor, 14 octets, from EM `0x1400`. A connection uses two
in turn.

| Offset | Contents |
| --- | --- |
| `+0` | Next descriptor 14:0. Bit 15: the core is done with it |
| `+2` | LLID 1:0, MD 4, length 15:8. In advertising the PDU header |
| `+4` | EM offset of the data |
| `+10` | Coexistence bits |

What the library puts around them, for a driver with transmit descriptors:

- **Legacy advertising.** Two descriptors that name each other as the next: first
  ADV_IND, then SCAN_RSP. CS `+28` names the first. `lld_adv.o:r_lld_adv_scan_rsp_data_set`
- **Our address** goes into CS `+6..+11`, probably what a request's AdvA is compared
  with `[hypothesis]`. Bit 7 of CS `+2` says that it is random. `r_lld_adv_start`
- **Advertising channels** are CS `+38` bits 7:5, one bit for each of 37 to 39. CS
  `+32` is 8 slots. `r_lld_adv_start`
- **Connection.** CS `+4` has bits 8 and 12 set, `+40` is 251, `+42` is 0. In CS `+22`
  the hop increment is bits 12:8 and bit 14 chooses algorithm 2. The event counter
  is CS `+80`. `lld_con.o:r_lld_con_start`, `r_lld_con_evt_start_cbk`
- **The receive window of a connection is doubtful.** Up to 16,383 the library
  writes half of the window's µs into CS `+26`, above that the whole
  window in slots. `r_lld_con_evt_start_cbk`. So the field may count
  units of 2 µs, or reach to both sides of a centre, and answer 10 may be
  wrong for µs. Run 11 measured 2 µs from the start in a passive scan.

Receive descriptor, 20 octets, from EM `0x1000`.

| Offset | Contents |
| --- | --- |
| `+0` | Next descriptor 14:0. Bit 15: finished |
| `+2` | Bit 15: set by software when it gives the descriptor back, cleared by the core. Errors: bit 0 sync, 2 length, 3 CRC, 4 MIC. The library drops an advertising PDU with any bit of `0x602D` |
| `+4` | PDU header: type 3:0, TxAdd 6, RxAdd 7, length 15:8 |
| `+6` | RSSI 7:0 in dBm, signed. Channel index 13:8, rate 15:14 |
| `+8`, `+10` | Half slots at the timestamp, 27:0 |
| `+12` | Fine count 9:0, label 15:11 |
| `+18` | EM offset of the data |

Event entry, 16 octets, from EM `0x0000`. Sixteen entries, used in turn.

| Offset | Contents |
| --- | --- |
| `+0` | Mode 2:0 (2 is Bluetooth LE), state 5:3, priority 15:11 |
| `+2`, `+4` | Start in half slots, low and high part |
| `+6` | `0x270` − half-µs within the half slot |
| `+8` | EM offset of the control structure / 2 |
| `+10` | Time held against other events; with bit 15 in slots |
| `+12`, `+14` | Priorities, also against Wi-Fi |

## Passive receiver

[core.c](../../ble/core.c) listens and does nothing else. This is its
sequence, from reset to the first PDU. Steps 1 and 2 are the caller's,
10 is its hook. [scan.c](../../ble/scan.c) is a caller: see
[What a passive scan needs](#what-a-passive-scan-needs).

| Step | Registers | Why it cannot transmit | Who does it |
| --- | --- | --- | --- |
| 1. Modem power, clocks and resets, [Power-on](#power-on) steps 0, 2 and 4 | `0x60026014` bits 11, 16, 17, `0x60026018`, `0x60008090/94` | Power and clocks only. After reset the core is disabled | Ours, `phy_start` |
| 2. Radio front end and receive calibration | [../phy](../phy) | The receive PHY starts no tone and no PA | Ours |
| 3. Interrupts off, core disabled, reset | `+0x00C`, `+0x000` bit 8, then bit 31 | Stops whatever ran | core.c |
| 4. Version is `0x09001B00` | `+0x004` | Read | core.c |
| 5. Clear and fill the exchange memory | RAM | The core is disabled and unmapped | core.c |
| 6. Map four kinds of memory: events with frequencies `0x0000`, control `0x0400`, ring `0x1000`, eight buffers from `0x7800` | `+0x204..+0x2A0`, `+0x2C4`, `+0x2C8` | `0x1400`, the place of transmit descriptors, stays unmapped | core.c |
| 7. Test modes off | `+0x0D0 = 0`, `+0x050 = 0` | Clears the endless carrier and the test packets | core.c |
| 8. Core control `0xF`, empty lists, longest PDU 255, ring pointer | `+0x000`, `+0x130..+0x174`, `+0x2D4`, `+0x024` | No event is programmed | core.c |
| 9. Radio timing and the frequency table's offset | `+0x070..+0x09C`, `+0x0E0` | Delays used by an event; there is none | core.c, values from the caller |
| 10. Bluetooth baseband: receive path, correlator, gain, detection. Hook `baseband` | `0x60011000`, `0x60011800`, `0x6001C000` | Settings only; a packet is started by the core. The transmit half of the library's set-up is left out | scan.c, one field and the gain ladder |
| 11. Enable, wait for the clock to move, enable status bits | `+0x000` bit 8, `+0x01C`, `+0x00C` | An enabled core without a kick is idle | core.c |
| 12. Tune | RF PLL, 2 MHz above the channel | The receive path only | The core, from the entries of `phy_hop_fill` |
| 13. Control structure of a passive scan | RAM: FORMAT 8, 1 Mbit/s, access address `0x8E89BED6`, CRC init `0x555555`, no filter, channel, window; the rest 0 | FORMAT 8 has no transmit phase. Active scan is 9 | core.c |
| 14. Event entry, read everything back, kick | RAM, `+0x100` | `ble_core_quiet()` refuses the kick unless all conditions below hold | core.c |
| 15. Poll `+0x010`, take PDUs from the ring | `+0x010`, `+0x018` | Read and acknowledge | core.c |

What keeps the core from answering:

1. FORMAT is 8. The library uses it for a passive scan and 9 for an
   active one `[static]`. That the core sends nothing in FORMAT 8 is what
   the format is for, and still `[hypothesis]` until a device has run it.
2. Both transmit pointers, CS `+28` and `+52`, are 0, as the library
   leaves them in a passive scan `[static]`. An active scan has its
   request at `+52`.
3. No transmit descriptor exists, and its segment is not mapped.
4. The register with the test modes is 0.
5. All sixteen event entries are idle or name this control structure.
6. If the core still reports a transmitted packet (status bit 1), the
   driver resets it and returns `BLE_CORE_SENT`. This is an alarm after
   the fact, not a guard.

Points 1 to 5 are read back before every kick. Pointer 0 is not an
invalid address: EM offset 0 holds the event entries. Points 1 and 3
therefore carry the weight, not point 2 alone.

The driver polls. A short PDU takes 80 to 376 µs on the air, so eight
buffers last at least 0.6 ms on a channel without gaps and several
milliseconds in practice. An interrupt handler on source 8 can come with
the full driver.

Bits 9 and 10 of `+0x000`, which the library sets, stay clear. Bit 9 is
ADVERTFILT_EN `[external]` and probably hides damaged advertising PDUs
`[hypothesis]`. The receiver counts those.

Values taken over from the library's writes without a known meaning: bit
5 of CS `+0`, bit 11 of CS `+2`, bit 12 of CS `+4` (a receive threshold
by its public name), the entry's words `+12` and `+14`, and bits 3:0 of
`+0x000` (default window, by its public name). They are the same on every
board. The library's word is not enough for them to stay: the first
device session clears each in turn. The offsets of the memory segments
are ours to choose, as far as the core allows. core.c starts with the
library's, and the same session tries others.

### What core.c leaves out

The library writes more on its way to a passive scan. The model in the
tests is written from the same notes, so it cannot notice what is
missing. `[static]` `r_lld_core_init`, `r_rf_rw_v9_le_init`,
`r_lld_scan_start`, `r_lld_rxdesc_check`, `r_lld_update_rxbuf`.

| Left out | Why |
| --- | --- |
| `+0x2D0` and status bit 18 | The library moves the core to another receive descriptor there, only when it resizes the buffers. In normal running it gives a descriptor back in memory alone, and so does core.c |
| `+0x000` bits 9, 10, 20 | 9 and 10: see above. 20 concerns connections by both public names |
| `+0x120`, `+0x124` | Steps between advertising channels, limits for auxiliary packets, backoff of active scans |
| `+0x148` | Search timeout, reset value 16 in 5.x `[external]`, and the library writes 16 |
| `+0x178`, `+0x17C` | Random numbers for private addresses |
| `+0x2D8`, status bits 21 and 22 | Only behind a configuration flag |
| `+0x364` bits 8:0 | Upper limit of the scan, from the library's configuration. **Doubtful**: a scan might need it. The device run tries the maximum |
| `+0x32C..`, `+0x360` | Priority of one activity against Wi-Fi, software check for a clear channel. The default configuration has no entry for a passive scan, so the library writes neither `[static]` |
| CS `+0` bit 9 | RXBSY_EN `[external]`. The library's default sets it for a scan `[static]`. It made no difference to who owns the receiver (`20261222-022845-deaf`) `[measured]` |
| `0x60042000`, `0x6004200C` | Sleep controller: wake-up times and one mode bit. The core runs and keeps time without them `[measured]` |
| `0x60011050` bits 10:3 | Baseband. Derived from the core's transmit power-up time, so probably a transmit delay `[hypothesis]`. The device run tries it |
| `0x60011868` bits 13:11 and 5 | Baseband. The library clears them again after its baseband set-up unless an option is on, so its second correlator try is probably off `[hypothesis]`. The device run tries both |
| CS `+24`, `+40`, `+42` | Zero in core.c, and zero in the library's scan |
| Lists with 12 and 10 empty entries | core.c names lists with no entries. No filter is on |
| Mapping registers of unused segments | core.c gives them starts of its own. **Doubtful** if the core looks at disabled registers |

The caller's radio words are the five of [Radio timing](#radio-timing).
core.c sets only the frequency table's offset itself.

### What a passive scan needs

**In short**, `[measured]` on one board in `20261222-031356-gain` and
`20261222-035013-middle`: after `phy_start`, reception on channels 37 to 39
needs the PLL 2 MHz above the channel, two coexistence fields, one field of
the Bluetooth baseband and the gain ladder's base and top. Nothing of
`libbtbb`.

The receiver heard its first PDUs in `20261222-031356-gain`. The table is
that run.
Each trial was set up from power-off. Those above the channel listened on
37 and 38, those below on 38 and 39, those on the channel on all three.

| Trial | Good PDUs | CRC errors | Other bad descriptors after an access address |
| --- | --- | --- | --- |
| PLL 2 MHz above the channel | 54 | 6 | 4 |
| The same again | 55 | 5 | 10 |
| The same at the end of the run | 53 | 4 | 8 |
| PLL 1 MHz above | 0 | 0 | 2 |
| PLL 1 or 2 MHz below | 0 | 0 | 0 |
| All 26 trials on the channel itself | 0 | 0 | 0 |
| +2 MHz without the core's side of the coexistence | 0 | 0 | 0 |
| +2 MHz without the arbiter's side | 0 | 0 | 0 |

So three things are needed, each on its own: the offset and both sides of
the [coexistence](#who-owns-the-front-end). Only PDU types 0 and 2 came, no
length was impossible and every descriptor named the right channel. The RSSI
byte read −60 to −100 dBm. A computer in the same room saw its strongest
advertisers at −57 and −63 dBm in that hour. The transmit lines read 0
throughout.

**What was wrong before.** Runs 2 and 4 tuned the PLL to the channel itself.
Run 2 also left the front end with Wi-Fi. Every silent fallback of
those runs, and of the on-channel part of this one, was tried on the wrong
frequency. They say nothing about the word they changed. The trial that
heard used none of them, so none is needed.

**Why +2 MHz.** Wi-Fi decodes frames on 2412 MHz with the same divider
rule, so the PLL is where we think it is and the offset belongs to the
Bluetooth receiver. A receiver with a low intermediate frequency behaves
like this: the wanted channel lies beside the local oscillator, away from
its DC part, and the digital side shifts it back. Two
observations fit:

- The ADC shows a DC part of about −120 of 2,048 in I at every Bluetooth
  gain. On the channel itself it would lie in the middle of the signal.
- `0x6000E0C4` holds 2 in bits 19:16 and 4 in bits 23:20. Our PHY sets
  them, and the library passes them when it sets up the hardware's choice of
  frequency `[static]` `set_chan_freq_hw_init`. The core counts frequencies
  from 2402 MHz and the hop module's memory from 2400. So 2 leads to the
  channel itself and 4 to 2 MHz above it. Bits 19:16 would be the step for
  transmitting and 23:20 the one for receiving `[hypothesis]`, see
  [phy.md](phy.md).

That the intermediate frequency is 2 MHz, and that these fields hold it, is
`[hypothesis]`. The offset is measured for reception only. While bit 25 of
that register is set, software owns the channel and the module adds neither
step, so the caller adds 2 MHz. When the core chooses the frequency
(bit 25 clear), the module adds it, and its memory needs an
entry for every frequency the core can reach: `phy_hop_fill`.

**What run 6 added** (`20261222-035013-middle`, `[measured]`). The transmit
lines read 0 throughout.

| Question | Answer |
| --- | --- |
| Where is the middle? | At +2.00 MHz: 53 good PDUs in 2.4 s. None at any other step from +1 to +3.5, also not at +1.75 and +2.25. At +2.25 there were 3 CRC errors |
| Channel 39, at 2482 MHz | As good as the others |
| Long trials | 106 good PDUs on 37 in 5 s, 108 on 38 in 5 s, 117 on 39 in 4 s, with 0, 1 and 4 CRC errors |
| Baseband words | Without any call of `libbtbb` nothing is heard. With `0x60011008` bits 28:23 set to 4 and nothing else it is as good as with the library, 34 good PDUs against 35 |
| Coexistence | [Two fields](#who-owns-the-front-end) |
| Gain ladder | Base 6 in Wi-Fi's ladder is as good as entries of its own |
| RSSI | The descriptor's byte follows Bluetooth's power reading within 4 dB from −50 to −85 dBm, so it is taken for dBm. Both come from the same receiver, so this is no calibration |

After `phy_start` bits 28:23 of `0x60011008` stand at 60, not 4. What the six
bits mean is `[hypothesis]`: 4 is the argument the library passes to
`bt_bb_v2_rx_set`. The other words of the library are idle at the
levels heard here. They set thresholds, limits and restarts of the AGC and the
correlator, and may matter for weak or colliding packets. That is not measured.

The receiver tolerates less than 0.25 MHz. An advertiser may be off by
150 kHz by the specification, so there is little room for an error of our own `[hypothesis]`.

**scan.c** holds exactly this: the two coexistence fields, the
receive path, the ladder's base and top, the five words of [Radio timing](#radio-timing) that all
hearing trials used, and the step from channel to channel. It puts the
arbiter back when it stops, because that word outlives a power-off. The
ladder's top and the two copies of its base were set in every trial, so
they are measured as a set. scan.c itself ran in
[run 7](#device-plan-passive-reception) and passed.

### What the PHY lacks

This describes the receive PHY in [../phy](../phy).

| Need | State |
| --- | --- |
| Power, clocks, resets | Covered. Our PHY's first step sets clock bits 11, 16 and 17 and releases bits 9 to 13 of the reset register |
| Front end and DC calibration | Covered for Wi-Fi. Unproven for Bluetooth |
| Gain memory | Probably not missing. With its base in Wi-Fi's entries Bluetooth hears as well (`20261222-035013-middle`) `[measured]`. It never needs the entries from 83 on: run 7 left them out and heard (`20261222-041727-product`) `[measured]`. In the library Wi-Fi uses the entries from 0, Bluetooth a ladder of its own from 83, at most 77 steps `[static]` `phy_rx_gain.o:wr_rx_gain_mem`, `set_rx_gain_table`. Our PHY fills 0 to 82 only. The base also stands in `0x60011848` bits 23:16 and `0x6001C0D0` bits 24:17, the top step in `0x6001C0A4` bits 21:15 |
| Bluetooth filter word | Not missing. `rom_bt_filter_reg` sets `0x60006100` bits 25, 23 and 22 `[static]`, and with our PHY alone they read set (`20261222-020008-scan`) `[measured]` |
| Antenna switch | `ant_btrx_cfg` writes `0x6001C11C` bit 3, `0x600060B8` and `0x600060BC`. Only an application's call for several antennas reaches it `[static]`. The Cardputer has one |
| Tuning to 2404, 2428 and 2482 MHz | Covered, by the core itself after `phy_hop_fill` (`20261222-050540-hop`) `[measured]` |
| 1 Mbit/s receive baseband | One field, which scan.c writes. See [Baseband words](#baseband-words) |
| Radio timing of the core | See [Radio timing](#radio-timing) |
| Coexistence | Needed, or Bluetooth never gets the receiver `[measured]`. scan.c does it. See [Who owns the front end](#who-owns-the-front-end) |

The gain memory can be filled with the steps of our own ladder at 83 and
up, or the base can be set to a step of the Wi-Fi ladder. The second way
needs no memory and no extra time. Both hear equally well, 34 against 35
good PDUs in 1.6 s (`20261222-035013-middle`) `[measured]`, so scan.c starts at step
6. Its top step, 76, then lands on 82, the last entry of Wi-Fi's ladder.

**The gain is up, as far as the ADC shows** (`20261222-022845-deaf`,
`[measured]`, one board). All readings here are the IQ estimator's power
without its DC part:

| Receiver | Power |
| --- | --- |
| Wi-Fi, index forced to 60 | 1,500 to 2,000, once 9,600 |
| Bluetooth, 2402 MHz | 230,000 to 600,000, whatever Wi-Fi index is forced |
| Bluetooth, 2480 MHz | 48,000 to 230,000, the same |

The ladder in [phy.md](phy.md) predicts 1,600 for index 60 and 258,000 for
82, the strongest, from noise alone. One of its units is about 132 of the
estimator's, by the clipped reading in both. So Bluetooth is within about
7 dB of the strongest step, which is right for an AGC that has found no
packet. The DC part of the ADC reading rises too, to −90 to −134 of 2,048
in I.

**Bluetooth takes its gain from the entries from 83 on**
(`20261222-031356-gain`, `[measured]`). With all of them filled with one
step, the pbus lines equal those of Wi-Fi forced to that index, and
the ADC follows:

| All entries hold step | Power at the ADC without DC |
| --- | --- |
| 40 | 1,100 to 1,260 |
| 60 | 6,200 to 14,900 |
| 82 | 700,000 to 2,600,000 |
| Our own ladder | 160,000 to 460,000. The lines are those of steps 72 to 76 |

In the three trials that heard, the lines in Bluetooth's hands changed 400
to 700 times in two seconds. In most silent ones it was under 100 in three
seconds, but not in all. Reading the gain memory back by leaving out the
write bit does not work.

### Who owns the front end

In the first runs the core worked and the receiver heard nothing
(`20261222-020008-scan`, `[measured]`): version and clock right, every
event ran to its end, and each left exactly one descriptor with an error
other than CRC. The baseline and all ten fallbacks gave the same.

That descriptor means "no access address found" (`20261222-022845-deaf`,
`[measured]`). It comes when the window closes, after 1000.9 ms of a
1000 ms event and 100.9 ms of a 100 ms one, with status `0x1041`: bit 0
SYNC, and bits 6 and 12.

Wi-Fi and Bluetooth share one front end. No function of `libphy` or
`libbtbb` switches it from one to the other `[static]`, and the ADC, the
filters and the clocks have one set-up for both. The hardware decides, and
the library prepares that decision between its baseband set-up and the
first scan. What it does is `[static]`, what it changes is `[measured]` in
`20261222-022845-deaf`, one board, each row from power-off:

| What the library does | Where | Bluetooth gets the receiver? |
| --- | --- | --- |
| Nothing of this table | — | no |
| Core's side: `+0x150` bits 7:4, 1 and 0, bits 8:4 of `+0x048`, one priority per kind of packet in `+0x15C` and `+0x160`. `+0x150` is `0x10` in reset, so the side is off | `r_rwip_wlcoex_set`, `coex_pti_v2` | not alone |
| Arbiter in the Wi-Fi MAC: `0x60035084` bits 27:24, 19:8 and 0, `0x60035098` bits 31:16, `0x6003509C` | `coex_pti_v2` | not alone |
| **Both sides** | | **yes** |
| Both, and the core signals that it receives, CS `+0` bit 9 | `r_lld_scan_start` | yes, no difference seen |
| Arbiter, and its timer 1 held for Bluetooth, without the core's side | `force_coex_timer1_bt_v2`, `coex_hw_timer_set` | yes |
| Wi-Fi MAC asleep, also with the Wi-Fi baseband off, with the arbiter but not the core's side | our own idea | no |
| Resets 3 and 9 to 13 pulsed again, with the arbiter but not the core's side | `bt.c` `[header]` | no |

In no row was a PDU heard, because all of them were tuned to the channel
itself. With the offset, taking away either side makes the receiver deaf
again (`20261222-031356-gain`, `[measured]`), and Bluetooth's power reading
then stays below −100 dBm all the time.

Of all these fields two are needed (`20261222-035013-middle`, `[measured]`):
bits 1:0 of `+0x150`, by which the core asks, and bits 27:24 of `0x60035084`, by
which the arbiter lets it win. The others are idle, one by one and all together.
They set priorities for other kinds of packets and time limits, which matter
once Wi-Fi and Bluetooth share the air `[hypothesis]`.

With only one of the two missing, the first event never ends: no descriptor, no end
status, and core.c reports `BLE_CORE_STALLED` with an error register of 0. Taking away
a whole side, as in run 5, lets events end in silence. Probably the core
waits for an answer to its request that never comes `[hypothesis]`.

How it shows, in exactly the rows with a yes:

- The Wi-Fi AGC's words `0x6001C04C`, `0x6001C050`, `0x6001C06C`,
  `0x6001C078` and `0x6001C128` stand still. Its noise measurement never
  finishes while the Wi-Fi baseband is on.
- `0x600110B0` moves, and only there. Its low byte is Bluetooth's power
  reading `[static]` `bt_get_channel_pwr`.
- The descriptor's RSSI byte is 137 to 157, −119 to −99 dBm if it is signed,
  so noise. Otherwise it is 0 or 128.
- A forced Wi-Fi index no longer changes the power at the ADC.
- `0x60006118` has bit 1 set.

The pbus read-back holds three lines of 9 bits per word `[static]`
`rom_pbus_rd`. In Wi-Fi's hands bits 17:9 of `0x60006114` follow the AGC
and bits 26:18 are 0. In Bluetooth's hands it is the other way round, and
bits 26:18 stand still. In both cases the live value also stands in bits
26:18 of `0x6000611C`. So the word probably shows each side's request and
the other the result `[hypothesis]`. Only the first part of each event was
watched, so a short change of gain could have been missed.

`0x60033CA0` bit 14 reads set in some trials and clear in others. It is a
state of the Wi-Fi MAC, and nothing of ours writes it. It was read
after the power-off and before the trial's own set-up: 0 in all three trials
that heard, 1 in six silent trials and one Wi-Fi measurement. Two silent trials with the same
set-up read 0 and 1. Read after the set-up in `20261222-035013-middle` it is
0 in some trials that hear and 1 in others, so it does not decide anything.

Two bounds on this:

- The three arbiter words outlive the modem's power-off. After the arbiter's
  first trial they were set in every later one. So the first four rows are
  clean. The rest had the arbiter in addition, as the table says. Later images put the words back to `0x3202`, 0 and 0.
- `+0x530` reads 0 also after the write, and bits 8:4 of `+0x048` are set
  in reset. Neither needs a write.

The ten fallbacks of the scan image all ran without ownership and without
the offset. They prove nothing.

Timer 1 is at `0x600350B0`, bit 31 on, bit 30 Bluetooth, bit 28 forced, bits
27:24 the priority `[static]`.

Less likely: `+0x000` bits 9, 10 and 20, the sleep controller at
`0x60042000`, and Bluetooth interrupts, which nobody here waits for.

The hop start moves registers 1 and 5 of the RF PLL by one step on some
tunings, three of five in `20261222-022845-deaf`. Register 1 is the VCO
capacitor code, register 5 its read-back. The other eleven registers do
not change `[measured]`. The module takes the code from its own memory,
which our PHY does not fill `[static]`. The code stays inside the lock
window, which is five steps wide to each side `[measured]`. Wi-Fi channels go
through the same start and receive.

### Baseband words

`bt_bb_v2_init_cmplx` in `libbtbb` is a list of field writes. It has no
loop, no calibration and no wait `[static]`. Its closure is twelve small
functions of the same object, a version print, and one word of the PHY's
state: the Bluetooth ladder's top step less 5, once in each octet.

| Function | What it is | Fields |
| --- | --- | --- |
| `bt_bb_v2_tx_set` | Transmit path, `0x60011008` bits 22:17, `0x6001100C`, `0x60011018`. **Left out** | 5 |
| `bt_bb_v2_rx_set` | Receive path, `0x60011008` bits 28:23, clears two bits in `0x60011888` and `0x60033C18` bit 31, sets clocks in `0x60026010` (our PHY sets them too) | 5 |
| `bt_bb_corr_set` | Access address correlator, `0x60011064`, `0x60011068` | 9 |
| `bt_bb_dpo_set` | "DPO", probably the phase or drift tracking, `0x60011020..0x60011038` | 7 |
| `bt_bb_restart_set` | When the AGC starts again for a stronger packet, also in `0x6001C0xx` | 14 |
| `bt_bb_target_set` | The AGC's target level, one value in twelve places, and a second one in four | 16 |
| `bt_bb_detect_set`, `bt_bb_v2_rx_rssi_thresh` | Energy detection and two RSSI thresholds | 10 |
| `bt_bb_gain_set`, `bt_agc_gain_max` | Base and top of the gain ladder, limits derived from the AGC's target | 17 |
| `bt_bb_v2_recorrect` | Second try of the correlator within a packet | 9 |
| `bt_bb_filter_sel` | Channel filter, `0x6001104C` bit 4 | 1 |

They touch about 33 registers. Several fields repeat one value for
the Bluetooth baseband at `0x600118xx` and the shared AGC at `0x6001C0xx`.
The meanings follow from the function names and are `[hypothesis]`.

One of these fields is needed: the receive path, `0x60011008` bits 28:23, and
the ladder's base and top, which are our choice. See
[What a passive scan needs](#what-a-passive-scan-needs). The other values are not in
this repository and need not be.

### Radio timing

The core has eight timing registers, two for each rate. At 1 Mbit/s only
the first of each kind is used. Names are `[external]` from [BK3633] and
[BK7231N], which agree unless noted.

| Register | Field | For reception? | Our value and why |
| --- | --- | --- | --- |
| `+0x070` | Serial port to an outside radio | no | 0: there is none |
| `+0x074` | 13 DPCORR_EN, 12 JEF_SELECT (correlator), 9:4 XRFSEL (radio interface) | yes | `0x1020`, as the library leaves it. It selects wiring inside the chip. Each field is cleared once on the device |
| `+0x078` | 18:16 SYNCERR, wrong bits allowed in the access address (5.x) | yes | 0, the strictest. It can only lose weak packets. The library allows 1 |
| `+0x078` | 31:19, 15:0 | probably not | Other rates (5.x). Left at reset. The library writes the whole word, so the device run tries that |
| `+0x080` | 23:16 RXPWRUP0, receiver on before the window | yes | 64 µs. Our receiver stays on and is tuned before the event, so the need is near 0. It must be shorter than the prefetch. 0 and 100 are tried too |
| `+0x080` | 14:8 TXPWRDN0, 7:0 TXPWRUP0 | no | None |
| `+0x090` | 14:8 RXPATHDLY0 | timestamp only | Reset value. The library does not write it for this rate |
| `+0x090` | 22:16 RFRXTMDA0, for test modes | no | None |
| `+0x090` | 6:0 TXPATHDLY0. The library's 13 is here | no | None |
| `+0x084..+0x08C`, `+0x094..+0x09C` | 2 Mbit/s and coded | no | None |
| `+0x0E0` | 8:0 prefetch, 25:16 give-up time, in half-µs | yes | 300 and 500: fetch 150 µs before the start, give up at 250 µs. Longer than the power-up, far shorter than core.c's lead of over 900 µs |

So core.c needs five words, not eight, and each has a reason of ours.
All trials that heard used exactly these (`20261222-031356-gain`,
`[measured]`), so they are sufficient. Whether each is needed is not tested.

### The tuning call

scan.c used this until run 8. Now the core tunes itself, from the entries
of `phy_hop_fill`.

The PHY has it since `4d9595b` on `native-rxcal`. The caller adds the
receiver's offset: `mhz` is the channel's frequency plus 2. Since `386f0447` it
takes up to 2482 MHz, which is channel 39.

```c
/* Tune the PLL to `mhz`, 2402 to 2482, for the Bluetooth receiver. */
phy_status_t phy_tune_mhz(phy_t *phy, unsigned mhz);
```

| | |
| --- | --- |
| Before | `phy_start` has returned `PHY_OK`. The Wi-Fi MAC sleeps. No event of the Bluetooth core is running. The core may be enabled |
| After `PHY_OK` | The RF PLL is locked on `mhz`. Bit 25 of `0x6000E0C4` is **set**: software owns the channel. The hop module reports `mhz` − 2400. The transmit lines are 0. No Bluetooth or AGC register has changed |
| Other results | `PHY_BAD_CHANNEL` outside the range, before anything is written. `PHY_NO_LOCK`, `PHY_TIMEOUT`, `PHY_NO_HOP` as in `phy_tune`. The channel is then undefined, a new call may repair it |
| Back to Wi-Fi | `phy_tune` clears bit 25 again and writes its channel words. `phy->channel` is 0 in between |
| Time | Bounded, under 1 ms at the first try |

Since `74c78ff` the call also writes the hop module's memory entry of the
frequency it is given, so the entry in use is the one with the offset. It
fixes the PLL's current and reads the PLL back after the hop start.
`PHY_NO_LOCK` then also means that the PLL did not keep our values. Before
that commit the hop start loaded whatever `libphy` had left in that memory, which
outlives a reset and a power-off `[measured]`.

Bit 25 is set before the PLL moves. If it is clear, the core picks an
entry of that memory for each event `[static]` `phy_hw_freq.o`. `bt_bb_v2_init_cmplx` ends with
the bit clear, so the order is baseband first, then tuning. Channel words
that exist only for Wi-Fi, the spur filter and the top octet of
`0x6000E14C`, are not needed `[static]` `set_chan_freq_sw_start`.

## Device plan: passive reception

Every step only receives. The main session starts the runs. Runs 1, 2, 4,
5, 6, 7, 8 and 9 are done and the receiver hears. Run 6 took the place of run 3.
Run 10 is next.

**Images.** Runs 1 to 6 used six lab images in RAM, loaded through the ROM's download
mode, no flash write. They hold our receive PHY, core.c, a tuning call as
above and the receive half of `libbtbb`'s set-up. No `libphy`, so no
calibration that drives the transmit chain, and no `libbtdm_app`. Lab
code stays out of this repository. A script accepts an image only if all
its objects and library functions are on a short list and a fresh build of the
sources gives the same bytes. It must refuse
images with the transmit set-up, a calibration or tone of `libphy`, a ROM
PHY function, a link layer or an active scan.

| Run | Time | What it does |
| --- | --- | --- |
| 1. Words | 10 s, twice | Three starts of the PHY from power-off. Reads the baseband before and after its set-up, and the core's registers in reset. The core is never enabled |
| 2. Scan | 2 min | Channels 37, 38 and 39 in turn, 1 s each. Then one change at a time, each next to a reference |
| 4. Deaf | 40 s | Which stage is dead: see below |
| 5. Gain | 2 min | Bluetooth owns the receiver. Its gain, then the fallbacks again: see below |
| 6. Middle | 2.5 min | Where exactly the receiver hears, and what of the set-up it needs: see below |
| 7. Product | 65 s | Only code of this repository, without any library: see below |
| 8. Own tuning | 65 s | The core chooses the frequency, from entries of our own: see below |
| 9. Timed events | 2.5 min | Interrupt, lead, start, window and clock: see below |
| 10. Windows | 1 min | What a closing window does, and the start again: see below |
| 3. Leave out | — | Part of run 6 |

The board is reset once after each run and the installed firmware must
start.

**Changes in run 2.** Bit 5 of CS `+0`, bit 11 of CS `+2`, bit 12 of CS
`+4`, the entry's words `+12` and `+14`, and bits 3:0 of `+0x000`, each
cleared. Another layout of the exchange memory: control at `0x0800`, ring
at `0x1800`, buffers from `0x2000`. The Wi-Fi gain ladder instead of one
at 83. The timing fields of the table above. What is not needed leaves
core.c. What is needed is marked `[measured]`. Then 50 ms without a poll,
to fill the ring, and a stop in the middle of an event.

**Record in runs 1 to 6.** Per channel: events, skipped events, good PDUs, CRC errors,
other errors, overruns, PDU types, PDUs of a length their type cannot
have, RSSI in steps of 5 dB. Also the version, the clock's rate, the error
register, and the words above. No payload, no address, no name and no
number of devices leaves the chip.

| Check | Success |
| --- | --- |
| Words | The same in every start |
| Core | Version `0x09001B00`; the clock gains 3,200 ± 1 half slots per second |
| Silence | Status bit 1 never set, the transmit lines read 0 at every tuning |
| Reception | At least 100 good PDUs on each channel, with a phone advertising nearby |
| Plausible | Types 0 to 7 only, no impossible length |
| Channel | The descriptor's channel is always the one asked for |
| Quality | More good PDUs than CRC errors with the phone within a metre |
| Ring | After 50 ms without a poll at most eight PDUs wait and reception goes on |
| Stop | A new start receives again |

**If nothing arrives,** run 2 itself tries the doubtful points, one second
per channel each: the Wi-Fi ladder, the Bluetooth filter word, no start of the
hop module, no second correlator try, the word at `0x60011050`, the scan
limit, the sleep clock from the crystal, the other layout, the library's
receive timing, and the library's choices together. It goes on with the
first that helps. The core's own choice of frequency is not tried: nothing
fills the hop module's memory. An error interrupt is recorded and the core
starts again, up to ten times per event.

None helped (`20261222-020008-scan`). Run 4 looked at the stages one by one:

| Question | How |
| --- | --- |
| Does the ADC see anything on 2402, 2426 and 2480 MHz? | The IQ estimator of our receive calibration and the AGC's noise measurement, with Wi-Fi on 2412 MHz as the reference, without and during an event |
| Is the receiver on during an event? | The pbus read-back at `0x60006110..124` and every word of the front end, AGC and both basebands, sampled in the event, in the idle core and in working Wi-Fi reception |
| When does the bad descriptor come? | Its status, channel, RSSI and time in the event |
| Who owns the front end? | The rows of [Who owns the front end](#who-owns-the-front-end), one by one, all together, and with the arbiter held for Bluetooth |

Its answers (`20261222-022845-deaf`, `[measured]`): the ADC is alive on all
three frequencies, also in an event. The descriptor says that no access
address was found. Bluetooth gets the receiver only with
[both sides](#who-owns-the-front-end) of the coexistence set up. Then the
baseband measures noise and still finds nothing.

Run 5 starts there. Each trial begins with clean arbiter words:

| Question | How |
| --- | --- |
| Does Bluetooth take its gain from the entries from 83 on? | All of them filled with step 40, 60 or 82. The power at the ADC must follow |
| Which gain does it use, and does it move? | The pbus lines at forced Wi-Fi indices as a key, then the same lines through whole events |
| Is there a signal at all? | Bluetooth's power reading, counted in steps of 10 dB through whole events |
| Own ladder or base in the Wi-Fi ladder? | Both. Hits decide. Without hits the rest runs on both |
| Do the fallbacks of run 2 help now? | The other nine again, then the Wi-Fi MAC asleep |
| Is the receiver beside the channel? | Tuned 1 and 2 MHz higher and lower |
| What is needed? | If something is heard, one part at a time is left out |

A hit is a good PDU, a CRC error, or another bad descriptor without the
SYNC bit. A phone that is known to advertise must be
within a metre, or silence proves nothing.

Its answers are in [What a passive scan needs](#what-a-passive-scan-needs)
(`20261222-031356-gain`).

A first image for this run went silent early and gave no result
(`20261222-025535-gain`). The stack pointer that the ROM's window handlers
save was never set for images loaded over USB. The first deep call chain
then spills registers to whatever address that word holds. In the next
run the word of that earlier image read `0x00000064`, which is no address in RAM
and fits. The word of the deaf image read `0xa5a5a5a5`, which is no
address either, and that image ran to its end. That speaks against it. The
start code, the layout and the tracing changed together, so the cause stays
`[hypothesis]`. The start code sets the word now.

Run 6 asks, always at +2 MHz or at the middle once it is known:

| Question | How |
| --- | --- |
| Where is the middle, and how wide is it? | +1 to +3.5 MHz in steps of 0.25, all three channels, up and down within one start |
| Own ladder at 83 or base 6? | Both, from power-off. Base 6 wins a draw |
| Which baseband words are needed? | The fields of each library function back at their values from before the set-up. Then a start without any call of the library, then one register at a time. The words that remain must be enough alone, from power-off |
| Which coexistence words are needed? | One left out at a time |
| How good is it? | Each channel until 100 good PDUs or 8 s: the share of CRC errors, and the RSSI byte against Bluetooth's power reading |

A word counts as idle if at least 60 % of the good PDUs remain without it.
Air traffic changes from second to second, so this finds words that matter
much, not those that cost a decibel.

The rule, written before the run:

| Result | Consequence |
| --- | --- |
| A transmit line not 0, output lost, or fewer than 10 good PDUs in `whole_plus_2` at the start or the end | The run decides nothing and is repeated |
| +2 MHz has at least half of the good PDUs of the best offset | The offset stays 2 MHz. Otherwise it becomes the nearest whole MHz to the middle |
| Channel 39 gives at least 10 good PDUs at 2482 MHz, all with index 39 | Channel 39 works as the others do |
| `ladder_wifi_base_6` keeps 60 % of `ladder_own_83` | The ladder starts at Wi-Fi's entry 6 and the own entries go |
| `no_library` keeps 60 % | scan.c needs no baseband words |
| It does not, but `own_words` does | The registers named by the run go into scan.c, each with this evidence. Nothing of the library stays |
| Neither | Nothing goes into scan.c |
| A coexistence word is idle, and `owner_needed` keeps 60 % | The word goes out of scan.c |

The RSSI byte is taken for dBm if it follows Bluetooth's power reading within
5 dB in every step that has at least 10 good PDUs.

Its answers are in [What a passive scan needs](#what-a-passive-scan-needs)
(`20261222-035013-middle`).

Run 7 is the first with the product's own receiver: [../phy](../phy),
core.c and scan.c from one commit, and a main that only counts. The check
demands that no library is linked, not even the compiler's, and that no
address of the mask ROM occurs. The modem's power domain is switched off first,
so nothing of the installed system can help.

| Part | How |
| --- | --- |
| Scan | 30 s, 100 ms per channel in turn. Per 10 s the number of different advertisers |
| Start and stop | Five times: start, 3 s, stop |
| Slow polls | 5 s with a poll every 2 ms, 5 s with one every 10 ms |

It counts PDU types, missed events, polls that came late, the longest poll that
tuned, and the most PDUs in one poll. Addresses stay in RAM until the 10 s
are over. Only their number leaves the chip.

The rule, written before the run. All must hold:

- Each channel has at least 30 good PDUs, and fewer than 15 % CRC errors.
- After each of the five stops it hears again, at least 10 good PDUs.
- The arbiter's word changes for the scan and is as it was found after each stop.
- The transmit lines read 0 throughout.
- No start or poll fails, no buffer overruns, no PDU names a wrong channel.

What the slow polls hear, miss or overrun is a record, not a condition. The
arbiter and the transmit lines count there too.

**It passed** (`20261222-041727-product`, `[measured]`, code of `190769ae`):

| Part | Good PDUs | CRC errors | Events, all complete |
| --- | --- | --- | --- |
| Scan, 30 s | 217 on 37, 230 on 38, 287 on 39 | 4, 22, 4 | 294 |
| Five starts of 3 s | 65, 69, 77, 78, 76 | 6, 12, 4, 3, 2 | 29 each |
| Poll every 2 ms, 5 s | 129 | 5 | 48 |
| Poll every 10 ms, 5 s | 114 | 10 | 45 |

- No event was missed, no buffer overran, no PDU named a wrong channel. At most
  three PDUs waited in a 2 ms poll and four in a 10 ms poll. The room was not
  busy, so eight buffers are not proven for a busy one.
- The arbiter's word went from `0x00003202` to `0x0C003202` and back each time.
- The transmit lines read 0 throughout.
- The longest poll that ended an event took 961 µs. It has a whole call of
  `phy_tune_mhz` in it, so a cap search takes less than that.
- The receiver stops and starts again without a new `phy_start`.
- Between channels the scan is deaf for about 1 ms in 100.

Run 8 asked whether the core tunes itself. The code was the same, and
[phy_hop_fill](../phy/phy.h) was new. scan.c still had a tuning hook, which did nothing
when the core owned the frequency. Bit 25 of `0x6000E0C4` is then clear.
Every trial listens on 37, 38 and 39 in turn, 100 ms each.

| Trial | Hop memory | Who tunes | Asks |
| --- | --- | --- | --- |
| `soft_1`, 9 s | its own three entries | software, as in run 7 | Is there something to hear? |
| `false_entries`, 3 s | all 85 entries lead to 2441 MHz | the core | Does the core load them? |
| `core_1`, 9 s | filled for 2402 to 2484 MHz in steps of 2 | the core | Does it hear? |
| `receive_2`, `receive_6`, 3 s each | the same | the core, bits 23:20 at 2 and at 6 instead of 4 | Do these bits hold the step for receiving? |
| `transmit_4`, 6 s | the same | the core, bits 19:16 at 4 instead of 2 | Are the others idle in reception? |
| `core_2`, 9 s | the same | the core | Still the same? |
| `soft_2`, 9 s | its own three entries | software | The same air as at the start? |

Before `core_1` the entries are made false again, so none that `libphy` left can
help. In every event the image reads where the module says it is (`0x6000E170`
bits 23:17) and, 30 ms in, the divider, cap and lock flags in the PLL. It
measures how long the module is busy in the first 2 ms of an event. Before
the trials it searches all 85 frequencies one by one and records each
window and its time. At the end, also after a stop,
the memory, the steps and `0x6003509C` get back what they held.

If `core_1` has fewer than 10 good PDUs on any channel, one more trial follows,
`further_9c`: the upper half of `0x6003509C` at `0x0C80`. The library sets it with the
hardware's choice of frequency `[static]` `set_chan_freq_hw_init`. Our PHY
leaves it at 0, because Wi-Fi was deaf with it. The other bits that function
writes stand right already: 24 and 30 of `0x6000E0C4` set, 29 clear.
One channel alone proves nothing: a PLL that nobody moves still stands where
the last search left it.

The rule, written before the run:

| Result | Consequence |
| --- | --- |
| A transmit line not 0, the PHY's hold gone, output lost, a failed start or poll, or fewer than 10 good PDUs on a channel in `soft_1` or `soft_2` | The run decides nothing and is repeated |
| `core_1` and `core_2` each have 60 % of the mean of the two `soft` trials, at least 10 good PDUs on each channel, and the PLL stood locked 2 MHz above the channel in every event | The core tunes itself. The driver leaves the frequency to it |
| `false_entries` has no good PDU, and the PLL stood at 2441 MHz | The core loads this memory, and `core_1` heard through our entries |
| `receive_2` and `receive_6` have no good PDU, and the PLL stood on the channel and 4 MHz above it | Bits 23:20 are the step for receiving |
| `transmit_4` has 60 % of the mean | Bits 19:16 do nothing in reception. That they are the step for transmitting stays `[hypothesis]` |
| `core_1` misses a channel, and a further trial hears at least 5 good PDUs on each | That word is needed. It goes into the driver only after a second run |
| Anything else | Nothing goes into the driver |

The run is also the first in which Bluetooth receives while `phy_start` holds the
transmitter off (`0x60006110` bits 11:10 at 2, `0x6000610C` bits 2 and 4 clear, the MAC's four
address filters off). Run 7 was built before that. scan.c writes none of
these words and runs after `phy_start`, so it does not depend on their order.
The image reads them in every trial. A transmitting driver will have to end the hold, which
is not written.

Interpolation between searched frequencies is allowed later only if, from
2402, 2422, 2442, 2462 and 2482 MHz, every middle between them is met within
one code. One run shows that for one start and one PLL current only, so it
takes more than this run. The windows and times are a record otherwise.

Where the module says it is remains a record too. Its word follows when software
starts it `[measured]`. Whether it does when the core starts it is not known.
If `soft_1` hears nothing, suspect the transmit hold before the air: run 7 heard
the same way without it.

**The core tunes itself** (`20261222-050540-hop`, `[measured]`, code of `bd1f0c16`,
one board, one start). Every line of the rule was met:

| Trial | Good PDUs on 37, 38, 39 | PLL, MHz above the channel |
| --- | --- | --- |
| `soft_1`, 9 s | 62, 105, 77 | 2 |
| `false_entries`, 3 s | 0, 0, 0 | at 2441 MHz on all three |
| `core_1`, 9 s | 65, 82, 86 | 2 |
| `receive_2`, 3 s | 0, 0, 0 | 0 |
| `receive_6`, 3 s | 0, 0, 0 | 4 |
| `transmit_4`, 6 s | 42, 54, 62 | 2 |
| `core_2`, 9 s | 64, 95, 82 | 2 |
| `soft_2`, 9 s | 64, 94, 79 | 2 |

- The core loads our entries, and bits 23:20 of `0x6000E0C4` are the step for receiving.
- Bits 19:16 do nothing in reception. That they are the step for transmitting
  stays `[hypothesis]`.
- `0x6000E170` bits 23:17 stay where software last put them. They do not
  follow the core, so a driver cannot ask the module where it is.
- The module is busy for 962 µs in an event that the core tunes, and not at all
  in one that software tuned. It starts 795 to 801 µs after the poll that
  programmed the event. With bits 19:16 at 4 it was once busy for 1,197 µs.
  A scan with 100 ms per channel does not notice. A connection with a window of
  a few hundred µs could, so run 9 measured whether the receiver is deaf then. It is not.
- Every search took 810 to 856 µs, 85 of 85 at the first try. The fill of 42 entries
  took 35.4 ms.
- Lines between five searched frequencies were at most 1.0 codes off. This was one start
  with PLL current 4, so it allows nothing yet.
- The hold stayed, the transmit lines read 0, no event was missed.

**What it changed in scan.c.** The tuning hook and the 2 MHz are gone, from core.c
too: the core does both. That is 84 bytes less code, and no poll waits
for a cap search any more. The caller calls `phy_hop_fill` once per `phy_start`. A
scan needs only 2404, 2428 and 2482 MHz. `ble_scan_start` refuses while bit 25 of
`0x6000E0C4` is set. That proves that the core owns the channel, not that
the three entries are there: `phy_tune` clears the bit with only its own channel stored.
The module is still busy at every step, but run 9 shows that this costs no reception.

Run 9 prepares the driver for connections: step 3 in
[From the receiver to a connection](#from-the-receiver-to-a-connection). It only receives.
The first part is the product's scan, now without a tuning hook. After it the image programs
its own events: the passive scan that core.c has set up, with another channel, window,
duration and start. `ble_core_quiet()` must accept each before it starts.
A handler on interrupt level 3 notes the cycle count and the status, and nothing else.
All times below are the core's clock, tied to the CPU's cycle count.

| Trial | How | Asks |
| --- | --- | --- |
| `scan`, 9 s | scan.c, 100 ms per channel | Does it hear without the hook? How long is a poll that starts the next event? |
| `clock` | 2,000 readings in 1 s, each with a cycle count | Do both run from one crystal? |
| `awake`, `asleep` | 64 targets each on the core's half-µs timer (`+0x0EC`, `+0x0F0`, bit 11), the CPU spinning or in `waiti` | How long after the target does the handler run? |
| `lead` | 16 events each, kicked 1,000 µs before the start down to 500 µs after it | What lead is enough? What does the core say about a late event? |
| `same`, `hop` | 100 events at 50 places within a half slot | Does it start at the half µs? When is the hop module busy? |
| `window` | 32 events for each value of CS `+26`, 500 to 16,383 and in slots, in events of 50 ms | When does the descriptor for "nothing heard" come? |
| `core_same`, `core_hop`, `half`, 25 s each | Short events back to back. For each PDU the time from the start of the event to its preamble | From when on does it hear? `half` has a window of 2,500 units, to check the unit with real PDUs |
| `soft_same`, 25 s | The same with the PLL tuned by software once | Is it the hop that makes it deaf? |

A mark every 250 ms carries the board's cycle count to the computer, which notes
when it came. USB can only delay a mark, so the least delay of each tenth of the run
counts.

The rule, written before the run. It counts if the transmit lines read 0, the hold stayed,
no packet was reported as sent, nothing was lost, the product's scan has
at least 10 good PDUs on each channel with no event missed, and both clocks stay
within 2 µs over the second. Each answer then stands alone:

| Answer | Condition | Consequence |
| --- | --- | --- |
| Interrupt | All 128 targets arrive, the handler within 10 µs | The driver uses this timer. Otherwise it stays open |
| Lead | The least lead from which on all events ran | `lead` is this plus 50 µs plus the longest time the system holds interrupts off. That time is not measured here |
| Late events | Each one ended, was skipped or gave an error | The driver relies on that. Otherwise it needs a time limit of its own |
| Start | The events end at 1,250 µs after their start, all within 2 µs of each other | Starts are good to the half µs |
| Window | The closing times rise by 1 or 2 µs per unit, within 2 %, from 500 to 5,000 and at each longer one with four quiet events, and the PDUs of `half` end there within 300 µs, with at most 2 before the start | That is the unit, and the start is the window's beginning, not its middle |
| Hearing | The time at which PDUs reach half their later rate, to 0.1 ms | If the core's own tuning costs more than 200 µs, the driver opens every window earlier by that much |
| Clock | An error of at most 10 ppm on the slope | The driver's `ppm` is the greater of 50 and twice the value |

Two limits. This is the format of a scan, 8. Whether a connection, 3, reads the
window in the same way cannot be seen without transmitting. And no flash is written while it
runs, so the longest interrupt delay of the real system stays open.

**Run 9 counts, with START and WINDOW open** (`20261222-053316-timed`, `[measured]`,
code of `825257d5`, one board, one start):

| Answer | Measured |
| --- | --- |
| Interrupt | 128 of 128 targets, awake and in `waiti`. The handler runs 0.10 µs before to 0.33 µs after the target |
| Lead | 155 µs ran 16 of 16, 150 µs 0 of 16. The fetch is set to 150 µs. |
| Late events | At all eleven leads from 150 µs down: no interrupt at all, and the entry in state 1 3 ms after its end. That is not 6, skipped. The core never said that it gave up |
| Hearing | PDUs that begin in the first 0.1 ms after the start: 18 when software tuned, 25 when the core did, 16 when it hopped. The means of all bins are 20, 20 and 17. A deaf time of 0.1 ms would leave none |
| Clock | 11.7 ± 1.6 ppm fast against network time |
| Timestamp | The fine count runs down. The interrupt comes 2.0 to 3.1 µs after a packet's last bit |
| End | 59.1 to 60.2 µs before start + duration, for 292 events on one channel, and up to 54.9 µs before it when the channel changed |

- **The 962 µs of the hop module are not deaf time.** What is bounded is the time
  after the *start* of an event, and only to 0.1 ms. The core tunes before the
  start. Between receiving and sending it applies its step (bits 23:20 against
  19:16 of `0x6000E0C4`) inside T_IFS. No receive-only run can see that. What it
  means for the driver is in [Tuning inside T_IFS](#tuning-inside-t_ifs).
- **A late event is silent.** The driver needs a time limit of its own and has to
  take the entry back. Whether an entry in state 1 can still start later is not
  known, so a driver that transmits must not leave one behind.
- **START stayed open** because the events' ends are 5.3 µs apart, more than
  the 2 µs of the rule. On one channel they are 1.1 µs apart. The end follows
  the start *and* what the core does after the last window, so it was the wrong
  thing to look at.
- **WINDOW stayed open** because none of 256 events counted as quiet. Quiet meant
  exactly one descriptor, for "nothing heard". At the 30 PDUs per second of this
  run about one event of 50 ms in four has none, so some 50 should have
  counted. So such an event leaves no descriptor or more than one if its window
  is shorter than the event. The log did not count them. The time the software
  needs per event falls as the window grows, which speaks for several
  descriptors `[hypothesis]`: the window closes, says so and opens again.
- `half` had a window of 2,500 units in events of 10 ms. PDUs came evenly up to 9.9 ms.
  **In a passive scan the window does not end the listening.** So the second
  half of the rule, that PDUs stop when the window closes, could not be met.

**Run 10** asks the two again, and one thing more. The same product code, writes to the
same registers, only passive scans. For each event it records every
descriptor as nothing heard, good or damaged, and every interrupt with its status. Times
are given for the end and for windows that closed before any PDU, not for PDUs.

| Trial | How | Asks |
| --- | --- | --- |
| `window` | 48 events, at 16,383 units 96, for each of eight values of CS `+26`: 500 to 16,383, and 2 and 8 slots. An event is five windows long at 1 µs per unit | What comes when a window closes, and when? |
| `same`, `hop` | 100 events at 50 places within a half slot, 1,000 units | The first close against the programmed start |
| `late` | 16 times an event kicked 100 µs before its start, then a normal one without a reset | Does the core need a reset after a late kick? |

What differs from the rule of run 9, and why:

- *Quiet* is now said of the first window, not of the event: the first descriptor
  says that nothing was heard. The first close is its interrupt. Later PDUs no longer matter.
- START is read from the first close and no longer from the end. The limit is still
  2 µs, over all places, with and without a change of the channel.
- The end of the PDUs in `half` is replaced, because a scan does not stop listening
  there. In its place the closes for 2 and 8 slots must be 3,750 µs apart, a
  length that does not depend on the unit.

| Answer | Condition | Consequence |
| --- | --- | --- |
| Window | At least four quiet first windows for each value. The median close rises by 1 or 2 µs per unit within 2 % from each value to the next, from 2 to 8 slots by 3,750 µs within 2 %, and lies −10 to 50 µs from start plus field | That is the unit, and the window begins at the start |
| Start | At least 40 closes each in `same` and `hop`, at 20 or more places, all within 2 µs of each other | Starts are good to the half µs |
| Running | The entry's state 0.1 ms after the start of the normal events is never that of a late one | The driver can tell a late event early. Otherwise only its time limit does |
| Late | No status in any of 16 late kicks, and every event after one ends in state 3 | The driver takes the entry back and goes on. Otherwise it resets the core |
| No descriptor at a close | — | Window and start stay open. Only a connection could then show them |

The run counts under the same conditions as run 9. If the first close ends the listening
or the window reaches to both sides of the start, the numbers show it.

**Run 10 stopped and decides nothing** (`20261222-070251-windows`). The 43rd event with 16,383 units did not
end within 3 ms after its time, and the image halted there. 282 events before it had ended.
What the log says and does not say:

- Our count is not the cause, as far as the source and a model of it show: the interrupt log
  holds 32 and events of more than 100 interrupts pass in the model, the time limit is that of the 42
  events before.
- The halt printed neither the entry's state nor the status, so *no end* and *an end that
  never reached us* cannot be told apart.
- None of the 282 events left 8 descriptors, and there are 8 buffers. At 16,383 units an event left
  a mean of 4.7, and 4 to 12 % of them should have filled the ring: 2 to 5 of 43. So
  the lost one was probably the first with all buffers full `[hypothesis]`. Against it: in run 9
  windows that close filled the ring in more than 100 events, and those ended.
- The driver and core.c do not rely on an end. Both reset the core when their own time is over.

**Run 11** asks the same again, and why. Product code, PHY and written registers are those of run 10. An event
without an end no longer stops the run: it is looked at three times (when it is missed, 5 ms later,
and 5 ms after its buffers were given back), then a reset takes it away. Each look reads the entry's
state, descriptors, interrupts, raw status, error and receive pointer. A halt now
prints the transmit lines and all status bits seen.

| Trial | Change against run 10 |
| --- | --- |
| `window` | The two longest events take 27.5 and 37.5 ms instead of 50 and 82.5, so that fewer hear a PDU before the first close. One window of 2 µs per unit still fits |
| `same`, `hop`, `late` | None |
| `closes` | New. 48 events of 50 ms, 500 units: windows that close fill the ring |
| `mixed` | New. 40 events of 250 ms, 16,383 units: both fill it |
| `pdus` | New. 32 events of 400 ms with one window: only PDUs can fill it |

The rules for WINDOW, START, RUNNING and LATE are those of run 10, with every limit. An event without an
end has no part in them. The run counts under the same conditions too, and it must have gone
through all trials. One rule is new:

| Answer | Condition | Consequence |
| --- | --- | --- |
| Ends | At least 40 events that filled all buffers, 10 of them in `pdus`, and 300 that did not | *Every one ended*: run 10 stays unexplained and the time limits stay. *Only full ones did not*: a driver has to keep a buffer free, and its time limit catches the rest. *Others too*: every event needs the limit, and a connection will lose events |
| Later | For each event without an end | The entry's state tells an end that did not reach us from none. An end after buffers came back means that the core waits for one |

**Run 11 counts, with WINDOW open** (`20261222-071912-full`, `[measured]`, product code of
`c387ec38`, one board, one start, passive scans only):

| Answer | Measured |
| --- | --- |
| Ends | Every event ended: 121 with all 8 buffers full, 32 of them by PDUs only, and 631 with room. 14.5 µs after its time at the latest |
| Start | The first close follows the programmed start to 1.08 µs, at 50 places in a half slot and on three channels |
| Running | The entry is in state 2 0.1 ms after the start. A late one is in state 1 |
| Late | 16 of 16: no interrupt, and the next event, kicked in time, does not begin either. Its entry stays in state 0. The core needs a reset |
| Window, bit 15 clear | The first close comes 2.0000 to 2.0002 µs per unit after the start, from 500 to 16,383 units, plus 40.8 µs |
| Window, bit 15 set | Not 625 µs per unit. See below |

Proved, for a scan (FORMAT 8):

- The field of CS `+26` counts 2 µs, and the window begins at the start. The first close alone
  would also fit a window of 4 µs per unit around the start. But the next close follows after
  2 µs per unit + 105 µs, so that is the whole length, and run 9 heard nothing before a start.
- A full ring does not keep an event from ending. The interrupt for a packet or a close still comes: 47 to 49
  interrupts in 50 ms with 8 descriptors, 11 to 21 in 400 ms of PDUs only. So the guess about run 10
  is wrong. Its lost event stays unexplained, and every time limit stays.
- After a late kick only a reset helps. The driver never kicks late, and resets when an event does not begin.

Read from it, not proved:

- The 40.8 µs would fit the 40 µs of preamble and access address: a packet that
  begins at the end of the window still gets its chance `[hypothesis]`.
- That a connection (FORMAT 3) counts 2 µs too. The library writes half of its µs there `[static]`,
  which fits. It fits a window around a centre as well. No receive-only run can tell.

**The form in slots is open.** The rule expected 3,750 µs between 2 and 8 slots and got 9,332.8. That number
means nothing, because the two closes are not of one kind:

- 2 slots: no window closed in the 6.25 ms of the event. The descriptor at 6,188 to 6,189 µs is the one that each
  event leaves 1.4 µs before its end. So the window is longer than 6.1 ms, or it never closes.
- 8 slots: 27 closes at 15.33 to 15.62 ms. Counted from the half slot that holds the start they
  all lie at 15,626.4 to 15,626.9 µs. That is 50 half slots, not 16, and it ignores the
  start within the half slot.
- 50 half slots for 8 is not a factor that also fits 2, which would close at 3.9 ms. One value
  cannot show the rule. scan.c does not depend on it: its window is as
  long as the event, and closing does not end the listening.

What it would take is more values, 1 to 16 slots in events of 50 ms, receive only. The driver
needs the form only for windows above 32.7 ms, so no run is planned.

**What it costs the driver.** It fills the field as if it counted 1 µs, and keeps doing so. Its windows are
then twice as long as asked, if a connection counts like a scan.

- Current: only in an event where the peer is silent. An event that hears a packet does not get longer. With 30 ms between
  events a window is about 0.14 ms, so a silent event listens for 0.14 ms more.
- A second event: no. CS `+32` ends the event, and no event ran more than 14.5 µs over.
- The 100 µs of `BLE_PERIPHERAL_DEAF_US`: untouched. They move the beginning, which is where it was
  asked for. The surplus is all at the end.
- Halving the field would save that and, if a connection counts 1 µs or around a centre, lose the
  later or the earlier half of the window. The evidence does not carry it. The first connection does (step 7).
- One change follows: windows of 16.4 to 32.7 ms used the form in slots. They now use the longest
  value in µs, which was measured at 32.8 ms.

Silence rests on the status bit, the pbus lines and the argument above.
A second radio that watches 2402, 2426 and 2480 MHz would prove it from
outside.

## Peripheral driver

[peripheral.c](../../ble/peripheral.c) advertises and holds one connection, behind
[radio.h](../../ble/radio.h). It exists only with `S3_BLE_TX=1`, in host tests. The model
it runs on, [ble_registers.c](../../tests/ble_registers.c), is made from these notes. **What the notes get
wrong, the model gets wrong too.** Nothing here has been on a board.

| Part | How | Evidence |
| --- | --- | --- |
| Advertising | FORMAT 4, one channel per event, 8 slots. Two transmit descriptors in a circle, ADV_IND and SCAN_RSP | `[static]` |
| Connection | FORMAT 3. The link layer's channel goes in with a hop of 5 undone and a full map, so the core's own step ends on it | `[static]` for the fields, `[hypothesis]` for the result |
| Sending | The PDUs as a list whose end is a finished descriptor. NESN, SN and LASTEMPTY go in before the event and come out after it | `[static]`, `[hypothesis]` that they are current after each event |
| Anchor | The first descriptor's timestamp minus 40 µs. The receive path's delay is not taken off | `[static]` |
| Start | The kick comes at least 175 µs ahead, from the core's half-µs timer | `[measured]`: 155 µs is enough (`20261222-053316-timed`) |
| Late | The clock is read right before the kick. Too late is reported as missed and never given to the core | `[measured]` that the core says nothing about it and then needs a reset |
| Time limit | 2.5 ms after the event's last slot the core is reset. What the peer already has acknowledged stays, and the connection goes on | The need is `[measured]`, the reset in a connection `[hypothesis]` |

### Tuning inside T_IFS

Run 9 bounds the deaf time after a start to its bins of 0.1 ms. That is one constant,
`BLE_PERIPHERAL_DEAF_US` = 100, in the driver, which opens every window earlier by it and
makes it as much longer. The model has its own and refuses each packet that
begins inside it. With 150 µs there no CONNECT_IND is heard and no second packet in an event.

The 962 µs for which the hop module says *busy* were not deaf, so they do not count
against T_IFS. But the run saw only tuning *before* an event. Within T_IFS the core
goes from receiving at +2 MHz to sending on the channel, and back:

- It does this step itself, from bits 23:20 and 19:16 of `0x6000E0C4` and the entries
  2 MHz apart, without software `[static]`, for receiving `[measured]`. Software could
  not do it: a search takes 810 µs.
- If the step should turn out too slow, the notes know one other way: equal
  steps for both directions, which leaves the PLL alone inside an event.
  Then the receiver's 2 MHz have to come from elsewhere, and with a step of 0 or 4 in
  reception it heard nothing (run 8). So this needs work in the PHY, not here.
- Whether the PLL has settled when the first bit goes out shows only with a transmitter
  and a second receiver: step 5 for the frequency, step 6 for the 150 µs.

### What the driver assumes

Each is a switch in the model unless the last column says otherwise.

| Open | The driver | Tested with |
| --- | --- | --- |
| Does CS `+26` count 1 or 2 µs in a connection? In a scan it is 2 `[measured]` | Takes 1, so at 2 its windows are twice as long: more current, nothing lost. Above 16.4 ms it takes the longest value | Both |
| What does CS `+26` mean in slots? | Uses it only above 32.7 ms | No |
| Does an advertising event end after its response window, or last 8 slots? | Waits for the end of the event | Both |
| Is a repeated packet reported? | Follows NESN itself and drops it. If the first packet of an event was not reported, a later one is not taken for the anchor: it comes 460 µs or more after | Both |
| What does the core do with no free buffer? | Has twice as many buffers as the link layer. Expects the acknowledgement in the header to count, as the link layer does | Both. If nothing counts, a flood of requests on a lossy link ends by supervision timeout |
| Does an event end when a packet took the last buffer? In a scan yes `[measured]` | If not, resets the core 2.5 ms after the event's time and goes on. The host's task may sleep meanwhile | Both |
| How does it know that the peer is there while no buffer is free? | LASTEMPTY goes in as 0 and comes back as 1 if the core has answered | Only that it does |
| Does a reset set the core's clock back? | Counts the time of the reset if the clock ran on. Otherwise a running connection is lost after a stall and the next one works | Both |
| Can an entry in state 1 still start late? It keeps the next one from starting `[measured]` | Never leaves one behind | The model calls it an error |
| Does the core count the CCM counters in the control structure? | Reads them back from there | Only that it does |
| Bit 5 of CS `+0` and bit 11 of CS `+2`, which the scan needs or sets | Leaves them 0. What the library sets here was not looked up | No |
| Does bit 25 of `+0x000` end an advertising event at once? | Asks for it and waits for the end | Both |

### What is missing before step 5

- **The PHY's word.** [txpath.c](../../ble/txpath.c) can give it, but has no data. See
  [below](#holding-and-releasing-the-transmitter). The driver asks right before the kick. If
  the power ends in the 175 µs until the start, only the hold on the transmitter stops the packet.
- **The transmit half of the timing**, `+0x080` to `+0x09C`, and the gain in CS `+24`. The
  library's tables are not copied. T_IFS of 150 ± 2 µs depends on them.
- The delay of the receive path. Until it is known every anchor is late by it.
- The longest time that the system holds interrupts off. `latency` is the caller's.

### Holding and releasing the transmitter

Bluetooth uses the path that [phy.md](phy.md#transmit-path) describes for Wi-Fi: the same
gain memory, sequencer and output stage. `phy_tx_open()` fills all 32 transmit
entries with one gain, so it covers Bluetooth's 16 as well. The hold is the same two
fields, FE `0x110` bits 11:10 and `0x10C` bits 2 and 4. None of this has been seen to work for
Bluetooth. What the code takes for granted, and the observation that is missing:

| Taken for granted | Evidence today | Missing observation |
| --- | --- | --- |
| The hold also stops what the Bluetooth core sends | The bits belong to the front end that both share `[static]`; that Bluetooth's packets pass it `[hypothesis]` | An advertising event with the hold on: a second receiver hears nothing, and the power detector and the transmit lines stay at zero |
| Its packets run through the programs of FE `0x0E4` and `0x0E8` | Known for Wi-Fi `[static]`. `0x0E0` to `0x0F4` hold more ranges, and none is known to be Bluetooth's | The transmit lines during one advertising packet, first with a program that sets the PA line to 0, then with the real one |
| The lines can be read at FE `0x120` 8:0 and `0x124` 17:0 | Known for Wi-Fi `[static]`. The receive lines have one 9-bit part for each side and one for the result `[measured]` | All of `0x120` and `0x124` during a packet of each side |
| Its entries are 16 from `0xB0`, digital gain at `0x014` to `0x020` | `[static]` | Change one entry and one byte at a time: only the packets with that TXPWR may change |
| TXPWR in CS `+24` only picks one of the 16 | `[hypothesis]`, a name in public headers | The level with every TXPWR and equal entries: it must stay the same |
| `bt_bb_v2_tx_set`'s words may stay as a reset leaves them | We left them out on purpose, `0x60011008` bits 22:17, `0x6001100C`, `0x60011018` | Whether a second receiver decodes a packet without them, and their reset values |
| A reset by bits 3 and 9 to 13 of `0x60026018` ends a packet in flight | The bits `[header]`, the effect `[hypothesis]` | A long packet, the reset in its middle, and a receiver that sees the carrier end |
| The same reset puts FE `0x110` and `0x10C` back, so it **lifts the hold** | Known from the model only: tests/test_phy.c gives them their reset values, `0x50` and `0x7fff9fff`, at bits 0, 1, 3, 4, 9, 11 and 13 `[hypothesis]` | Hold, pulse one bit at a time, read both words |
| Wi-Fi's MAC stays silent while the transmitter is on automatic | `phy_start` closes its address filters and board.c its receiver, both read back | A probe request to our address while only Bluetooth runs: no acknowledgement |

Until that is read, the code takes the worse case. `phy_start` is the only place that ends
the reset, and it writes the hold first, as soon as the clocks are open again. It writes it once
more, and reads it back, before the baseband runs. `s3_ble_silence()` sets the reset and leaves it
set, so there the lifted hold does not matter: the core cannot send. Whoever ends this reset anywhere
else has to hold first as well.

Power needs evidence of its own. Wi-Fi's does not count: another modulation with a
constant envelope, another baseband, and channels that reach 2402 and 2480 MHz, past Wi-Fi's.

## Open questions

| Rank | Question | Why it matters |
| --- | --- | --- |
| Q1 | Answered in part: the core is RivieraWaves between 4.2 and 5.x and the public headers match by block (see [Verdict](#verdict)). Open: which bits of RWBLECNTL and RADIOTXRXTIM follow which generation on the S3. | Decides how far the headers can be trusted |
| Q2 | Answered from the library, see [Answers](#answers-for-the-link-layer). To be confirmed by the first reception | Needed for milestone 1 |
| Q3 | Minimal baseband/AGC/PHY writes for BLE RX after shared PHY init. Known: answered for reception, see [What a passive scan needs](#what-a-passive-scan-needs). Open: what sensitivity it costs to leave the library's other words out | RX sensitivity; overlaps Wi-Fi PHY work |
| Q5 | Answered: CH_IDX takes the channel index, the core maps it to an RF channel (answer 12) | Channel selection |
| Q6 | Confirm that the core resolves addresses from the list at `+0x170` and filters with the list at `+0x130`; what the second list at `+0x138/+0x13C` is | Privacy and filtering, stage 3 |
| Q7 | Meaning of status bits 21 and 22 and of ERRORTYPESTAT bits 17, 21, 22 on the S3; what `+0x2CC`, `+0x2DC`, `+0x2D8` and `+0x38C` hold | ISR correctness |
| Q8 | What `0x60042000` does and whether the core runs without it configured | Power-on order |
| Q9 | TX power index format in the CS (TXPWR 7:0 of TXRXCNTL in the headers) | Stage 2 |

Q4 is resolved: EM segment 0 holds the exchange table at `0x000`, the
frequency table at `0x100` and the AES operands at `0x128/0x138`. The
80-byte table writer at offset 0 is not called `[static]`.
