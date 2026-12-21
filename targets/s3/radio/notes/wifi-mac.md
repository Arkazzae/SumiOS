# ESP32-S3 Wi-Fi MAC: register map and bring-up notes

Status: static analysis only. Nothing here has been measured on a board.
All addresses are ESP32-S3 physical addresses. "Word" means 32 bits.

## Evidence tags and sources

| Tag | Meaning |
| --- | --- |
| `[header]` | Open ESP-IDF v6.1.1 header or C file |
| `[static]` | Disassembly of `libpp.a`, `libnet80211.a` or `libphy.a` for esp32s3 (v6.1.1) |
| `[external]` | esp32-open-mac, arXiv 2501.17684, Espressif docs |
| `[hypothesis]` | Our inference, to be confirmed on hardware |
| `[device]` | Seen on an ESP32-S3 board from a RAM image, 2026-12-21 |

Method. Every object in `libpp.a`, `libnet80211.a`, `libcore.a` and `libphy.a`
was disassembled with `xtensa-esp32s3-elf-objdump -dr`. A script tracked
`l32r` literals in `0x6000_0000`..`0x600F_FFFF` through `addi`/`mov` to
the following `l32i`/`s32i`, giving address → function → read/write. A second
pass found bases stored shifted (`v<<2`, `v<<3`). The same scan of the ESP32
`libpp.a` gives a per-function ESP32 ↔ S3 offset comparison. The scripts live
in the lab tree (`radio-lab/tools/mmio_scan.py`, `fn.sh`) and stay out of the repository.

Function names in this note are the names in the objects. They name the
hardware operation and are not an API we copy.

## 1. Location

| Block | Range | What | Evidence |
| --- | --- | --- | --- |
| MAC core | `0x60033000`..`0x600332AF` | Address and BSSID filters, RX DMA, RX policy, promiscuous, BA sessions | `[static]` `wdev_mac_reg_store` saves 172 words from `0x60033000` |
| MAC rate / ACK | `0x60033400`..`0x6003344F` | Auto-ACK rates, low-rate enable | `[static]` saves 20 words |
| MAC crypto control | `0x60033800`..`0x60033843` | Cipher enable, key-valid bitmap | `[static]` saves 17 words |
| MAC control / IRQ / TX queues | `0x60033C00`..`0x60033DAB` | Interrupt enable/status/clear, power state, TXQ state, per-queue TX config | `[static]` saves 107 words |
| TX PLCP per queue | `0x60034000`..`0x600343F7` | PLCP, HT-SIG, duration, TXOP per queue | `[static]` saves 254 words |
| Key table | `0x60034400`..`0x600347E7` | 25 key entries × 10 words | `[static]` saves 250 words |
| TSF / timers / PWR IRQ | `0x60035000`..`0x6003512B` | µs counter, 4 TSF units, TBTT, timers, RNG, power interrupt | `[static]` `hal_tsf.o`, `hal_mac.o`; not in the save list |

- The region `0x60033000`..`0x60035FFF` is absent from `soc/esp32s3/register/soc/reg_base.h` (gap between UART2 `0x6002E000` and USB Serial/JTAG `0x60038000`). `[header]`
- The ESP32 uses the same block at `0x3FF73000`..`0x3FF75FFF`, i.e. `0x3FF40000 + 0x33000`. `[external]` arXiv 2501.17684 §4; `[static]` ESP32 `libpp.a`.
- The ESP32-C3 uses `0x60033000`..`0x60035FFF`. `[external]` arXiv 2501.17684 §4.
- Save/restore: `wdev_mac_sleep` → `wdev_mac_reg_store` copies the six ranges above to RAM through `wdev_bank_store` → `ets_backup_dma_copy`; `wdev_mac_wakeup` reloads them. The MAC loses register state in its sleep or power-down state. `[static]` `wdev.o`
- The `0x60035xxx` block is not saved. `[static]` Probably it sits in a domain that keeps running or is reprogrammed on wake. `[hypothesis]`
- Other blocks used by `libpp`: NRX `0x6001C860`, `0x6001C87C` (`hal_mac_is_low_rate_enabled`), BB `0x6001D04C` (`bb_intr_handl`). These belong to the PHY notes. `[static]`

### ROM and library copies

- `esp32s3.rom.ld` group `rom_pp` lists 107 function symbols. 102 also exist in `libpp.a`, including `wdev_mac_reg_store`, `wdev_mac_sleep`, `wdev_mac_wakeup`, `mac_tx_set_plcp0`, `mac_tx_set_plcp2`, `mac_tx_set_duration`, `hal_mac_is_dma_enable`, `lmacRxDone`, `lmacProcessRxSucData`. ROM-only: `config_is_cache_tx_buf_enabled`, `ebuf_list_remove`, `esp_pp_rom_version_get`, `pp_wdev_funcs`, `rcampduuprate`. `[static]` `nm`; ROM ld
- The S3 build adds `esp32s3.rom.ld` as a linker script with plain assignments (not `PROVIDE`). The ROM address may then win over the library copy for those 102 symbols. `[header]` `esp_rom/CMakeLists.txt`; `[hypothesis]` for which copy runs.
- All evidence in this note comes from the `libpp.a` copies. The hardware is the same either way, but ROM code could use other registers. ROM-only functions were not inspected.

## 2. Power, clocks and reset

Order used by ESP-IDF on `esp_wifi_start` (`wifi_start_process` → `wifi_hw_start` in `ieee80211_ioctl.o`). OSI offsets resolved against `esp_private/wifi_os_adapter.h`. `[static]` `[header]`

| # | Step | Registers | Evidence |
| --- | --- | --- | --- |
| 1 | `_wifi_pm_sleep_lock_acquire` (OSI +200) | none (software) | `[static]` |
| 2 | `_wifi_clock_enable` (OSI +248) → `wifi_module_enable` → `periph_ll_wifi_module_enable_clk_clear_rst` | sets `SYSTEM_WIFI_CLK_WIFI_EN_M` in SYSCON `WIFI_CLK_EN` `0x60026014`. **On S3 this mask is 0**, so the step writes nothing. | `[header]` `esp_hal_clock/esp32s3/include/hal/clk_gate_ll.h`, `soc/esp32s3/register/soc/syscon_reg.h` |
| 3 | `_wifi_rtc_disable_iso` (OSI +260) → `esp_mac_bb_power_up` → `esp_wifi_bt_power_domain_on` | clear `RTC_CNTL_WIFI_FORCE_PD` (bit 17) in `RTC_CNTL_DIG_PWC_REG` `0x60008090`; wait 10 µs; set common clocks `0x78078F` in `0x60026014`; pulse `MODEM_RESET_FIELD_WHEN_PU` = `0x2A1F` (bits 0–4, 9, 11, 13) in SYSCON `WIFI_RST_EN` `0x60026018`; clear `RTC_CNTL_WIFI_FORCE_ISO` (bit 28) in `RTC_CNTL_DIG_ISO_REG` `0x60008094`; drop the common clock reference. Only with `CONFIG_MAC_BB_PD`. | `[header]` `esp_phy/src/phy_init.c` 427–452, `esp_wifi/esp32s3/esp_adapter.c` 390, `rtc_cntl_reg.h` |
| 4 | `_phy_enable` (OSI +212) → `esp_phy_enable(PHY_MODEM_WIFI)` | `wifi_bt_common_module_enable` (`0x78078F` in `0x60026014`), `phy_module_enable` (PHY bit `0x400000`, RNG bit 15), then `esp_phy_load_cal_and_init`, which is PHY blob work (out of scope here) | `[header]` `phy_init.c` 282+, `periph_ctrl.c` |
| 5 | `_coex_enable` (OSI +392) | coexistence, not needed for Wi-Fi-only RX | `[static]` |
| 6 | `wifi_reset_mac` | OSI +244 `_wifi_reset_mac` → `periph_module_reset(PERIPH_WIFI_MODULE)` pulses `SYSTEM_WIFIMAC_RST` (bit 2) in `0x60026018`; then clears RX enable bit 31 of `0x60033084` | `[header]` adapter 378; `[static]` |
| 7 | `ic_mac_init` → `hal_mac_init` | `0x60033CA0 &= ~(0x1000 \| (mask & 0x00FF0000))`, mask from `pm_get_tx_blocks_retention_mask`. Leaves the MAC's own sleep state. C3 paper: `&= 0xFF00EFFF` moves sleep → standby. | `[static]` `hal_mac.o`; `[external]` arXiv §3.2 |
| 8 | `chm_init` | channel manager; reaches the PHY channel code | `[static]` |
| 9 | `ic_set_interrupt_handler` | `hal_init` (MAC register init, §2.1), then route sources 2 (`WIFI_PWR`) and 0 (`WIFI_MAC`) to CPU interrupt 0 at priority 1, attach `wDev_ProcessFiq`, enable CPU interrupt 0 | `[static]` `if_hwctrl.o` |
| 10 | `chip_enable` | `wifi_set_rx_policy`, `ic_enable_rx` → `0x60033084 \|= 1<<31` | `[static]` |

Facts and gaps:

- `SYSTEM_WIFI_CLK_WIFI_BT_COMMON_M` = `0x78078F` = bits 0–3, 7–10, 19–22. Which bit gates the MAC alone is not documented. `[header]` / `[hypothesis]`
- `SYSTEM_WIFI_CLK_EN` default mask is `0x00FB9FCF`. `[header]`
- `SOC_PM_MODEM_PD_BY_SW = 1`, `SOC_PM_SUPPORT_MODEM_PD = 1`, `SOC_PM_MODEM_RETENTION_BY_BACKUPDMA = 1`. `[header]` `soc_caps.h`
- If `CONFIG_MAC_BB_PD` is off, IDF never clears `WIFI_FORCE_PD`. The domain is then on through the RTC defaults. `[hypothesis]` Read `0x60008090` and `0x60008094` on hardware to confirm.

### 2.1 `hal_init` register sequence

Order as executed. `[static]` `hal_mac.o: hal_init` and callees. Values are register settings and are quoted as facts about the sequence.

| # | Action | Notes |
| --- | --- | --- |
| 1 | `0x60033D14 \|= 2`, poll until bit 0 = 1 | reset/ready handshake. Meaning unknown. |
| 2 | `0x60033C34 = 0` | interrupt enable off |
| 3 | `0x60033C40 = 0xFFFFFFFF` | clear all pending |
| 4 | `mac_txrx_init` | ~40 RMW writes over `0x60033084`, `0x600330D8..E4`, `0x60033100..118`, `0x600332B8`, `0x60033C10..C18`, `0x60033C54`, `0x60033C6C..C94`; clears RX enable |
| 5 | for i in 0..3: `0x600330D8+4i \|= 5; &= ~0x900`; `hal_mac_rx_set_policy(i, …)` | per-interface RX policy |
| 6 | `mac_rxbuf_init` | `0x60033C5C[19:0] = 0x1F<<15`; `0x60033C60[19:0] = 0x21<<14`; `0x60033C64[29:22] = 0xFF` (DMA address high bits, §3.1); `0x60033080[7:0] = 0`; `0x60033088 = ` first RX descriptor |
| 7 | `mac_last_rxbuf_init` | constant block in `0x6003311C..0x6003316C` (~19 words). Values look like ethertypes and UDP ports (ARP, EAPOL, IPv4, DHCP), so it likely classifies frames allowed into a reserved last RX buffer. **Not transcribed. Needs a decision.** |
| 8 | `hal_mac_rate_autoack_init`, `hal_mac_disable_low_rate` | `0x6003340C`, `0x60033418`; `0x60033404..414` |
| 9 | `hal_crypto_init`, `hal_attenna_init` | `0x60033800..810`, `0x60033840`; `0x600332A8`, `0x60034314` |
| 10 | `0x60033C34 = 0x19A879E0` | interrupt enable: bits 5–8, 11–14, 19, 21, 23, 24, 27, 28 |
| 11 | `0x60033C6C \|= 1<<28`; `0x6003309C`: `[7:0]=1`, `[15:8]=2`, bit 20 set | CSI and misc |
| 12 | `hal_timer_update_by_rtc`, `hal_coex_pti_init`, PTI setters | `0x60035058`, `0x60035084..094`: coexistence priorities |

## 3. RX path

### 3.1 Descriptor

The RX descriptor is the common `lldesc_t` layout. `[header]` `esp_rom/include/esp_rom_lldesc.h`; `[static]` `wDev_AppendRxBlocks`

| Word | Bits | Field | Set by |
| --- | --- | --- | --- |
| 0 | [11:0] | `size`: buffer bytes | software |
| 0 | [23:12] | `length`: received bytes; software resets it to `size` | hardware / software |
| 0 | [28:24] | `offset` | — |
| 0 | 29 | `sosf`: cleared on hand-back | — |
| 0 | 30 | `eof`: cleared on hand-back | hardware |
| 0 | 31 | `owner`: 1 = hardware | software sets, hardware clears `[hypothesis]` |
| 1 | — | buffer pointer | software |
| 2 | — | next descriptor, NULL at the tail | software |

- On hand-back, software writes the canary `0xDEADBEEF` at `buf[0]` and at `buf+size`. `[static]`
- The buffer size used by esp32-open-mac is 1600 bytes with 10 buffers. `[external]` esp32-open-mac `main/hardware.c`
- **DMA address window.** `mac_rxbuf_init` sets `0x60033C64[29:22] = 0xFF`. `hal_mac_rx_get_last_dscr` returns `(0x60033090) | (0x60033C64 & 0xFFF00000)`, and TX `mac_tx_set_plcp0` keeps only bits [19:0] of the descriptor address. Descriptors and probably buffers must therefore sit in `0x3FC00000`..`0x3FCFFFFF`. `[static]` / `[hypothesis]` The native DRAM `0x3FCA0000`.. (`targets/s3/ram.ld`) is inside that window.

### 3.2 Ring registers

| Address | Bits | Meaning | Evidence |
| --- | --- | --- | --- |
| `0x60033080` | [7:0] | cleared at init | `[static]` `mac_rxbuf_init` |
| `0x60033084` | 31 | RX enable | `[static]` `hal_mac_rx_enable`, `ic_enable_rx`; `[external]` C3 paper "MS bit enables or disables Rx" |
| `0x60033084` | 0 | descriptor reload request: software sets it, hardware clears it when the new links are taken | `[static]` `hal_mac_rx_set_dscr_reload`, `hal_mac_rx_is_dscr_reload`; `[external]` open-mac "update_rx_chain" |
| `0x60033088` | 31:0 | RX descriptor base (write) | `[static]` `hal_mac_rx_set_base`, `hal_enable_mac` |
| `0x6003308C` | — | hardware's next descriptor (read) | `[static]` `hal_mac_rx_read_rxdscrnext` |
| `0x60033090` | [19:0] | hardware's last descriptor, low 20 bits | `[static]` `hal_mac_rx_get_last_dscr` |
| `0x60033094`, `0x60033098` | — | read only for ring diagnostics | `[static]` `wdev_record_rx_linked_list` |
| `0x600330A8` | [7:0] | RX end state | `[static]` `hal_mac_rx_get_end_state` |
| `0x60033314..31C`, `0x60033D50..D54` | — | RX end info, diagnostic | `[static]` `hal_mac_rx_get_end_info` |

Hand-back sequence (`wDev_AppendRxBlocks`). `[static]`

1. For each returned descriptor: set owner, clear `eof` and `sosf`, set `length = size`, and write both canaries.
2. If the ring is empty, write the chain head to `0x60033088` and stop.
3. Otherwise link the old tail's `next` to the new chain.
4. Set `0x60033084` bit 0, then poll until it clears. IDF polls up to 100 001 times, then dumps the ring. The C3 paper notes about 800 ns. `[external]`
5. If `0x6003308C` reads 0 (hardware has run out), write the new chain to `0x60033088` again.

### 3.3 RX metadata

Each RX buffer starts with a 48-byte header. The 802.11 frame starts at offset 48. `[header]` `esp_wifi/include/local/esp_wifi_types_native.h` (`wifi_pkt_rx_ctrl_t`, S3 branch); `[static]` RX code reads `buf+44` with `extui 0,12` and the frame control at `buf+48` (`wDev_ProcessRxSucData`, `wDev_IndicateFrame`, `wDev_SnifferRxData`).

| Offset | Bits | Field |
| --- | --- | --- |
| 0 | [7:0] | RSSI, signed dBm |
| 0 | [12:8] | legacy rate code |
| 0 | [15:14] | sig_mode: 0 = 11b/g, 1 = HT, 3 = VHT |
| 4 | [6:0] | MCS |
| 4 | 7 | CWB: 0 = 20 MHz, 1 = 40 MHz |
| 4 | 24–31 | smoothing, not_sounding, aggregation, STBC [29:28], FEC, SGI |
| 8 | [15:8] | A-MPDU count |
| 8 | [19:16] | primary channel |
| 8 | [23:20] | secondary channel |
| 12 | 32 | timestamp, µs |
| 20 | [7:0] | noise floor, signed dBm |
| 28 | 31 | antenna |
| 44 | [11:0] | sig_len, including FCS |
| 44 | [31:24] | rx_state: 0 = OK |

- Software modifies word 11 (offset 44) before delivery. `[static]` `wDev_ProcessRxSucData` load/store at +44
- Which fields the hardware writes and which software fills (channel, timestamp, noise floor) is open. `wDev_SetCurChannel` writes only RAM (`wDevCtrl`), so the channel field probably comes from PHY/MAC hardware state or from software after the fact. `[hypothesis]`

### 3.4 Filters

| Address | Content | Evidence |
| --- | --- | --- |
| `0x60033000 + 8i` (i = 0..3) | BSSID i, bytes 0–3 | `[static]` `hal_mac_set_bssid` |
| `0x60033004 + 8i` | [15:0] BSSID bytes 4–5; upper bits kept | same |
| `0x60033020 + 8i` | BSSID mask, low (written `0xFFFFFFFF`) | same |
| `0x60033024 + 8i` | [15:0] mask high (`0xFFFF`); bit 16 = BSSID filter enable | same; `hal_mac_rx_set_policy`, `hal_mac_clr_bssid` |
| `0x60033040 + 8i` | own address i, bytes 0–3 | `[static]` `hal_mac_set_addr` (base stored as `0x0C006608 << 3`) |
| `0x60033044 + 8i` | [15:0] own address bytes 4–5 | same |
| `0x60033060 + 8i` | address mask low | same |
| `0x60033064 + 8i` | [15:0] mask high; bit 16 = address filter enable, and with it hardware ACK for matching RA | `[static]`; `[external]` open-mac `WIFI_MAC_ADDR_ACK_ENABLE_SLOT_0`, blog 0008 |
| `0x600330D8 + 4i` | per-interface RX policy: `0x110` set while scanning, cleared otherwise; init `\|= 5`, `\|= 0x60`, `&= ~0x900` | `[static]` `hal_mac_rx_set_policy` (base `0x1800CC36 << 2`), `mac_txrx_init`, `hal_init` |
| `0x600330E4` | sniffer: enable sets bit 15 and bits 5–7, clears bits 0–3; disable is the reverse | `[static]` `hal_sniffer_enable` / `_disable` |
| `0x600330E8` | beacon dump enable | `[static]` `hal_enable_sta_dump_beacon` |
| `0x600330F4`, `0x600330F8` | promiscuous "misc packet" type masks | `[static]` `hal_sniffer_set_promis_misc_pkt` |
| `0x60033100`, `0x60033104`, `0x6003310C` | promiscuous frame-type masks; low 16 bits cleared at init; disable writes `0x05000000` | `[static]` `hal_sniffer_rx_set_promis`, `mac_txrx_init` |
| `0x600330A0`, `0x60033004` | STA beacon filter | `[static]` `hal_enable_sta_beacon_filter`, `hal_set_sta_beacon_filter` |

- Matching rule: accept when `RA & mask == addr & mask`. Two banks of RA and BSSID filters on the ESP32. `[external]` blog 0008
- On the S3, `hal_mac_rx_set_policy` caps i at 3 and `hal_init` loops over 4 policy slots. `[static]`
- `esp_wifi_set_promiscuous_filter` only stores the mask in RAM (`wdev_set_promis_filter` → `wDevCtrl+0x34`) and calls `wdev_set_promis_misc_pkt`. Data/management/control selection is done largely in software. `[static]`
- ESP32 and S3 use the same offsets for 0x000–0x07C, 0x084–0x098, 0x09C and 0x0E4. `[static]` ESP32/S3 comparison, §9

### 3.5 RX interrupt

- RX success is bits 14 and 24 of `0x60033C3C`. `wDev_ProcessFiq` calls `lmacProcessRxSucData`, which only posts to the pp task. `[static]`
- On the ESP32, open-mac uses mask `0x1000024` (bits 2, 5, 24). `[external]`
- `hal_sniffer_rx_set_promis(0, en)` toggles enable bit 2 in `0x60033C34`, but `wDev_ProcessFiq` never tests bit 2. `[static]` Open question.

## 4. TX path

### 4.1 Per-queue registers

q = hardware queue index. `lmacInit` sets up five ACs. `[static]`

| Address | Bits | Meaning | Evidence |
| --- | --- | --- | --- |
| `0x60033D08 − 8q` (PLCP0) | [19:0] | TX descriptor address, low 20 bits | `[static]` `mac_tx_set_plcp0` (base `0x0C0067A1 << 3`) |
| | 21 | always set | same |
| | 22 | set only for A-MPDU | `mac_tx_set_txop_q` |
| | [26:24] | expected response: 0 none, 1 ACK, 2 and 3 block-ack cases (§4.5) | `mac_tx_set_plcp0` `[static]`; names `[hypothesis]` |
| | 27, 28 | send RTS first; bit 28 probably CTS-to-self. Both stay 0 | `mac_tx_set_plcp0`, `lmacTxFrame` `[static]` / `[hypothesis]` |
| | 30 | queue valid | `hal_mac_is_txq_valid`, `hal_mac_set_txq_invalid` |
| | 31 | queue enable = start TX | `hal_mac_txq_enable` sets bits 30 and 31; `hal_mac_txq_disable` clears both; `hal_mac_is_txq_enabled` reads 31 |
| `0x60033D04 − 8q` (TX config) | [11:0] | remaining lifetime in units of 1024 µs, not the ACK timeout (§4.5) | `[static]` `hal_mac_tx_config_timeout`, `lmacSetTxFrame` |
| | [21:12] | backoff slot count | `hal_mac_tx_config_edca` |
| | [27:24] | AIFSN. `lmacInit` loads the 802.11 defaults 2, 2, 3, 7 | same |
| | [31:28] | coexistence priority | `hal_set_tx_pti` |
| `0x600342F8 − 76q` | [11:0] | PLCP1: frame length with the 4-byte FCS | `[static]` `mac_tx_set_plcp1`, `ppProcTxSecFrame` |
| | [16:12] | rate code, as in `wifi_phy_rate_t` | `mac_tx_set_plcp1`; codes `[header]` |
| | [24:17] | key selection: slot in the low bits, `0xC0` for a frame encrypted in software (§8) | `mac_tx_set_plcp1`, `ieee80211_ccmp_encrypt` |
| | 25 | HT frame | `mac_tx_set_plcp1` |
| `0x600342FC − 76q` | 0 | interface | `mac_tx_set_plcp1` |
| | [31:4] | coexistence priorities | `hal_set_tx_pti` |
| `0x60034300 − 76q`, `0x60034310 − 76q` | — | HT-SIG words | `mac_tx_set_htsig` |
| `0x60034310 − 76q` | [18:0], [23:22], [30:28] | non-HT frames too: length, 1, low three bits of the rate code | `mac_tx_set_htsig` |
| `0x60034314 − 76q` | 5 | set once at init. ESP-IDF leaves 1 and the reset value is 0 | `[static]` `hal_attenna_init`; `[device]` |
| | [23:22] | 1 for a single frame | `mac_tx_set_htsig` |
| | [13:6] | a rate code: the frame's own for DSSS and CCK, 11 (6 Mbps) for OFDM. Probably the rate of a protection frame | `[static]` `mac_tx_set_plcp1`; purpose `[hypothesis]` |
| | 4, [27:24] and others | antenna, TXOP, PLCP2 | `mac_tx_set_plcp2`, `mac_tx_set_txop_q`, `hal_attenna_init` |
| `0x60034318 − 76q` | [15:0], [31:16] | duration, written by software from the frame's own Duration field | `[static]` `mac_tx_set_duration` |
| `0x60034320 − 76q` | [15:12], [7:0], [23:16] | result of the last frame, error code, signal of the ACK (§4.5) | `[static]` `hal_mac_get_txq_pmd`, `lmacProcessTxComplete` |
| `0x60034320 − 76q` and following | — | PMD / CBW40 status, block-ack result | `[static]` `hal_mac_get_txq_pmd`, `hal_mac_tx_is_cbw40`, `hal_mac_tx_get_blockack` |

- The PLCP1 group has a stride of −76 bytes (19 words) on the S3. The ESP32 stride is −60 bytes (−0xF words). `[static]` `mull` by −76; `[external]` open-mac `OS -0xf`

### 4.2 Queue state

| Address | Bits | Meaning | Evidence |
| --- | --- | --- | --- |
| `0x60033CA8` | [10:0] | state "type 0" | `[static]` `hal_mac_get_txq_state(0)` |
| `0x60033CA8` | [23:16] | state "type 1" | `hal_mac_get_txq_state(1)` |
| `0x60033CB0` | [3:0] | state "type 2" = TX done bitmap; `lmacProcessTxComplete` reads it first and walks the set bits | `hal_mac_get_txq_state(2)`; matches open-mac `TXQ_GET_STATE_COMPLETE` `0x3FF73CC8` |
| `0x60033CA4` | [10:0], [23:16] | clear for types 0/1 (write the bits) | `hal_mac_clr_txq_state` |
| `0x60033CAC` | — | clear for type 2 (OR-write) | same; `[external]` C3 paper "Clear Tx slot" |

Type 0 is the collision bitmap and type 1 the timeout bitmap. Interrupt
bit 8 leads to the first and bit 19 to the second. `[static]`
`lmacProcessCollisions_task`, `lmacProcessTxTimeout`. The bit number is
the queue number q. `[static]` The esp-wifi-hal project reads the same
three outcomes on the ESP32 and ESP32-S2. `[external]`
github.com/esp32-open-mac/esp-wifi-hal

### 4.3 Start and completion

The esp32-open-mac sequence for the ESP32 (`transmit_80211_frame`) is: fill the descriptor (owner = 1, length, size = length + 32); `TX_CONFIG |= 0xA`; `PLCP0 = (desc & 0xFFFFF) | 0x00600000`; PLCP1 = `0x10000000 | len | rate<<12 | ht<<25 | key<<17`; PLCP2 = `0x20`; duration = 0; `TX_CONFIG |= 0x02003000`; finally `PLCP0 |= 0xC0000000`. Completion is interrupt bit 7. `[external]`

IDF on the S3 (`lmacTxFrame`):

1. `lmacSetTxFrame` sets the timeout and PPDU fields.
2. Software draws a random backoff with `hal_random` and calls `hal_mac_tx_config_edca`.
3. `hal_mac_txq_enable` starts the queue.

`[static]` Callee lists of `lmacTxFrame` and `lmacSetTxFrame`

### 4.4 Hardware and software split

| Function | Side | Evidence |
| --- | --- | --- |
| ACK reply to a matching unicast RA | hardware: filter enable bit 16; ACK rates set by `hal_mac_rate_autoack_init` | `[static]`; `[external]` blog 0008 |
| ACK wait and timeout | hardware; reported as result 5 with the done bit (§4.5). The register that holds the ACK timeout is not known | `[static]` / open |
| CCA / carrier sense | hardware; threshold in `0x60033C50` (`hal_mac_tx_set_cca`) | `[static]` |
| Random backoff value | software (`hal_random` in `lmacTxFrame`); hardware counts it down | `[static]` / `[hypothesis]` |
| Retries | software: `lmacProcessAckTimeout`/`lmacProcessCollision` → `lmacProcessShortRetryFail`/`LongRetryFail` → `lmacRetryTxFrame` → `lmacTxFrame`; limits from `lmacReachShortLimit`/`LongLimit`, `rcReachRetryLimit` | `[static]` |
| Duration field / NAV value | software writes the duration register | `[static]` `mac_tx_set_duration` |
| RTS/CTS | protocol in software (`lmacProcessTxRtsError`, `lmacProcessCtsTimeout`); CTS frame timing in hardware | `[static]` / `[hypothesis]` |
| TSF count, TBTT and timer events | hardware (§6) | `[static]` |
| Beacon TSF update | software calls `hal_set_sta_tsf` and related setters | `[static]` |

### 4.5 Facts for a transmit driver

**Order.** For each attempt ESP-IDF writes, in this order: the lifetime
in TX config; PLCP0 without bits 30 and 31; PLCP1 and the interface word;
the antenna bit; the duration; the HT-SIG group; the TXOP fields; the
coexistence priorities; AIFSN and backoff. Bits 30 and 31 of PLCP0 come
last. Writing PLCP0 without them also takes the previous frame out of
the queue. `[static]` `lmacSetTxFrame`, `hal_mac_tx_set_ppdu`, `lmacTxFrame`

**Descriptor.** The layout is the one in §3.1. Owner and `eof` are set
and `sosf` is clear. The length field counts 4 more bytes than the
frame, for the FCS that the hardware appends. `[static]`
`ieee80211_output_raw_process`, `ppProcTxSecFrame`. The driver keeps four
zero bytes after the frame, because it is not proven that the hardware
does not read them.

**Response.** Software marks a frame whose address 1 is a group address
and then leaves PLCP0 [26:24] at 0. An ordinary unicast frame gets 1.
`[static]` `ppTxProtoProc`, `mac_tx_set_plcp0`

**Lifetime.** TX config [11:0] takes what is left of the frame's
lifetime, shifted right by 10 from microseconds, about one second for a
new data frame. If this were the ACK wait, each lost ACK would cost a
second. When it runs out, the timeout state is set. `[static]`
`lmacSetTxFrame`. A test program of esp-wifi-hal says in a comment that
this field configures the ACK timeout on the ESP32. `[external]`
`examples/src/bin/ack_timeout_test_tx.rs`. The two do not agree. The
driver does not depend on either: it keeps a deadline of its own.

**ACK timeout.** Three neighbouring words, `0x60033C10`, `C14` and `C18`,
get `0xF0` in bits [11:0] at init, which the receive driver already
writes. They may be the waits for CTS, ACK and block ack. `[hypothesis]`

**Completion.** Read the done bitmap `0x60033CB0`, then the result word of
that queue, then write the bit to `0x60033CAC`. `[static]`
`lmacProcessTxComplete`. Result field [15:12]:

| Value | Meaning |
| --- | --- |
| 0 | sent, and acknowledged if an ACK was expected |
| 1 | RTS failed; the error code tells how |
| 2 | no CTS |
| 3, 6 and up | not used by ESP-IDF, which stops on them |
| 4 | transmit error; the error code tells how |
| 5 | no ACK |

Error code for result 4: 0 is handled like a missing CTS, 1 and 3 to 5
like a collision, `0xC0` is a bad key selection and ends the frame, and
the rest are handled like a missing ACK. `[static]` `lmacProcessTxError`

**Collision.** Clear bits 30 and 31 of PLCP0, write the bit to
`0x60033CA4` [10:0], then try again with a larger window. `[static]`
What raises it with only one queue in use is not known.

**Taking a frame back.** Used for a timeout and for a forced stop.
`[static]` `lmacDisableTransmit`, `lmacStopTransmit`

1. Set `0x60033C50` [31:30] to 3, probably "medium always busy"
   `[hypothesis]`. Wait 16 µs.
2. Read PLCP0 bit 30, then clear it. Set `0x60033C50` [31:30] back to 0.
3. If bit 30 was set, the frame never left. Clear bit 31 as well.
4. If it was clear, the hardware has already taken the frame. The done
   bit still comes.
5. For a timeout, clear the bit through `0x60033CA4` [23:16].

**Retries.** Software sets the Retry bit in the frame, draws a new
backoff from the doubled window and repeats the whole start. `[static]`
`lmacProcessShortRetryFail`. ESP-IDF does not touch the descriptor again,
so the hardware does not clear its owner bit. `[static]` for the code,
`[hypothesis]` for the hardware

**Automatic ACK.**

- Bit 16 of `0x60033064 + 8i` turns it on for address i. `[external]`
  esp32-open-mac.be/posts/0008-rx-filter. `hal_mac_set_addr` sets this
  bit each time it loads an address. `[static]`
- With ESP-IDF in null mode the addresses are loaded and bit 16 is clear
  in slots 0 and 1. `[device]` ref-sniffer run 20261221-141903-ref1. An
  address without the bit is thus a normal state.
- Bit 16 is set in slot 0 after a MAC reset (§11.1), with address 0.
  A driver that only receives must clear it before RX starts.
- No other switch was found in the routines read for this note.
  `[static]` That is not a proof that none exists: step T2 in §13 also
  watches for ACKs that should not be there.
- The ACK rates in `0x60033404`, `408`, `410` and `414` have ESP-IDF's
  values out of reset. `[device]` same run and 20261221-142119-m1-a. The
  driver writes none of them.
- Whether the MAC recognises an ACK for our own frame while bit 16 is
  clear is not known. ESP-IDF never sends unicast in that state. The
  first unicast frame is therefore also the first step with automatic
  ACK on. `[hypothesis]`
- The number of ACKs follows from what others send, so a limit on our own
  frames does not bound it. The driver bounds it in time: bit 16 is set
  only in a run, with a BSSID and while the PHY vouches for its power, and
  software clears it. If polling stops, the hardware goes on answering
  until a MAC reset. A device test therefore needs a watchdog that resets
  the board.

## 5. Interrupts

- Sources: `ETS_WIFI_MAC_INTR_SOURCE` = 0, `ETS_WIFI_MAC_NMI_SOURCE` = 1, `ETS_WIFI_PWR_INTR_SOURCE` = 2, `ETS_WIFI_BB_INTR_SOURCE` = 3. `[header]` `soc/esp32s3/include/soc/interrupts.h`
- Matrix map registers (core 0): MAC `0x600C2000`, MAC NMI `0x600C2004`, PWR `0x600C2008`, BB `0x600C200C`. Raw status starts at `INTR_STATUS_0` `0x600C218C`. `[header]` `interrupt_core0_reg.h`
- IDF routes MAC and PWR to CPU interrupt 0, which is level type and priority 1 (`esp_cpu_intr.c` [0]). `[static]` `ic_set_interrupt_handler`; `[header]`
- The C3 paper uses CPU interrupt 1 and matrix base `0x600C2000`. `[external]`

### 5.1 MAC interrupt registers

| Address | Role | Access notes |
| --- | --- | --- |
| `0x60033C34` | enable mask | R/W |
| `0x60033C3C` | status / cause | read. Cleared through `0x60033C40`, so probably not read-to-clear. Also read in bulk by `wdev_mac_reg_store`. `[static]` / `[hypothesis]` |
| `0x60033C40` | clear: write the bits to clear; bit 11 = watchdog clear (RMW) | write side effect |
| `0x60035128` | read once per ISR loop; `hal_mac_is_dma_enable` discards the value and always returns 0 | `[static]` Read side effect unknown; dump only separately. |

### 5.2 Status bits

Dispatch in `wDev_ProcessFiq`. `[static]`

| Bit | Handler | ESP32 equivalent `[external]` |
| --- | --- | --- |
| 7 | `lmacPostTxComplete` (posts to task) | 7 TX complete |
| 8 | `lmacProcessCollisions` (posts) | 8 collision |
| 11 | none in the ISR; `hal_mac_interrupt_clr_watchdog` | 11 watchdog |
| 14, 24 | `lmacProcessRxSucData` (posts) | 2, 5, 24 RX |
| 15 | `wdev_process_beacon_filter` | — |
| 19 | `lmacProcessAllTxTimeout` (posts) | 19 TX timeout |
| 21 | `pp_post(14, 1)`, meaning unknown | 21–22 "something bad" |
| 5, 6, 12, 13, 23, 27, 28 | enabled by `hal_init`, no ISR action | — |

### 5.3 PWR interrupt

| Address | Role | Evidence |
| --- | --- | --- |
| `0x60035110` | enable bits | `[static]` `tsf_hal_set_*_intr_enable` |
| `0x60035114` | raw | `[static]` `pwr_hal_get_intr_raw_signal` |
| `0x60035118` | status | `[static]` `hal_pwr_interrupt_get_event` |
| `0x6003511C` | clear (write); also RMW by enable setters | `[static]` `hal_pwr_interrupt_clr_event` |

Status bits [4:1] are TBTT (`wdev_process_tbtt`). Bits [8:5] are TSF timers (`wdev_process_tsf_timer`).

ISR shape: read MAC and PWR status → write both clears → dispatch → loop until both read 0. All heavy work is posted to the pp task. `[static]`

## 6. TSF and timers

| Address | Meaning | Evidence |
| --- | --- | --- |
| `0x60035000` | free-running µs counter; MAC clock time; also the PHY's time base | `[static]` `hal_now`, `esp_wifi_internal_get_mac_clock_time`, `wait_freq_set_busy` (libphy) |
| `0x6003500C` | TSF latch: bit 1 latches TSF 0, bit 2 latches TSF 1 (set, read, clear) | `[static]` `hal_mac_tsf_get_time` |
| `0x60035010`, `0x60035014` | TSF set value | `hal_mac_tsf_set_time` |
| `0x60035018`, `0x6003501C` | TSF read value | same |
| `0x60035028`, `0x60035034`, `0x60035040`, `0x6003504C` | TSF units 0–3 control: bits 27, 28, 31 enable; TBTT enables | `tsf_hal_set_tsf_enable` |
| `0x60035020`..`0x60035054` | TBTT start, interval, early time | `hal_set_sta_tbtt*`, `tsf_hal_set_tbtt_*` |
| `0x6003505C`..`0x60035078` | TSF timer targets and enables | `tsf_hal_set_timer_*` (base `0x0C006A0C << 3` = `0x60035060`) |
| `0x6003507C` | random number | `hal_random`; read may advance the generator |
| `0x60035080`..`0x60035094` | RX-beacon time, coexistence PTI | `hal_set_rx_beacon_*`, `hal_coex_pti_init` |
| `0x6003509C` | written by `set_chan_freq_hw_init` (libphy) | `[static]` |

The ESP32 uses `0x3FF73C00` for `hal_now` and other TSF offsets. TSF is a block that differs between the chips. `[static]`

## 7. Timing against the native scheduler

The native port takes no device interrupts:

- `idle.S` enables only CPU interrupt 15 (CCOMPARE1, level 3) around `WAITI 2`.
- The two periodic tasks (`TIMERS`, `INPUT`) run every 4 ms. The main loop in `runtime.c` 606–650 sleeps until the next deadline, at most 4 ms.
- Times are whole milliseconds (`s3_clock_update`).
- Worst-case service latency is therefore about 4 ms plus the longest task callback. That callback is not measured: redraw and storage tasks may take tens of ms. `[hypothesis]`

| Event | Deadline | Fits a cooperative poll? |
| --- | --- | --- |
| ACK reply to RX | SIFS 10 µs | yes: hardware (§4.4) |
| ACK wait after own TX | µs | yes: hardware (§4.5) |
| RX descriptor hand-back | before the ring empties: N buffers ÷ frame rate | yes if the ring covers the latency. Beacons alone are about 10/s per AP. A busy channel in promiscuous mode can reach 1–3 k frames/s, so 4 ms + task time needs 16–64 buffers of 1.6 kB. `[hypothesis]` |
| Reload handshake (`0x60033084` bit 0) | busy-wait about 1 µs | yes: inline poll |
| TX completion → next frame | throughput only: the result stays in `0x60033CB0` until it is cleared | yes |
| TX timeout or collision | none: the queue stays stopped until software acts | yes |
| Software retry | throughput and lifetime only | yes |
| TBTT / TSF timer | power save only; not needed for passive RX | yes / not used |
| Watchdog bit 11 | unknown | open question |

**Worst latency with transmission on.** The driver has one frame in the
hardware and does not use the interrupt enables. A late poll cannot lose
a completion; it delays the next frame by the same time. Three limits
remain:

- **Receive ring.** This is the tight one. With automatic ACK on, the
  hardware may acknowledge a frame that the ring then has no room for,
  or that software drops. The sender does not repeat an acknowledged
  frame, so it is lost for good. `[hypothesis]` for the ring-full case.
  An access point sending 1500-byte frames back to back needs at least
  0.3 ms for each at 54 Mbps and 0.6 ms at 24 Mbps. 16 buffers then
  cover about 5 ms and 10 ms, and 32 cover twice that. The poll period
  plus the longest task must stay below this. TCP repeats what is lost;
  a lost handshake message costs one repeat from the access point.
- **Frame lifetime.** A poll more than 200 ms late finds a frame without
  a result expired and drops it. A finished frame counts as sent,
  however late the poll is.
- **Station waits.** 300 ms for each authentication or association try
  and 2 s for each handshake message.

Nothing sub-millisecond is left to software on the RX path. The IDF ISR posts all work to a task. `[static]`

Option: route the MAC source to a level-3 CPU interrupt and add it to the `idle.S` wake mask, so RX wakes `WAITI` early without running a full ISR. `[hypothesis]`

## 8. Hardware crypto

| Address | Meaning | Evidence |
| --- | --- | --- |
| `0x60033800`..`0x60033810` | cipher engine enables; management-frame RX decrypt flag in `0x60033804` | `[static]` `hal_crypto_init` / `_enable` / `_disable` / `_mgmt_rx_enabled` |
| `0x60033814` | key-valid bitmap | `hal_crypto_is_key_valid`, `_set_key_entry`, `_clr_key_entry` |
| `0x60033840` | init only | `hal_crypto_init` (S3 only, not ESP32) |
| `0x60034400 + 40k` | key entry k, 10 words, k = 0..24 | `hal_crypto_set_key_entry`: base, `addx4`/`addx8` stride 40 |
| word 0 | peer address bytes | same |
| word 1 | address bytes 4–5, cipher type [20:18], key-length flag bit 26, key index and flags | same |
| words 2–9 | key material, up to 32 bytes | `hal_crypto_clr_key_entry` clears words 0–9 |
| `0x6003442C` | key index in use | `hal_crypto_get_using_key_idx` |

- Crypto offsets match the ESP32 exactly. `[static]`
- CCMP offload exists. ESP-IDF names: `ieee80211_crypto_ccmp.o`, `SOC_WIFI_GCMP_SUPPORT`. The per-frame enable is set through PLCP1 key index bits. On the ESP32 that is `key_slot << 17`. `[external]` open-mac. The S3 bit position is unconfirmed.
- Not needed for passive RX.

**Key selection on transmit.** ESP-IDF has a software CCMP path. It
encrypts the frame, adds only the FCS to the length and stores `0xC0` as
the key selection. `[static]` `ieee80211_ccmp_encrypt`. A frame for
hardware encryption carries its slot number there, plus `0x40` for the
access point interface, and a frame in the clear gets no value. `[static]`
`ieee80211_encap_esfbuf`. The driver writes 0 for it, which should not
matter without the Protected bit. `[hypothesis]`

**Hardware CCMP on transmit** leaves the CCMP header and packet number
to software and fills in the MIC. `[static]` `ccmp_encap`; `[external]`
esp32-open-mac.be/posts/0010-wpa

**On receive** the hardware does not check the packet number. ESP-IDF
compares it in software after decryption. `[static]` `ccmp_decap`

**Decision: software CCMP stays, `install_key` is NULL.**

- The replay counters, the packet numbers and the CCMP header would be
  software work in either case. The hardware saves only AES.
- `driver.h` requires that a frame uses the key installed when `send()`
  was called and that a frame with a bad MIC never comes up as
  `decrypted`. How the hardware reports a bad MIC is not known.
- The software path is tested against published vectors and an
  independent access point. At the low rates used first, the AES time is
  short compared with the airtime.
- The key-valid bitmap `0x60033814` stays 0 and the driver writes nothing
  in `0x60033800`..`0x60033843` or the key table.

To revisit it, a receive-only experiment is enough: load a test key for
an access point of our own, receive its protected frames, and compare
the buffer, `rx_state` and header with a software decryption, once with
the right key and once with a wrong one.

## 9. ESP32 and C3 alignment

### ESP32 ↔ S3

Per-function scan of both `libpp.a` builds: 26 functions with identical offsets, 76 different. `[static]`

| Area | ESP32 offset | S3 offset | Shift |
| --- | --- | --- | --- |
| BSSID / address filters, masks | `0x000`..`0x07C` | same | 0 |
| RX ctrl, base, next, last | `0x084`..`0x090` | same | 0 |
| CSI `0x09C`, sniffer `0x0E4`, policy `0x0D8` | same | same | 0 |
| promiscuous masks | `0x0F8`, `0x0FC`, `0x104` | `0x100`, `0x104`, `0x10C` | +8 |
| int enable / status / clear | `0xC40`, `0xC48`, `0xC4C` | `0xC34`, `0xC3C`, `0xC40` | −0xC |
| MAC power/ctrl | `0xCB8` | `0xCA0` | −0x18 |
| TXQ state get / clear | `0xCC0`, `0xCC8` / `0xCBC`, `0xCC4` | `0xCA8`, `0xCB0` / `0xCA4`, `0xCAC` | −0x18 |
| TX config, PLCP0 (q = 0) | `0xD1C`, `0xD20` | `0xD04`, `0xD08` | −0x18 |
| PLCP1 group | `0x1258`.. stride −60 | `0x12F8`.. stride −76 | differs |
| crypto, key table | `0x800`.., `0x1400`.. | same | 0 |
| µs counter | `0xC00` | `0x2000` (`0x60035000`) | differs |
| TSF | `0x2010`.. | `0x200C`.. | differs |
| RX end info | `0x0A4`, `0x2F0`.. | `0x0A8`, `0x314`.. | differs |

Offsets are from `0x3FF40000` (ESP32) and `0x60000000` (S3), without the `0x33000` prefix.

### C3 (arXiv 2501.17684 Table 1) ↔ S3

| C3 address | Paper meaning | S3 static result |
| --- | --- | --- |
| `0x60033000` | MAC address configuration | **Disagrees in detail.** On the S3 this is BSSID slot 0, low word. Own address is `0x60033040`. |
| `0x60033084` | MS bit = RX enable | agrees |
| `0x60033088` | RX DMA base | agrees |
| `0x60033CA0` | power up/down | agrees (`hal_mac_init`) |
| `0x60033D08` | TX DMA address and trigger | agrees (PLCP0, q = 0) |
| `0x60033C3C` | interrupt reason | agrees |
| `0x60033C40` | clear interrupt | agrees |
| `0x60033CAC` | clear TX slot | agrees (TXQ state type 2 clear) |

All eight C3 addresses equal the S3 addresses. The C3 library was not disassembled (no RISC-V objdump installed), so this comparison rests on the paper. `[external]`

The esp32-open-mac `dma_list_item` struct was not found in the files read. The S3 layout above comes from `lldesc_t` and disassembly instead.

## 10. Oracle list for hardware

Read with 32-bit loads only. **Never write.** No transmission: the lab scaffold may only receive.

### 10.1 Safe dump ranges

ESP-IDF itself reads these in bulk (`wdev_mac_reg_store`) or through getters with no paired write. `[static]`

| ID | Range | Words | Hypothesis tested |
| --- | --- | --- | --- |
| S1 | SYSCON `0x60026014`, `0x60026018` | 2 | §2: which `WIFI_CLK_EN` bits are set after IDF init; whether the reset bits are clear |
| S2 | RTC `0x60008090`, `0x60008094` | 2 | §2: `WIFI_FORCE_PD` (bit 17) and `WIFI_FORCE_ISO` (bit 28) state; domain on without `CONFIG_MAC_BB_PD` |
| S3 | Matrix `0x600C2000`..`0x600C200C` | 4 | §5: MAC and PWR map to CPU interrupt 0 |
| M1 | `0x60033000`..`0x600332AF` | 172 | §3.4: own address in `0x040` slot 0 equals the eFuse MAC; mask `0xFFFFFFFF`/`0xFFFF`; bit 16 set. §3.2: `0x088` holds a DRAM address in `0x3FC0_0000`..`0x3FCF_FFFF`; `0x084` bit 31 = 1 while running |
| M2 | `0x60033400`..`0x6003344F` | 20 | §4.4: auto-ACK rate config non-zero |
| M3 | `0x60033800`..`0x60033843` | 17 | §8: crypto disabled, `0x814` = 0 before association |
| M4 | `0x60033C00`..`0x60033DAB` | 107 | §5.1: `0xC34 == 0x19A879E0`; §2.1: `0xC64[29:22] == 0xFF`; `0xCA0` bit 12 clear after init; TX config fields |
| M5 | `0x60034000`..`0x600343F7` | 254 | §4.1: −76 stride by comparing queue groups after any IDF TX (lab must not TX: expect idle values) |
| T1 | `0x60035000` twice, about 1 ms apart | 1 | §6: increments by about 1000 per ms |
| T2 | `0x60035010`..`0x60035094`, skip `0x6003507C` | 34 | §6: TSF/TBTT configuration |
| T3 | `0x60035110`..`0x60035118` | 3 | §5.3: PWR enable, raw and status |

### 10.2 Separate list: possible side effects

Read only in a separate, last pass, or skip.

| Address | Why |
| --- | --- |
| `0x600332B0`..`0x600333FF` (stats at `0x2C0`..`0x320`) | counters outside the IDF save ranges. The related counters in M4 (`0x60033D2C`..`0x60033D88`) are cleared by writes to `0x60033D48` and read in bulk by IDF, so these are probably not read-to-clear, but not proven. |
| `0x6003507C` | RNG: a read advances it |
| `0x60035128` | read by the ISR, value discarded |
| `0x6003500C`, `0x60035018`, `0x6003501C` | TSF read needs a latch write; read without a latch only |
| `0x60034400`..`0x600347E7` | key table. No side effect expected, but **may hold keys** after any association. Dump only before association, never in a shared log. |
| Holes outside M1–M5, T1–T3 | unmapped; may read 0 or stall the bus. Avoid. |

### 10.3 Stages

| Stage | Dump | Expected / tests |
| --- | --- | --- |
| A. Native boot, before any radio code | S1, S2, S3 only. MAC blocks only if S1 shows common clocks set and S2 shows `FORCE_PD` clear. | Clock and power defaults. Reading a gated block may return 0 or hang. |
| B. Lab: after `esp_wifi_init` + `esp_wifi_start` in NULL or STA mode, without scan or connect | S1–S3, M1–M4, T1–T3 | §2.1 values; base and own-address slot |
| C. Lab: `esp_wifi_set_channel(1, 6, 11)`, promiscuous on, no TX | M1 `0x080`..`0x110`, M4 `0xC00`..`0xCB0`, `0x6003509C`, plus a PHY-owned list | Which MAC registers change with channel (expect none). Separates MAC from PHY. |
| D. Lab: promiscuous RX of beacons | every 100 ms: `0x60033084`..`0x60033098`, `0x60033C3C`; snapshot the descriptor ring in RAM through the addresses read; for one buffer, the 48-byte header + frame | §3.1 owner/eof/length semantics; §3.3 header layout (RSSI, channel, sig_len vs. frame); interrupt bits 14/24 seen in `0xC3C` |

## 11. First milestone: passive beacon RX on a fixed channel

Assumes a lab scaffold has powered the domain, brought up the PHY and set the channel. Our code then owns the MAC. No TX at any point.

| # | Step | Confidence |
| --- | --- | --- |
| 1 | Check the domain: S1/S2 state as recorded in stage B | `[header]` |
| 2 | Pulse `SYSTEM_WIFIMAC_RST` (bit 2) in `0x60026018`. **Gap:** does a MAC reset disturb the PHY state set by the scaffold? Alternatively skip the reset and reuse the scaffold's MAC state. | `[hypothesis]` |
| 3 | `0x60033CA0 &= ~0x1000` (and clear [23:16]) to leave MAC sleep | `[static]` `[external]` |
| 4 | `0x60033D14 \|= 2`, poll bit 0 | `[static]` |
| 5 | `0x60033C34 = 0`; `0x60033C40 = 0xFFFFFFFF` | `[static]` |
| 6 | Rebuild the `mac_txrx_init` writes. **Gap:** about 40 RMW writes with unknown meaning; first pass copies the observed final register values from stage B instead of the sequence. | `[static]` |
| 7 | Allocate N `lldesc_t` + 1600-byte buffers in DRAM `0x3FCA0000`+; owner = 1, length = size, linked, last next = NULL | `[header]` `[static]` |
| 8 | `0x60033C64[29:22] = 0xFF` (DMA high bits); `0x60033C5C`, `0x60033C60` as in §2.1 row 6; `0x60033080[7:0] = 0` | `[static]` |
| 9 | `0x60033088 = &desc[0]` | `[static]` |
| 10 | Own address into slot 0 (`0x60033040`/`44`, masks `0x60`/`64`, enable bit 16). Optional for beacons. | `[static]` |
| 11 | Sniffer on: `0x600330E4` (bit 15 set, bits 0–3 clear, bits 5–7 set); promiscuous masks `0x60033100`/`104`/`10C` as stage B/D shows | `[static]` |
| 12 | `0x60033C34 = (1<<14)\|(1<<24)`, or 0 if polling | `[static]` |
| 13 | `0x60033084 \|= 1<<31` (RX on) | `[static]` |
| 14 | Poll every task tick: walk descriptors from the software head while owner == 0. Frame = `buf+48`, length = `buf[44] & 0xFFF`. Hand back as in §3.2. Clear `0x60033C40` with the bits read from `0x60033C3C`. | `[static]` |

Gaps for this milestone:

- `mac_txrx_init` meanings.
- Whether `hal_init` row 1 needs the PHY.
- The `mac_last_rxbuf_init` classifier: needed at all? Expect not for promiscuous mode.
- Which promiscuous bits are needed for beacons from other BSSIDs.
- Ring size against native task latency.
- The RX header fields that software, not hardware, fills.

### 11.1 Results on the device

A lab RAM image ran the receive driver ([../../wifi/mac.c](../../wifi/mac.c))
with Espressif's `libphy` for the PHY. Nothing in it transmits apart
from the PHY's own calibration. Findings:

- **Clocks.** After the ROM download mode, `SYSTEM_WIFI_CLK_EN`
  (`0x60026014`) lacks bits 6, 16 and 17. MAC register writes are
  ignored and `0x60033D14` bit 0 never sets. With the ESP-IDF value
  `0x00FB9FCF` OR-ed in, the MAC answers. `[device]` `[header]`
  `soc/esp32s3` `SYSTEM_WIFI_CLK_EN` default
- **Reset state.** Out of `SYSTEM_WIFIMAC_RST`, RX is on (`0x60033084`
  bit 31) with a stale ring base (`0x000C8000`).
  Address slot 0 and BSSID slot 0 have their enable bit 16 set, with
  address 0 and mask `0xFFFF`. A driver must clear both before RX
  starts. `[device]`
- **MAC left running.** A MAC that ran before the driver keeps its
  old ring and delivers nothing to the new one. Pulsing
  `SYSTEM_WIFIMAC_RST` (bit 2 of `0x60026018`) first fixes it. The PHY
  words did not change across this reset. `[device]`
- **Completion.** The hardware sets `eof` (bit 30) and the received
  length (bits [23:12]) but leaves the owner bit (31) set. A finished
  descriptor reads like `0xC00A4640`: eof, owner, length 164, size
  1600. Completion must be detected by `eof`, not by the owner bit.
  This corrects §3.1. `[device]`
- **RX header.** Byte 0 is the RSSI. Word 11 holds the length
  including the FCS in bits [11:0] and `rx_state` 0 in bits [31:24],
  as in §3.3. `[device]`
- **RX interrupt.** The driver polls with the interrupt enable
  register at 0 and clears bits 14 and 24 (RX success, §3.5) through
  `0x60033C40` after each poll. `[static]` for the bits; polling works
  `[device]`
- **Counters.** From the names `libpp` prints in its statistics dump,
  read as deltas per channel: `0x600332C0` CCK errors, `0x600332C4`
  OFDM errors, `0x600332C8` AGC, `0x600332CC` frame starts,
  `0x600332D0` aborts, `0x600332D4` FCS errors, `0x600332D8` FIFO
  full. `[static]` names, `[device]` values move as named
- **Channel change.** ESP-IDF changes channel with the MAC asleep:
  `hal_mac_deinit` sets `0x60033CA0` bits 12 and [23:16], waits until
  bits [14:13] read 0, then the PHY retunes and `hal_mac_init` clears
  the bits again. `[static]` `chm_set_current_channel`,
  `hal_mac_deinit`, `hal_mac_init`
- **PHY.** Across MAC start, one stable PHY word changed
  (`0x600060C0`); the others that moved are status words that also move
  at idle. `[device]`

- **Ring under load.** 16 buffers wrapped 27 times in one run (444
  frames) with no canary hit, split frame, reload timeout, refill or bad
  header. At most 2 descriptors were ready per poll. `[device]`
- **Wi-Fi baseband enable.** ESP-IDF on the S3 calls
  `phy_init_param_set(1)` before calibration and `phy_wifi_enable_set(1)`
  after it (`esp_phy_enable_wrapper`). With the first and not the
  second, the receiver counts nothing at all. After calibration with
  the first, `SYSCON_WIFI_BB_CFG` (`0x6002600C`) reads `0x10000000`;
  `phy_wifi_enable_set(1)` sets bit 1. With both calls, or with
  neither, the receiver behaves the same. `[device]` `[header]`
  `esp_wifi/esp32s3/esp_adapter.c`; `[static]` `ram_phy_wakeup_init`
- **Formats.** Delivered frames carried rate codes 0, 1, 9, 10 and 11
  (1 and 2 Mbps DSSS, 24, 12 and 6 Mbps OFDM) and sig_mode 1 (HT), at
  RSSI from -29 to -94 dBm. `[device]`; codes from `[header]`
  `wifi_phy_rate_t`
- **Error counters.** On every channel, including channels with no
  network in range, most frame starts (`0x600332CC`) end as OFDM errors
  (`0x600332C4`). They are mostly noise or distant traffic and do not
  measure lost frames. `[device]`
- **Filters that stop delivery.** Setting `0x110` in the policy slots,
  BSSID masks of 0 and bit 2 in `0x60033100`/`104`/`10C`, applied
  together, stopped all delivery and made frames span descriptors. The
  sniffer settings in §3.4 alone are enough. `[device]`
- **Reset defaults.** `0x60033400` reads `0xC1800005` after
  `SYSTEM_WIFIMAC_RST` and `0xC1800004` before it. The driver writes no
  register in `0x60033400`–`0x6003344F`. `[device]`

- **Sensitivity against ESP-IDF on the same board.** A lab reference
  ran ESP-IDF's own Wi-Fi stack (v6.1.1, null mode, promiscuous
  receive) from RAM on the same Cardputer. It ran without the 1 s PLL
  and temperature tracking timer, like the driver image. Four
  reference runs and four driver runs alternated with the board left
  in place. Both followed the same schedule: 5 s on channels 1, 6 and
  11, then six sweeps of 200 ms per channel over 1–13. `[device]`
  - Both images heard the same three BSSIDs of one access point on
    channel 6 and no other network.
  - Both missed the same networks: two that a laptop listed on channel
    13 at -74 dBm and one on channel 9 at -94 dBm.
  - Median RSSI per BSSID was equal (-74 dBm) in seven of the eight
    runs. One reference run read -78 dBm and one driver run swung
    between -73 and -81 dBm in its sweeps, so the swing follows the
    room, not the image.
  - Delivery in the 5 s dwell was 0.96–1.00 of the beacons expected at
    102.4 ms in both images.
  - Noise floor was -99 dBm in both.
  - The driver therefore misses no step that changes what is received.
    A low RSSI against a laptop comes from the board's antenna and
    placement, not from the MAC set-up.
- **Registers ESP-IDF sets and the driver does not.** At the end of the
  reference run on channel 11, these MAC words differ from the
  driver's: the frame classifier for the reserved last buffer
  (`0x6003311C`–`0x6003316C`), the rate and ACK words `0x6003340C` (IDF
  `0x19191919`, reset value `0x11111110`) and `0x60033418` (IDF `0`,
  reset value `0x11111110`), crypto `0x60033800`–`0x60033840`, the
  interrupt enable `0x60033C34`, the own-address slots, and the TSF and
  coexistence words `0x60035028` and `0x60035058`. None of them changed
  delivery or RSSI in the comparison above. `[device]`
- **Noise floor in the header.** Byte 20 of the RX header reads -97 to
  -99 dBm in frames from the driver, which writes nothing there. The
  hardware fills the noise-floor field (§3.3). `[device]`

Open after these runs:

- After a channel change the ring can still hold frames received on
  the old channel, and the driver tags them with the new one. In one
  run, the first beacon of each channel-6 BSSID was tagged channel 11
  after a retune from 6 to 11. `[device]`
- The meaning of the RX end state at `0x600330A8`. Sampled while
  receiving, it takes values such as `0x00`, `0x41`, `0x51`, `0x53` and
  `0x63`. `[device]`

## 12. Open questions

Ranked by how much each blocks the first milestone.

| # | Question | Blocks | How to answer |
| --- | --- | --- | --- |
| 1 | Minimum `mac_txrx_init` and sniffer register state for promiscuous RX | M1 | Stage B/D dumps; then bisect from a full register image with our own code |
| 2 | Can the MAC be reset or re-inited without breaking the scaffold's PHY and channel? | M1 | Stage C comparison; try ordering on hardware |
| 3 | Clock bit that gates the MAC inside `0x78078F`, and the power domain state without `CONFIG_MAC_BB_PD` | M1 | Stage A vs. B for S1/S2 |
| 4 | Does hardware write the full 48-byte header (channel, noise floor, timestamp)? | M1 quality | Noise floor: yes (§11.1). Channel and timestamp: stage D buffer dumps compared with the promiscuous callback output |
| 5 | Meaning of interrupt bits 21, 23, 27, 28, 5, 6, 12, 13 and of watchdog bit 11 | M1 robustness | Stage D status sampling |
| 6 | Which copy of the 102 shared `rom_pp`/`libpp` functions runs (ROM assignment vs. library) | Analysis accuracy | Link map of the lab build. Disassembling `esp32s3_rev0_rom.elf` would need a decision under the rules. |
| 7 | TXQ state types 0/1 bit meanings; PLCP word fields on the S3 | — | Answered by static work in §4.1, §4.2 and §4.5. Not seen on hardware. |
| 8 | Key entry word 1 layout | hardware CCMP | The per-frame key field is in §8. The entry layout is needed only if hardware CCMP is taken up. |
| 9 | Purpose of `0x60035128` read in the ISR | low | Stage D |
| 10 | Need for the `mac_last_rxbuf_init` classifier block | decision | Owner decision; describe only, do not copy |
| 11 | Register that holds the ACK timeout; slot time and SIFS | TX quality | Register read: X1 in §13 |
| 12 | Does the MAC recognise an ACK for our frame with bit 16 clear? | order of the first steps | Step T3 in §13, if a run without automatic ACK is wanted |
| 13 | Does a full RX ring still acknowledge? | loss under load | Needs automatic ACK; watch the access point's repeats in a second receiver |
| 14 | When the hardware clears PLCP0 bits 30 and 31 | recovery | Read PLCP0 after step T2 |

## 13. Transmit driver

[../../wifi/mac_tx.c](../../wifi/mac_tx.c) is written from §4.5 and has run
only against a model. Nothing in this section has run on a board.

### Experiments without transmission

| # | Experiment | Settles |
| --- | --- | --- |
| X1 | With the receive driver running, read `0x60033C10`..`C18`, `C50`, `C88`, `C94` and `0x60033D04`..`D14` at idle and after a channel change | whether any of these is a timing value that the channel or PHY code changes |
| X2 | Load an address nobody uses into slot 0 with bit 16 clear, receive for 5 s, read the slot back | that an address alone changes nothing in reception |
| X3 | Read `0x600342F8`..`0x60034340` and `0x60033CA4`..`CB0` after a MAC reset | that the queue starts empty, and the reset values under the read-modify-write fields |

### First transmission, step by step

Each step needs approval of its own. All use queue 0, 1 Mbps, one
channel from 1 to 13, and the lowest power the PHY can vouch for. The
antenna is replaced by a load or the board is in a shielded box until T2
has passed. A second receiver on the same channel records everything.

| Step | What it does | What it radiates |
| --- | --- | --- |
| T0 | X1 to X3 with the transmit build, not armed | nothing |
| T1 | Armed with a power hook that refuses. `send()` must fail and PLCP0 must stay 0 | nothing |
| T2 | One broadcast probe request, 1 attempt, limit of 1 frame | one frame of about 0.6 ms |
| T3 | One authentication request to our own access point, 1 attempt, automatic ACK on for 1 s | one frame of about 0.5 ms, plus one 0.3 ms ACK for each frame the access point sends us |
| T4 | The same with up to 4 attempts to an address nobody uses | up to 4 frames of about 0.5 ms |
| T5 | Association with our own access point, limit of 40 frames and 10 s | up to 40 frames, plus ACKs |
| T6 | WPA2 handshake and DHCP, limit of 200 frames and 60 s | up to 200 frames, plus ACKs |
| T7 | T6 at 6 Mbps for data | shorter frames, plus ACKs |
