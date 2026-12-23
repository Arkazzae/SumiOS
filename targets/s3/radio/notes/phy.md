# ESP32-S3 PHY and RF bring-up

This note maps how Espressif's PHY code brings up the ESP32-S3 radio.
It is the starting point for our own initialisation and calibration.
Sections up to [Feasibility](#feasibility) describe Espressif's code.
[Our receive PHY](#our-receive-phy) describes `targets/s3/radio/phy/`
and what was measured for it. `[measured]` facts name the run folder of
the lab run they come from.

Evidence tags: `[header]` open ESP-IDF C or header at v6.1.1, `[static]`
disassembly, `[external]` public documents, `[hypothesis]` our inference, `[device]`
measured on a Cardputer ADV with a RAM-loaded image, `[measured]` the
same with the run folder named.

Short names used below:

| Name | Meaning |
| --- | --- |
| IDF | ESP-IDF v6.1.1 at `~/esp/esp-idf` |
| libphy | `components/esp_phy/lib/esp32s3/libphy.a` |
| ROM ld | `components/esp_rom/esp32s3/ld/esp32s3.rom.ld` |
| ROM ELF | `esp-rom-elfs/20260528/esp32s3_rev0_rom.elf` from the IDF tools |
| table | the ROM PHY function table described in [The ROM function table](#the-rom-function-table) |
| `blk 0xNN` | an analog register block reached over the internal I2C master (regi2c) |

## Summary

- All PHY work funnels through one table of 165 function pointers in
  ROM-reserved DRAM. libphy replaces 30 entries with its own code. The
  table is writable, so every entry can be wrapped for logging.
- Channel tuning is closed-loop: it writes a fractional divider to the
  RF PLL, then runs a VCO band search and reads the result back.
  The divider itself is a simple formula.
- Full calibration drives the TX chain with internal test tones and
  measures them through a power detector and the SAR ADC. Most
  calibration steps are closed-loop and depend on the individual chip.
- Calibration results (1904-byte blob) can be stored and restored. A
  restore path skips most measurement loops, which makes a replay of
  Espressif's results possible as a first step.
- FE2 (`0x60005000`) is not referenced by libphy or the ROM PHY code.

## Hardware blocks

| Base | Size seen | Name | Role |
| --- | --- | --- | --- |
| `0x60006000` | `0x1E8` | FE | RF front end: TX tone generator, IQ and DC correction, pbus, power-detector readout, antenna switches |
| `0x6001C000` | `0x1CC` | AGC (name inferred) | AGC, CCA, noise floor, RX saturation flags |
| `0x6001C400` | `0x64` | unnamed | TX scrambler seed, channel-14 setup |
| `0x6001C800` | `0x9C` | unnamed | 11b low-rate and long-range RX options |
| `0x6001CC00` | `0x168` | NRX | RX channel filter, FFT scale, spur filter |
| `0x6001D000` | `0xA8` | BB | baseband watchdog, 20/40 MHz mode, CCA counters, noise-floor loop |
| `0x60011000`, `0x60011800` | `0xE4`, `0xB4` | BT | Bluetooth baseband; touched by RX gain table code |
| `0x6000E000` | `0x178` | I2C_ANA_MST | analog I2C master, BBPLL calibration flags, hardware frequency-hop memory |
| `0x60008000` | `0x158` | RTC_CNTL | Wi-Fi power domain and isolation |
| `0x60008800` | `0x118` | SENS | SAR2 and temperature sensor |
| `0x60040000` | `0x7C` | APB_SARADC | the ROM temperature-sensor code uses `0x60040058` (named `APB_SARADC_THRES_CTRL_REG` in the header) |
| `0x60026000` | `0xD0` | SYSCON | `WIFI_BB_CFG`, Wi-Fi clock and reset gates |
| `0x600C0000` | `0xA0` | SYSTEM | system clocks |

Sources:

- Bases come from `soc/esp32s3/register/soc/reg_base.h` [header].
- The sizes are the lengths that libphy's own debug dump reads:
  `libphy.a(phy_debug.o) phy_reg_check` walks each base word by word
  up to a fixed limit [static]. Treat these as the readable windows.
  The block may be larger.
- The AGC name comes from the ROM functions that use `0x6001C000`:
  `rom_agc_reg_init`, `rom_enable_agc`, `rom_disable_wifi_agc` in the
  ROM ELF [static].
- `0x60035000` (likely the WDEV and RNG block, [hypothesis]) is read by
  `rom_check_noise_floor` and `phy_2448m_spur_pwr`. `0x60033400`
  (Wi-Fi MAC) is written by `rom_mac_tx_chan_offset` [static].
- FE2 `0x60005000`: no literal for it in libphy or in the ROM PHY
  functions [static]. It may belong to the MAC side. Open question.

### Analog blocks (regi2c)

The regi2c master has two command registers:

- host 0 at `0x6000E000`, host 1 at `0x6000E004`;
- `ANA_CONFIG_REG` `0x6000E044` holds per-block enable bits;
- `ANA_CONFIG2_REG` `0x6000E048` is also used.

Sources: `soc/esp32s3/include/soc/regi2c_defs.h` [header];
`rom_chip_i2c_readReg_org` and `libphy.a(phy_i2c.o) ram_chip_i2c_writeReg` [static].

Command word, from the same two functions [static]:

| Bits | Field |
| --- | --- |
| 7:0 | block id |
| 15:8 | register |
| 23:16 | write data, or read data on completion |
| 24 | write |
| 25 | busy; software polls until clear |
| 26 | set on reads and writes; purpose unknown |

Before each access the code writes `~mask` into `ANA_CONFIG_REG`, which
opens the path to the target block. The mask comes from table slot 85
(`rom_get_i2c_read_mask`). Neither function times out while polling busy.

The master is chosen from the block id, not from the caller's argument:

- `libphy.a(phy_i2c.o) ram_get_i2c_hostid` puts blocks `0x62`, `0x63`,
  `0x64`, `0x67`, `0x6B` on host 1 and all others on host 0. It also
  updates `ANA_CONFIG2_REG` [static].
- The ROM version it replaces puts only `0x62`–`0x64` on host 1 [static].
- IDF headers name a host id 1 for `I2C_BBPLL` (`regi2c_bbpll.h`)
  [header], but the PHY code ignores the argument. The id passed at call
  sites is therefore not meaningful.

Blocks and register counts, from libphy's own analog dump
`libphy.a(phy_i2c.o) phy_i2c_check` [static]. Names come from IDF headers
where one exists; the rest are inferred from the functions that use them.

| Block | Registers | Host | Name | Used by |
| --- | --- | --- | --- | --- |
| `0x61` | 9 | 0 | ULP / BOD (`regi2c_ulp.h`, `regi2c_brownout.h`) | `ulp_ext_code_set`, `get_rc_dout` |
| `0x62` | 13 | 1 | RF PLL [hypothesis] | `set_rfpll_freq`, `restart_cal`, `rfpll_cap_init_cal`, `read_pll_cap`, `ram_write_pll_cap` |
| `0x63` | 6 | 1 | RF PLL sigma-delta [hypothesis] | `write_rfpll_sdm` |
| `0x64` | 11 | 1 | RX front end [hypothesis] | `rfrx_sat_check`, `get_rc_dout` |
| `0x65` | 9 | 0 | unknown | only the dump |
| `0x66` | 11 | 0 | BBPLL (`regi2c_bbpll.h`) | `i2c_bbpll_set`, `ram_phy_wakeup_init` |
| `0x67` | 57 | 1 | RF top: RX/TX analog chain [hypothesis] | `phy_i2c_init2`, `phy_i2c_bbtop_wakeup`, `set_rx_gain_cal_*`, `ram_phy_close_rf`, `phy_11p_set` |
| `0x69` | 8 | 0 | SAR / temperature [hypothesis] | `ram_phy_i2c_init1`, `ram_tsens_temp_read_new`, `tsens_dac_cal_new`, `phy_dig_ldo_cal` |
| `0x6A` | 8 | 0 | bias [hypothesis] | `bias_reg_set`, `get_bias_ref_code`, `get_rc_dout` |
| `0x6B` | 12 | 1 | TX / PA tuning [hypothesis] | `ram_set_txcap_reg`, `tx_cap_init`, `rfcal_txcap`, `phy_get_vdd33` |
| `0x6D` | 15 | 0 | DIG_REG (`regi2c_dig_reg.h`) | `phy_dig_ldo_cal` |

## The ROM function table

Facts:

- The ROM ld exports the `rom_phy` group as 12-byte trampolines at
  `0x40005c58`–`0x4000642c`. Each one loads a ROM address from a literal
  and jumps [static, ROM ELF `__call_rom_*`]. They do not go through
  the table.
- Inside the ROM, the PHY functions call each other through a pointer.
  The pointer `rom_phyFuns` is at `0x3fcef3d4` and points to
  `g_phyFuns_instance` at `0x3fcef3d8`. The instance holds 165 function
  pointers (`0x294` bytes) [static, ROM ELF symbols and `.data_phyrom`].
- `phy_get_romfuncs` (ROM ld) returns the value of `rom_phyFuns`.
- Both addresses lie in DRAM between `_dram0_rtos_reserved_start`
  (`0x3fceee34`) and `0x3fcf0000`. IDF keeps that range out of the heap
  (`heap/port/memory_layout_utils.c`, `ets_rom_layout_p`) [header].
  The table is RAM and patchable.
- `libphy.a(phy_init.o) phy_get_romfunc_addr` copies `rom_phyFuns` into
  libphy's `g_phyFuns`, then overwrites 30 slots with libphy functions
  [static]. Its last action is a call to `rom_phy_param_addr`, which
  points the ROM at libphy's `phy_param` block (`0x2E4` bytes, `.data`
  of `phy_init.o`) [static].
- libphy also calls ROM PHY code only through `g_phyFuns`; every libphy
  object imports `g_phyFuns` and `phy_param` [static, `nm`].
- IDF's own analog register access ends up in the same table. On the S3,
  `esp_hal_regi2c/esp32s3/rom.regi2c.ld` binds `regi2c_impl_*` to
  `rom_i2c_readReg`, `rom_i2c_writeReg` and the mask variants [header].
  These call slot 91 and slot 99 [static].

Slots that libphy replaces [static, `phy_get_romfunc_addr`]:

- 2, 3: `disable_wifi_agc`, `enable_wifi_agc`;
- 21: `spur_coef_cfg`;
- 32: `set_noise_floor`;
- 50: `set_pbus_reg`;
- 60: `iq_est_enable`;
- 63, 64: `set_chan_cal_interp`, `set_txcap_reg`;
- 74: `read_sar2_code`;
- 81: `temp_to_power`;
- 87: `get_i2c_hostid`;
- 91: `chip_i2c_readReg`;
- 99: `chip_i2c_writeReg`;
- 121: `tsens_code_read`;
- 128–131: hardware frequency set on and off, `pll_vol_cal`, `write_pll_cap`;
- 134, 137, 138: BT and Wi-Fi TX gain getters and Wi-Fi digital gain;
- 139: `fe_i2c_reg_renew`;
- 141: `i2c_master_reset`;
- 149, 150: `phy_i2c_init1`, `tsens_temp_read`;
- 153, 154, 156: Wi-Fi and BT `set_tx_gain`, `txpwr_cal_track`;
- 162, 163: BT and Wi-Fi `track_tx_power`.

The full slot list (index, ROM function, replacement) can be regenerated
from the ROM ELF section `.data_phyrom` and the relocations of
`phy_get_romfunc_addr`. The oracle carries a copy for logging.

Hooking: yes, with one timing rule. Entries replaced by libphy are
rewritten each time `register_chipv7_phy` runs. Hooks must therefore be
(re)installed after `phy_get_romfunc_addr` returns. Linking with
`--wrap=rom_phy_param_addr` gives a callback at exactly that point,
because the call comes from `phy_init.o` to a ROM-ld symbol [static].

What table hooks cannot see:

- calls inside one libphy object;
- direct MMIO stores;
- the hardware frequency-hop sequencer.

## Entry points and order

The open IDF code makes these calls, in this order (`esp_phy/src/phy_init.c`,
`phy_common.c`, `esp_wifi/esp32s3/esp_adapter.c`) [header]:

1. `esp_wifi_init` powers the Wi-Fi domain: it clears
   `RTC_CNTL_WIFI_FORCE_PD`, pulses the modem resets in
   `SYSCON_WIFI_RST_EN_REG` and clears `RTC_CNTL_WIFI_FORCE_ISO`
   (`esp_wifi_bt_power_domain_on`). No PHY call is made yet.
2. Wi-Fi start calls `esp_phy_enable(PHY_MODEM_WIFI)` through
   `_phy_enable` in the OS adapter. Its steps:
   1. It enables the common modem clocks: `SYSTEM_WIFI_CLK_EN_REG`
      `|= 0x78078F` (`periph_ll_wifi_bt_module_enable_clk`).
   2. `phy_module_enable` adds the PHY clock bit `0x400000`, the RNG
      clock and the Wi-Fi clock. It then asserts that all bits in
      `PHY_INIT_MODEM_CLOCK_REQUIRED_BITS` (`0x788F8F`,
      `esp32s3/include/phy_init_deps.h`) are set.
   3. On the first enable it calls `esp_phy_load_cal_and_init`:
      - It loads the init data (`esp_phy_get_init_data`).
      - It loads calibration data from NVS. With no valid data the mode
        becomes full calibration.
      - It calls `register_chipv7_phy(init_data, cal_data, mode)`.
      - It stores new calibration data if needed.
   4. On later enables it calls `phy_wakeup_init`.
   5. It calls `phy_track_pll_init`. This starts a periodic
      `esp_timer`; the period is `CONFIG_ESP_PHY_PLL_TRACK_PERIOD_MS`,
      default 1000.
   6. It runs `phy_ant_update` if the antenna configuration changed.
   7. It sets the modem flag and calls `phy_track_pll` once.
3. Channel changes come from libnet80211 through `phy_change_channel`.
   Libnet80211 also imports `chip_v7_set_chan_misc`. These are libphy
   symbols that libnet80211 leaves undefined [static, `nm -u`].
4. TX power changes come from libnet80211 through `phy_set_most_tpw` and
   `phy_get_most_tpw` [static].
5. `esp_phy_disable`:
   1. stops PLL tracking;
   2. calls `phy_close_rf`, then `phy_xpd_tsens`;
   3. waits for `phy_wait_freq_hw_hop_done`;
   4. drops the common clocks.
6. Deep sleep registers `phy_close_rf` and `phy_xpd_tsens` as a hook.

libphy also calls back into open IDF code [header, `phy_override.c`]:

- `phy_i2c_enter_critical` and `phy_i2c_exit_critical` take the same lock
  as `regi2c_ctrl_*` (`esp_hw_support/regi2c_ctrl.c`);
- `set_xpd_sar` and `phy_set_pwdet_power` request SAR power for the
  power detector;
- `phy_set_tsens_power` and `phy_get_tsens_value` control the
  temperature sensor;
- `esp_phy_efuse_get_mac` and `esp_phy_efuse_get_chip_ver_pkg` read the
  eFuses;
- `phy_enter_critical` and `phy_exit_critical` take a spinlock
  (`phy_init.c`).

### Clock requirement

PHY init needs the CPU on the PLL, so that APB runs at 80 MHz. In IDF
the default CPU clock already comes from the PLL; the SumiOS release sets
240 MHz. Only with `CONFIG_PM_ENABLE` does the Wi-Fi driver also hold an
`ESP_PM_APB_FREQ_MAX` lock (`esp_wifi/src/wifi_init.c`) [header]. With
the CPU and APB on the 40 MHz crystal, full calibration hangs in the
first RX DC/IQ estimate. `ram_iq_est_enable` starts the estimator, then
loops until FE `0x60006174` bit 16 is set; the loop has no other exit
[static]. On the device, an entry trace showed table slot 62
(`dc_iq_est`) calling slot 60 (`ram_iq_est_enable`), which never
returned. No watchdog fired, because ROM download mode leaves them off
[device]. Switching to PLL 80 MHz first
(`CPUPERIOD_SEL=0`, `PRE_DIV_CNT=0`, `SOC_CLK_SEL=PLL`, then the ROM tick
rate) let `register_chipv7_phy(..., PHY_RF_CAL_FULL)` and three channel
switches finish: 4589 PHY table calls in init, 72 per channel switch,
and a 1904-byte calibration result [device]. Our own PHY code must make
the same switch and must bound every poll of this bit.

## What each stage touches

Call trees below come from relocations and table-slot offsets in libphy
[static]. A name in brackets is a table call. For example, [i2c_writeReg_Mask]
is slot 102.

### `register_chipv7_phy(init_data, cal_data, mode)`

1. `get_chip_version` reads eFuse through `esp_phy_efuse_get_chip_ver_pkg`
   (`0x60007050`). `pwr_limit_force` builds the per-rate power caps (see
   [TX power](#tx-power-limits-and-regulatory-control)).
2. `phy_get_romfunc_addr` sets up the table.
3. `register_chipv7_phy_init_param` parses the 128-byte init data into
   `phy_param`.
4. Calibration data check:
   - `phy_rfcal_data_check` checks the stored blob.
   - In mode NONE, a failed check switches the mode to FULL.
   - In mode NONE, `rf_cal_data_recovery` copies stored results back.
     It copies 236 bytes from offset `0x12C` of the buffer it is
     given, plus two 16-bit values, into libphy state. Which buffer
     that is (blob or libphy copy) is not settled.
5. `rf_init` brings up the analog side.
   - Clocks and PLLs: [phy_bbpll_cal] polls `I2C_MST_ANA_CONF0`
     (`0x6000E040`) bit 24, `BBPLL_CAL_DONE`. `i2c_bbpll_set` writes
     `blk 0x66`.
   - regi2c: `bias_reg_set` writes `blk 0x6A`; [open_i2c_xpd],
     [i2cmst_reg_init] and [phy_i2c_init1] configure the master and
     `blk 0x69`; `phy_i2c_init2` writes `blk 0x67` and `blk 0x62`.
   - FE: [fe_reg_init], [fe_i2c_reg_renew]. The pbus is set to debug
     mode, TX and RX are powered off and the DCO is preset.
   - Temperature: `tsens_read_init_new` uses `SENS` `0x60008850` and
     `0x60008904`, plus `RTC_CNTL` `0x60008034`.
   - Filter RC calibration: `rc_cal` through `get_rc_dout`
     (`blk 0x6A`, `blk 0x64`, `blk 0x61`).
   - RF PLL: `set_chan_freq_hw_init` measures a bias reference with the
     SAR (`get_bias_ref_code`), tunes the PLL to an initial channel
     (`get_rf_freq_init`) and fills the frequency-hop memory
     (`freq_i2c_data_write`, `I2C_ANA_MST` `0x6000E0C4`–`0x6000E12C`).
     It also touches `0x6003509C`.
6. `bb_init` brings up the baseband and runs the calibrations (next
   section).
   - BB/AGC: [phy_reg_init], [enable_agc], `phy_rx_table_init`
     ([write_gain_mem]), `rfrx_sat_rst` (`0x6001C05C`, `0x6001C068`),
     `rx_11b_opt`, `phy_set_tx_seed` (`0x6001C400`).
   - The final step is `chip_v7_set_chan` to the default channel.
7. `get_temp_init` records the reference temperature.
8. Unless the mode is NONE, `rf_cal_data_backup` writes the results into
   `cal_data` and stamps `phy_get_rf_cal_version`.
9. `chip_v7_set_chan_offset` applies the frequency offset
   (`phy_freq_correct`: FE `0x60006064`–`0x60006090`, `0x6001C850`,
   `0x6001CC98`, `0x6001D030`) and retunes.

The mode handling is read from branches on the third argument [static]:

- mode NONE (1): no measurement loops whose results are stored;
  everything is restored.
- mode PARTIAL (0): the stored data is checked against fresh
  measurements (`phy_rfcal_data_check_value`, which compares IQ values
  and temperature).
- mode FULL (2): everything is measured.

Which steps PARTIAL skips is not yet resolved.

### `phy_wakeup_init`

`ram_phy_wakeup_init` replays the state without measuring.

- BBPLL: [phy_bbpll_cal].
- regi2c: `bias_reg_set`; `phy_i2c_bbtop_wakeup` reads `blk 0x67` and
  calls `phy_i2c_init2`; [open_i2c_xpd], [phy_i2c_init1],
  [fe_i2c_reg_renew].
- FE: [set_pbus_reg], [fe_reg_init], [fe_txrx_reset],
  [tx_pwctrl_bg_init].
- TX power: [write_txrate_power_offset] and the Wi-Fi and BT
  digital gains.
- BB/AGC: [phy_reg_init], [set_chan_reg], [enable_agc].
- Frequency: it turns hardware frequency set off and on, waits for it,
  and calls [write_chan_freq].
- ROM-side MMIO: `rom_phy_wakeup_init` uses `0x6000E130` and APB_SARADC
  `0x60040058`.

The IDF wrapper `phy_wakeup_init` adds `get_rf_freq_init`, which retunes
the PLL with the cap search, and [pkdet_vol_start], [write_chan_freq].

### `phy_close_rf` and `phy_xpd_tsens`

- `ram_phy_close_rf` reads the temperature, then [phy_xpd_rf], which
  writes `SYSCON_WIFI_BB_CFG_REG` `0x6002600C`.
- It writes `blk 0x67` (RF top power-down), runs [phy_bbpll_cal] and
  turns hardware frequency set off.
- `phy_xpd_tsens` releases the temperature sensor.

### Periodic tracking

`phy_param_track_tot` runs from the 1 s timer:

- [tsens_temp_read] reads the temperature.
- `rfpll_cap_track`: if the temperature moved, `rfpll_cap_correct`
  re-reads the VCO cap from `blk 0x62` and rewrites the cap memory
  (`0x6000E0C0`, `0x6000E0C4`, `0x6000E148`).
- `ulp_code_track` adjusts `blk 0x61`.
- [wifi_track_tx_power] calls `ram_txpwr_cal_track`, which recomputes TX
  gain from the temperature delta (`ram_temp_to_power`).

## Calibration steps

Open-loop means fixed writes. Closed-loop means the written values
depend on what was read back. All calls below are from the `bb_init` and
`rf_init` trees in libphy [static].

| Step | Functions | Measures | Writes | Loop |
| --- | --- | --- | --- | --- |
| BBPLL lock | [phy_bbpll_cal] | `BBPLL_CAL_DONE` in `0x6000E040` | nothing; waits | closed (wait only) |
| RC filter | `rc_cal`, `get_rc_dout` | RC code from `blk 0x6A`, `blk 0x64` | filter trim in regi2c | closed |
| Digital LDO | `phy_dig_ldo_cal` | `blk 0x69` | `blk 0x6D` | closed |
| Supply voltage | `phy_get_vdd33` | VDD3P3 via SAR2 ([get_sar2_vol]) | TX power offset (`txpwr_offset`) | closed |
| RF PLL band | `rfpll_cap_init_cal`, `restart_cal`, `wait_rfpll_cal_end`, `read_pll_cap` | VCO cap code chosen by the PLL's own search (`blk 0x62`) | cap memory in `I2C_ANA_MST` | closed (hardware search) |
| RX DC offset | `set_rx_gain_cal_dc`, `pbus_rx_dco_cal_1step`, `rxdc_est_min` | DC estimate per RX gain step ([dc_iq_est]) | RX gain memory ([write_gain_mem]) with DC codes | closed |
| RX IQ | `set_rx_gain_cal_iq`, `rfcal_rxiq` | IQ mismatch of an internal tone in loopback (FE `0x60006140`–`0x60006174`) | IQ correction (FE `0x6000607C`) | closed |
| TX DC (LO leakage) | `txdc_cal_init`, `txdc_cal_v70`, `bt_txdc_cal` | residual carrier via pbus readback | TX DC registers through pbus | closed |
| TX IQ | `txiq_cal_init`, `rfcal_txiq`, `txiq_cover`, `txiq_get_mis_pwr` | image power of a TX tone in loopback | `txiq_set_reg` (FE `0x6000607C`) | closed |
| PA cap tuning | `tx_cap_init`, `rfcal_txcap`, `get_power_atten` | tone power per cap setting | `blk 0x6B` | closed |
| Power detector | `pwdet_code_cal`, `pwdet_ref_code`, `get_tone_sar_dout` | SAR reading of the on-chip power detector with a tone | reference codes in `phy_param` | closed |
| TX power control | `tx_pwctrl_init`, `tx_pwctrl_init_cal`, `rfcal_pwrctrl` | detector output against target per gain index | gain tables (`tx_gain_set`, [set_tx_gain_mem]) | closed |
| RX gain table | `phy_rx_table_init`, `set_rx_gain_table`, `gen_rx_gain_table` | uses temperature ([code_to_temp]) and the DC/IQ results | RX gain memory | mixed |
| RX saturation | `rfrx_sat_rst`, `phy_check_rx_sat` | AGC flags `0x6001C08C` | AGC thresholds | closed |
| 2448 MHz spur | `phy_2448m_spur_pwr`, `spur_coef_cfg_new` | IQ-estimator power near the spur | NRX spur filter (`0x6001CC48`, `0x6001D014`, `0x6001D018`) | closed |
| Noise floor | `noise_check_loop`, [check_noise_floor], [noise_floor_auto_set] | AGC noise measurement (`0x6001C018`, `0x6001C050`, BB `0x6001D044`, `0x6001D050`) | CCA / noise-floor setting | closed, runs at run time from libpp |
| Temperature | `tsens_read_init_new`, `tsens_dac_cal_new`, [tsens_temp_read] | sensor code (`SENS` `0x60008850`) | reference temperature; tracking | closed |
| PLL tracking | `rfpll_cap_track`, `rfpll_cap_correct` | temperature, VCO cap | cap memory | closed |
| TX power tracking | `ram_txpwr_cal_track` | temperature | TX gain | closed (open-loop formula on a measured input) |

Notes:

- The TX-side steps run `start_tx_tone_step` / `stop_tx_tone` (FE
  `0x60006000`, `0x60006040`–`0x60006050`, `0x600061E4`) with the pbus in
  debug mode [static]. The RF stage and PA lines are on in the steps that
  use a tone, at one and the same PA code [measured: pbus log of
  `20261221-154324-snap`]. How much leaves the antenna was not measured.
  Treat full calibration as emitting.
- `bt_tx_gain_init` runs BT TX DC, TX IQ and power control in the same
  pass, even for a Wi-Fi-only build [static].

## Channel switching

`phy_change_channel` → `set_chanfreq` → `chip_v7_set_chan` [static]:

`phy_change_channel` takes the centre frequency in MHz as a 16-bit
first argument and the secondary-channel offset as a signed byte in the
fourth. The second and third arguments are not used. `set_chanfreq`
converts MHz to a channel number with [mhz2ieee] (slot 23: 2484 gives
14, up to 2483 gives (f − 2407) / 5) and passes the channel to
`chip_v7_set_chan` [static].

1. Under `phy_enter_critical`: [disable_wifi_agc], `force_txrx_off`
   (FE `0x60006110`).
2. `set_channel_rfpll_freq`:
   1. [chan_to_freq] maps channel to MHz. Channels 1–13 are
      2412 + 5·(ch−1); channel 14 is 2484. Other numbers print an
      error. [static, `rom_chan_to_freq`; external, IEEE 802.11]
   2. `set_rf_freq_offset` and `set_rfpll_freq` compute and write the
      divider.
   3. `set_chan_freq_sw_start` arms the hardware sequence (`I2C_ANA_MST`
      `0x6000E0C4`, `0x6000E150`, `0x6000E170`) and waits for it.
      It then reads back the cap.
3. [bb_bss_cbw40] sets the 20/40 MHz mode. `chip_v7_set_chan_misc`
   loads the RX gain memory, [set_chan_reg] and [wifi_set_tx_gain].
4. Extra cases: `chan14_mic_cfg` handles channel 14 and `phy_11p_set`
   writes `blk 0x67`.
5. [enable_wifi_agc], `phy_exit_critical`.

Divider formula, from `libphy.a(phy_rfpll.o) rfpll_set_freq` [static]:

- Inputs: the channel frequency f in MHz plus an offset in kHz.
- The crystal selector picks f_xtal = 26, 32 or 40 MHz. The Cardputer
  ADV uses 40 MHz [hypothesis; check the eFuse or the boot log].
- ratio = 4·(1000·f + offset_kHz) / (3000·f_xtal) − 32.
- The result is three bytes in 8.16 fixed point: the integer part, then
  two fraction bytes of 8 bits each.
- `write_rfpll_sdm` writes the three bytes to `blk 0x63` registers 3, 4
  and 5. It brackets them with writes to register 0 of the same block.

Example: f = 2412, f_xtal = 40 gives ratio 48.4, so the integer byte is
48. The factor 4/3 suggests that the VCO runs at a multiple of the
channel frequency or that the reference is divided [hypothesis].

After the divider, `restart_cal` toggles bits in `blk 0x62` registers 0
and 1 to start the PLL's band search. `wait_rfpll_cal_end` polls
`blk 0x62`, and `read_pll_cap` reads the selected cap. This part is
closed-loop.

The hardware hop path (`freq_i2c_write_set`, `wr_rf_freq_mem`) fills
`I2C_ANA_MST` `0x6000E0C4`–`0x6000E12C` with prepared regi2c commands.
`set_chan_freq_sw_start` then triggers them, so a channel change can
complete without per-byte software writes [static; the mechanism is
[hypothesis]].

## TX power limits and regulatory control

PHY init data is `esp_phy_init_data_t`, 128 opaque bytes
(`esp_phy/include/esp_phy_init.h`) [header]. The S3 default is in
`esp_phy/esp32s3/phy_init_data.c`. It is not copied here; flagged for a
decision. Field meaning, from the open C and from
`register_chipv7_phy_init_param` [static]:

| Bytes | Meaning | Evidence |
| --- | --- | --- |
| 0–1 | two signed values copied to `phy_param` and passed to [set_chan_reg] | [static] |
| 2–15 | 14 per-rate target power caps, unit 0.25 dBm. Each is clamped against a built-in per-rate cap, then stored in `phy_param` | [header] `PHY_TX_POWER_OFFSET` 2, `PHY_TX_POWER_NUM` 14, `LIMIT(CONFIG_ESP_PHY_MAX_TX_POWER * 4, …)` in `phy_init_data.h` and `phy_init_data.c`; [static] |
| 18 | single byte stored next to the caps | [static] |
| 19–69 | per-channel tables, 14 entries per group | [static] layout; meaning [hypothesis]: per-channel power reduction or offset for regulatory edges |
| 70–76 | two 15/16-bit values and three bytes used by [set_chan_reg] | [static] |
| 125 | "supports multiple bins" flag | [header] `PHY_SUPPORT_MULTIPLE_BIN_OFFSET` |
| 126 | init data type: DEFAULT, SRRC, FCC, CE and others | [header] `PHY_INIT_DATA_TYPE_OFFSET`, `phy_init_data_type_t` |

The power path:

- `pwr_limit_force` and the clamp in `register_chipv7_phy_init_param`
  enforce a built-in per-rate maximum. The init data can only lower it.
  The built-in table is in libphy code; flagged, not copied.
- `CONFIG_ESP_PHY_MAX_WIFI_TX_POWER` (10–20 dBm) scales all 14 caps
  [header].
- `ESP_PHY_REDUCE_TX_POWER` lowers all caps after a brownout reset
  [header].
- Country selection maps a code to an init-data type and reloads the
  whole 128 bytes from a multi-bin partition
  (`esp_phy_update_country_info`) [header]. The map is in `phy_init.c`.
- At run time libnet80211 sets a global maximum through
  `phy_set_most_tpw`, which calls [wifi_set_tx_gain]. Per frame the
  path is `ram_wifi_set_tx_gain` → `ram_get_chan_target_power` →
  `ram_get_rate_fcc_index` [static]. The API scale is 0.25 dBm
  (`esp_wifi_set_max_tx_power`, `esp_wifi.h`) [header].

## Calibration data

- `esp_phy_calibration_data_t` is 4 bytes of version, 6 bytes of MAC and
  1894 opaque bytes: 1904 bytes in all (`esp_phy_init.h`) [header].
- IDF stores it in NVS namespace `phy` under three keys [header,
  `phy_init.c`]:
  - `cal_data` holds the blob;
  - `cal_mac` holds the station MAC, checked on load;
  - `cal_version` holds `phy_get_rf_cal_version() & ~BIT(16)`, checked
    on load.
- libphy keeps its own copy. `rf_cal_data_backup` fills the blob through
  `phy_rfcal_data_sub`. `rf_cal_data_recovery` restores a 236-byte
  region starting at offset `0x12C` of its argument. `phy_rfcal_data_check` verifies a
  checksum over the blob [static].
- The internal layout beyond these offsets is unknown.
- Mode NONE is used after deep sleep. A failed check promotes it to
  FULL. A load failure always means FULL [header].

## Feasibility

Looks like a fixed sequence that a replay could reproduce:

- the clock and power-domain gates (SYSCON, RTC_CNTL) — these are
  documented in headers;
- `register_chipv7_phy_init_param` and the static register setup in
  [fe_reg_init], [agc_reg_init], [bb_reg_init] and [phy_reg_init];
- the regi2c bias and RF-top init (`bias_reg_set`, `phy_i2c_init1`,
  `phy_i2c_init2`);
- `ram_phy_wakeup_init`. Its job is to restore state without measuring,
  which is close to a replay by design;
- `phy_close_rf`;
- RX gain memory contents, as long as the DC codes come from a stored
  calibration.

These need real closed-loop code:

- the RF PLL band search and its temperature tracking. The cap code
  depends on the chip and the temperature. A replayed cap may lock on
  the wrong band.
- RX DC offset and RX IQ. Both depend on the chip and on the gain
  step, and RX sensitivity depends on them.
- TX DC, TX IQ, PA cap, power detector and power control. These are
  needed only for TX, but every one of them is closed-loop.
- the noise floor and CCA loop. libpp runs it at run time.
- the BBPLL lock wait and the RC and LDO trims. Each is short, but each
  depends on the chip.

A staged plan follows from this [hypothesis]:

1. Capture one board's register and regi2c state after Espressif's full
   calibration (the oracle).
2. Bring up RX with the static sequence and the captured
   calibration-dependent values. Accept that this ties the image to one
   board.
3. Replace the PLL band search first. It is hardware-assisted (start,
   poll, read), so it is small.
4. Then RX DC/IQ, then the TX steps, before any transmission.

## Our receive PHY

`targets/s3/radio/phy/` brings the radio up for receiving without
libphy and without any ROM PHY function. It is in `make test` as
`test_s3_phy`, against a register model. It is not yet called by the
firmware.

| File | Content |
| --- | --- |
| `analog.c` | regi2c driver: block gates, host choice, bounded busy poll |
| `measured.c` | measured fixed values, one table per step |
| `phy.c` | the steps, each its own function |
| `ladder.c` | our own receive gain ladder |
| `rxcal.c` | receive calibration: filter trims, RX DC loop, gain memory |
| `txpower.c` | transmit set-up and off path, empty unless switched on: [Transmit path](#transmit-path) |

Size on the S3 (`-Os`): `phy.o` 3153 bytes, `rxcal.o` 2400, `ladder.o` 194,
`analog.o` 519, `measured.o` 1512, mostly tables. `txpower.o` is empty, or
2666 with its switch on. No BSS: all state is in the
caller's `phy_t`.

### Order of steps

1. Power on: Wi-Fi power domain, then a known state, see "A start from a
   known state". Reset the analog master's frequency-hop module:
   `0x6000E130` bit 17 low, then high.
2. BBPLL: power, temperature-sensor and analog-master fields, then wait
   for `BBPLL_CAL_DONE` (`0x6000E040` bit 24).
3. Static analog state: bias, BBPLL, RF top, RF PLL, RX front end
   (`blk 0x64`, read back after writing).
4. RF PLL. Once per start the PLL finds its own current at 2437 MHz,
   and the code fixes it. Then, on the start channel: divider, the PLL's
   own band search, and a walk over the lock-detector flags to the middle
   of the lock window. A search without a window is repeated twice at
   most, and `pll_retries` counts it.
5. Static digital state: FE, AGC, 11b and NRX receivers, BT words the
   receive path shares, hop memory.
6. Receive calibration, see below. It needs no input.
7. Temperature reading.
8. Tune: RF PLL again, our cap, current and divider into the hop
   module's memory, the per-channel words, then start the hop module and
   check the channel it reached. At the end the PLL must hold our values
   and show no lock flag, else the tune returns `PHY_NO_LOCK`.
9. `WIFI_BB_CFG` bits 1 and 28.

Every poll has a bound. A timeout returns `PHY_TIMEOUT`.

### A start from a known state

A start should not depend on what used the modem before it. What the old start
left open [code]:

- After a chip reset `0x6000E0C4` bit 25 is 0 [measured], so the Bluetooth core
  owned the channel during the first two searches, and the hop module can write
  the PLL.
- The resets lasted a few bus cycles, and bits 10 and 12 of `0x60026018`,
  Bluetooth's low-power part [header], were never set.

Now all of bits 13:9 and 4:0 are held for 10 us with the clocks running, the
clocks are closed as a chip reset leaves them, and the resets are released.
Software takes the channel before the clocks open again, and keeps it through
every search. The first write after the clocks open holds the transmitter, which
the reset may have let go ([ble.md](ble.md#holding-and-releasing-the-transmitter)). The Bluetooth core gets it back after the PLL check.

If a start still ends in `PHY_TIMEOUT`, `PHY_NO_LOCK`, `PHY_NO_HOP` or
`PHY_CAL_FAILED`, `phy_start` takes the bias and the modem's power domain away
for 5 ms and begins again, once. `restarts` is 1 then, and `pll_retries` counts
the searches of both. No device run has needed it yet.

**This is not a proven cure.** Two short series lost the lock: loads 2, 3, 11
and 12 of `20261222-045907-dddddddFx10` and load 6 of `20261222-045619-d2a`. In
both, the modem clocks were open before the start, and 170 starts with closed
clocks were good, so the clocks looked like the cause. That is not proven any
more: in the same place the old start was then good in 150 of 150
(`20261222-051555-egx150`) and 100 of 100 loads (`20261222-051847-dx100`)
[measured]. Over all chain runs up to `20261222-052118-ex16` it is 4 bad of 568
with open clocks and 0 of 246 with closed ones, which chance alone gives in one
case of four. **The cause is unknown.** In the 496 loads since
`20261222-051555-egx150`, 346 with the old start and 150 with this one, no lock
was lost. The known state stays because it is right by itself, and the restart
covers what we do not understand. `restarts` tells of one start only: whoever
calls `phy_start` should add it to a total that can be read, so that a lost lock
is seen in use.

What the logs say about the other suspect, the PLL's own current:

- It rises as the chip warms up: 4, then 6, then 7, with changes near 13 and
  16 °C on the scale without the chip's offset. Around a change neighbouring
  starts differ, 6 and 7 in turn for about 4 s (`egx150`, loads 75 to 82).
- The lock window does not get narrow or unsteady there. In all 436 logged
  starts it is 8 to 10 codes wide, and no walk met a flag out of order.
- `20261222-031623-pll-3` changed its current between neighbouring starts 802
  times and lost no lock. It also found a window of 8 or 9 codes for every
  current from 0 to 15 at 2412, 2437 and 2480 MHz. So no choice of current
  is wrong by itself [measured].
- The four lost starts of the first series lie between 13.6 and 15.8 °C on that
  scale, the one of the second near 13 °C. About 200 good ones lie in the same
  range, so temperature alone does not explain them either.
- Six more runs of 16 loads (`20261222-052039-ex16` to `20261222-052356-ex16`)
  were good, but the chip was warm, with current 7 throughout. They say nothing
  about a change of current. That idea is not confirmed, and not refuted.

Their logs hold only the status. It had two sources in the code of that time:
three searches in a row without a window, or one failed check after the hop
start. Three rules narrow both [code]:

1. The PLL chooses its current in the search at 2437 MHz. It is read as soon as
   that search is done and held from then on. Before, a whole window was walked
   while the PLL could still change its mind.
2. A walk that fails is repeated with the same current, written again. Each
   current has a window, so a new choice is not needed. A restart makes one.
3. The Bluetooth core gets the channel only after the PLL check. If the check
   fails, the hop start is repeated once, and `hop_repeats` counts it. A failed
   tune leaves the channel with software. What the core does to the PLL after
   the hand-over is no longer seen by this check.

`20261222-060157-hx150` ran 150 loads with these rules, all but the first after the modem
clocks had been opened [measured]:

- All 150 starts were good: no repeated search or hop start, and no restart.
- The PLL's current was 4 in 3 starts, 6 in 79 and 7 in 68, while the chip
  warmed up from 27.5 to 34.0 °C. So the run passed both changes of current.
  Each window was one seen before with that current, 8 to 10 codes wide. On
  channel 1 the cap was `e3` or `e4`, `e0` and `de`.
- 1 ms after the start, with the channel back at the Bluetooth core, the PLL
  still held cap, current and divider, without a lock flag. Bluetooth was not
  in use, so this says nothing about a core that hops.

The run does not explain the locks that were lost earlier. The code before these
rules had lost none in its last 496 loads either, so 150 good starts are no proof of
a cure: they put the rate below 2 % (at 95 %). Neither the repeats nor the restart were
needed, so on a device they are untested. The cause stays unknown, and
the restart covers it.

Which steps may emit RF: none.

- The receive calibration uses the pbus command port (FE `0x60006104`),
  which can force RF power lines including the TX ones. It only
  commands blocks 0 to 3, the receive lines. It never writes blocks 4
  and 5, the TX gains: it reads them back and refuses to run unless they
  are zero. The host test fails on any command to a TX block, on the TX
  clock and, while the pbus is in manual mode, on any write outside the
  five words the loop needs.
- No step enables loopback or a test tone. The host test fails on the
  loopback bit (`blk 0x67` reg 0 bit 6).
- The regi2c writes are static values for bias, BBPLL, RF PLL, RF top,
  RX front end and `blk 0x6B`, plus the RF PLL search. The PA cap
  registers (`blk 0x6B` regs 1 and 2), which libphy finds with a TX
  tone, are not written.

libphy, by contrast, runs TX DC, TX IQ, PA cap, power detector and
power control with `pbus_xpd_tx_on` in its init. Its RX IQ step also
enables loopback.

### Receive calibration

None of this uses a transmit path, the PA or a tone.

**Filter trims.** The eight RF-top trims (`blk 0x67` 0x14–0x17, 0x1c–0x1f)
are 6-bit codes. libphy derives them from a measured RC code [static:
`rc_cal`]. `rxcal_filters` sets all of them to 32, the middle of the range,
for two reasons:

- We have no rule of our own. `20261222-005456-survey-2` looked for one in the
  receiver noise. Its result does not count: the control repeated within
  2.6 %, the limit was 1 %. As a record only: no setting from 2 to 60 moved
  the noise power by more than 0.6 %, so noise offers nothing to steer by.
- libphy's constants stay out of the repository.

What the fixed value costs in reception is not measured yet.

**Gain ladder.** See its own section below.

**RX DC.** Each gain memory entry holds a gain code and the codes of two
DC DACs for I and for Q. DAC 1 sits before the baseband gain stages, DAC 2
behind them. Over ten logged runs the gain codes never changed, DAC 1
moved by up to 4 codes and DAC 2 by up to 7 [measured]. DAC 1 depends only
on the front-end gain, DAC 2 only on the set of baseband stages: the 830
entries of those runs show no exception [measured].

`rxcal_dc` finds the codes with the RF PLL on 2484 MHz, above the channels
in use:

1. DAC 1 at the lowest gain. Switching the first baseband stage changes
   only what comes from before it, so the difference is DAC 1's part.
2. DAC 2 for every set of stages, from the mean itself.
3. DAC 1 for the other front-end gains, from the mean at two stages. An
   error of step 1 is in every later code and cancels.

Each search measures the estimator at two codes first. The size and sign
of the DAC's effect are therefore results, not assumptions. A
measurement averages four estimates with a variance of at most 1024. When
a signal is on the air it repeats, up to twelve times. It fails with
`PHY_CAL_FAILED` when a DAC has no effect, the air is never quiet enough or
more than three codes of offset stay. The Wi-Fi baseband is enabled
during the loop, as in the reference (`20261221-154324-snap`). The pbus,
the receive clock, the AGC word and the baseband enable go back to their
former state on every path.

**No pass per channel.** The offset at the highest gain moves with the
channel. On channel 1 DAC 2 needs about 8 codes less for I and 7 less for Q
than on 2484 MHz, 5 for Q with three stages (`20261221-233743-nab-1`)
[measured]. A second search of DAC 2 on the tuned channel took 4 to 7 ms and
168 bytes. It did not bring back any lost beacons in that run, so it is not
in the code.

**Gain memory entry** [static], checked bit for bit against 830 logged
entries apart from the IQ field, which we write as zero:

| Word | Bits | Content |
| --- | --- | --- |
| low | 31:17 | gain code: front end 14:8, stages 7:3, fine step 2:0 |
| low | 16:8 | DAC 1 I |
| low | 7:0 | DAC 2 I, bits 8:1 |
| high | 31 | DAC 2 I, bit 0 |
| high | 30:22 | DAC 1 Q |
| high | 21:13 | DAC 2 Q |
| high | 12:8 | RX gain correction, signed, 1/64 per step |
| high | 7:2 | RX phase correction, signed, 1/128 rad per step |

The lowest front-end bit also drives bit 0 of the baseband line [static:
`rom_pbus_set_rxgain`]. The DC loop leaves that bit clear, so a ladder may
only use even front-end bytes.

**IQ correction word**, FE `0x07c` [static: `rxiq_set_reg`, `txiq_set_reg`,
`rom_iq_corr_enable`, `set_rx_gain_cal_iq`]:

| Bits | Content |
| --- | --- |
| 28 | RX correction comes from the gain memory entry [hypothesis] |
| 27 | RX correction on |
| 26:21, 20:16 | RX phase and gain, same steps as in the entry |
| 12, 11 | the same two bits for TX |
| 10:5, 4:0 | TX phase and gain |

libphy clears bit 28 while it searches with the fields of the word and sets
it afterwards. The RX fields then still hold the last search result. So the
entries most likely carry the correction in use. Zero is neutral: the
fields are signed, and libphy writes zero in the entries from `0x53` on. On
this board libphy finds a gain of −0.27 dB and a phase of 0.5 to 1 degree.
Without correction that leaves an image at about −35 dB.

**pbus** [static: `rom_pbus_force_test`, `rom_pbus_rd_addr`,
`rom_pbus_rd_shift`]. Command word FE `0x104`: bit 0 manual mode, bit 1
start, bits 4:2 block, bits 14:6 value, bits 16:15 register. Busy is FE
`0x110` bit 31. Block 0 is the front end, block 1 the baseband power and
gain, blocks 2 and 3 the DC DACs for I and Q, blocks 4 and 5 the TX gains.
The lines read back at FE `0x118`–`0x124`. All four words are zero after
modem power-on [measured].

**Not needed for receiving.** FE `0x014`–`0x030` are TX digital gains
[static: `rom_bt_tx_dig_gain`, `ram_wifi_tx_dig_gain_reg`]. The PHY no
longer writes them.

The estimator works without the TX digital clock, which libphy also turns
on here (`20261221-225803-rxcal-1`) [measured]. One assumption is open
[hypothesis]: the gain memory entries above the Wi-Fi ladder (index `0x53`
on) are not used for Wi-Fi. No received header shows a higher index than
82 (228 raw headers) [measured].

**AGC index.** Byte 23 of the RX header holds the gain index the AGC
chose. From −28 to −74 dBm the RSSI falls by 1 dB per index. Index 82 is
the highest and is reached at about −83 dBm; below that only the digital
level falls [measured, 228 raw headers].

### Gain ladder

The AGC counts in an index from 0 to 82 and expects 1 dB per index. Which
bits give which gain is not documented. `ladder.c` holds our own answer. No
gain code or gain value in it comes from a library table.

**Measurement** (`20261222-005456-survey-2`) [measured, one board]. A
reference gain and a test gain alternate every 50 µs while any signal is on
the air. When the reference reads the same before and after, the ratio of
the two noise-free powers is the gain. Nothing is decoded or sent. A value
counts with at least three rounds within 1 dB.

- The seven front-end bits are not a binary weight. 49 even bytes were
  measured with and without three stages. They span 29 dB.
- Baseband sets, in dB: `01` 6.1, `03` 12.1, `13` 18.0. Fine steps 1 to 5:
  1.0, 2.0, 3.0, 4.0, 4.9. Codes 6 and 7 add nothing over 5.
- Byte gain, stages and fine step add up within 0.5 dB.
- The gain is there 3 µs after a change, and the gain memory with a forced
  index gives the same gains as the lines set by hand, within 0.4 dB in
  the median of each half of the index range.

**Rule.**

1. Top. Index 82 is the strongest setting at which receiver noise plus a
   signal 5 dB above it (what 6 Mb/s needs) stays 12 dB below ADC full scale.
   Full scale is half the highest power reading of a clipped input, 250055
   units². The noise may then be 3790 units². The strongest measured
   setting below that is `7e/13/5` with 1960 units².
2. Each lower index is 1 dB less, to within 0.6 dB.
3. Front end: only bytes with bit 4 set. With bit 4 clear the gain of some
   settings falls by 1 to 2 dB for stronger signals, for a reason we do not
   know.
4. Of these, the fewest bytes that keep the noise at least 32 dB below the
   wanted level (12 dB below full scale), or within 2.4 dB of the best
   possible choice. A lower front-end gain is taken when it is enough.
5. Within one byte the nearest stage set and fine step.

| Index | Front end | Gain against `7e` |
| --- | --- | --- |
| 59–82 | `7e` | 0 dB |
| 54–58 | `7a` | −4.8 dB |
| 41–53 | `70` | −18.2 dB |
| 37–40 | `50` | −22.6 dB |
| 0–36 | `34` | −29.0 dB |

The ladder ends at index 30, the weakest gain that counts. Below it the
entry repeats. By the noise level, a constant signal then reaches full
scale at about −25 dBm.

**Against the captured values** (`20261222-033842-ob-n1`) [measured, one
board]. One image switched between the captured ladder with its trims and
ours with fixed trims, 80 pairs of 3 s dwells, channel 1, own DC codes in
both. The rule was written before the run: the loss may grow by at most
0.05, error included.

| Network | Delivery, captured | Delivery, ours | Added loss | RSSI, captured | RSSI, ours |
| --- | --- | --- | --- | --- | --- |
| weaker | 0.979 | 0.977 | +0.0025 ± 0.0029 | −82.3 | −80.1 |
| second | 0.984 | 0.989 | −0.0050 ± 0.0025 | −77.5 | −75.8 |

Our ladder and fixed trims pass: they deliver as much as the captured
values. Two earlier runs of the same comparison were not valid and do not
count.

With our ladder the RSSI reads 1.7 to 2.2 dB higher. The reason is the top:
ours is 2 dB above the captured one while the RSSI constant stays the same.
In `20261222-012105-cmp-1` our ladder read 1.8 dB higher, and the same ladder
2 dB lower read within 0.1 dB of the captured one [measured]. Which of the two
is nearer the true level is not known.

**Open.** All received frames logged by our image used indices 62 to 82.
Below that the ladder rests on this measurement with a held AGC. The
gains are from one board. A gain error does not break reception, it makes
the RSSI wrong by the same amount.

### regi2c details [static]

- Gate bit cleared in `ANA_CONFIG_REG` (`0x6000E044`) to open a block:
  `0x61` 22, `0x62` 11, `0x63` 9, `0x64` 8, `0x65` 16, `0x66` 17,
  `0x67` 10, `0x68` 15, `0x69` 18, `0x6A` 13, `0x6B` 12, `0x6D` 14.
- Before each command `ANA_CONFIG2_REG` (`0x6000E048`) gets
  `(x & 0xfffe000f) | 0x1fe00`.
- Bit 26 of the command word is set on every command.

### Who uses the analog bus

| User | Registers | When |
| --- | --- | --- |
| PHY | `0x61` to `0x6D`; of the SAR block `0x69` only reg 6 bits 3:0, the sensor's range | in the radio's fiber and in `phy_tune` |
| `battery.c` | `0x69` regs 0, 1 and 2: trim of ADC1 | at the start of a burst, every 10 s |
| `vault_random.c` | `0x69` reg 7 bits 4:0: inputs of both ADCs | for one call, then put back |

All three use `analog.c` [code]. Before, battery and random source called two
routines at `0x40005D54` and `0x40005D6C`, which lie in the ROM's table between
its other PHY routines [header]. `tests/rom_radio.py` fails if a source or a
linked image names an address of the ROM's radio part again.

**One owner at a time.** There is no lock. Each user runs in a turn of the
scheduler, on one core and outside interrupts, and gives the turn back only
where no command and no change of a register is half done [code]:

- The radio's fiber gives it back in a delay or deep in a poll loop, but not
  while it waits for the bus (`phy_read` in `wifi/radio.c`).
- The battery uses the bus only inside `begin()`, which has no wait. Its burst
  goes on for 0.4 s afterwards, with the bus free.
- The random source never gives the turn back, and ends a battery burst first.

**Shared words.** `0x60008904` holds the ADC's clocks in bits 31:30 and the
temperature sensor's in bit 29. The battery put the whole word back at the end
of its burst. A radio start in between lost the sensor's clock, and
`phy_temperature()` then waited in vain. Now each user changes its own bits
only. On the device the sensor is lost after a burst of the old code and kept
after one of the new [measured: `20261222-060121-random`].
`vault_random` still puts whole words back, which is right as nobody else runs
in between.

**What the random source needs.** The generator takes two bits of noise per
clock of the RC oscillator from the SAR ADCs, more from the radio's fast ADC
while Wi-Fi or Bluetooth runs, and samples the RC oscillator itself. It should be
read at 500 kHz at most, and with one of the three on; the manual advises the
SAR ADCs also when the radio is on, as its ADC can saturate [external: ESP32-S3
reference manual, chapter 25]. From the analog side that is one register:

| `0x69` reg 7 | Meaning [header] | Set to |
| --- | --- | --- |
| 1:0 | test output to the RTC inputs | 0 |
| 2 | temperature sensor to the ADCs | 1 |
| 3 | RTC inputs | 0 |
| 4 | internal reference to the ADCs | 1 |
| 5, 7 | ADC1 and ADC2 to ground | as they were |

The rest is digital: ADC power (`0x6000883C` 30:29), clocks (`0x60008904`
31:30, `0x60040070`), control of ADC1 by the digital side (`0x60008834` 31),
both patterns on the reserved channel 10, and a trigger. We read one word in
100 us, 50 times slower than the limit, and hash 16 of them into 32 bytes.

- Radio off: SAR ADCs and RC oscillator, as before this change.
- Radio on: the same, and the fast ADC adds to it. We do not count on that.
- During a start: the PHY's reset does not cover the generator's clock, bit 15 of
  `0x60026014` [code]. The call sets that bit itself.
- A temperature reading that is under way while the source connects the sensor to
  the ADCs comes out right: 16 of 16 were equal to the readings before and after
  [measured, run below].
- ADC2 also belongs to the transmit power detector (PWDET) [external, chapter
  39]. We do not use that. Whoever does has to share it with this source.

**Before and after on the device** [measured: `20261222-060121-random`]. The
source with the ROM's routines and the one with `analog.c` took turns, 32832 raw
words each with the radio off, the sensor on and the receiver on:

- No call failed, no word repeated, and every register was put back.
- Ones and changes of each bit, all ones and equal neighbours lie within 3.0
  sigma of a fair coin for both. The chi-square of the bytes is 242 to 280, with 255
  expected.
- The new source also ran 194 times in the pauses of a PHY start. The start was good
  without a repeat, and the words were as good.
- ADC1 read 0 to 1320 with both, with means 4 to 7 counts apart.
- **ADC2 read 0 all the time, with both.** Either it does not convert, or
  `0x60040078` does not show it. So do not count on it as a source of noise.
  The change did not cause this.
- The battery read 4260 to 4268 mV with the old code and 4266 to 4270 with the new.

This shows that the change did no harm. It does not measure entropy: the
generator gives words that look random even from a poor source.

### Classification [measured]

Runs: start value of `I2C_ANA+0x0c0` 0:
`20261221-014525-full`, `20261221-020506-nohooks`; start value
`00315ddd`: `20261221-014538-nohooks`, `20261221-020508-nohooks`,
`20261221-020510-full`. Checked against the six 13-channel runs
`20261221-154117-sweep13` to `20261221-154209-sweep13` and the two
step-snapshot runs `20261221-154324-snap`, `20261221-154328-snap`.

| Class | Count | Meaning |
| --- | --- | --- |
| fixed | 147 | same at the end of init in all runs; written by an open-loop step |
| status | 43 | readouts, counters, PLL search flags; never written by us |
| unsettled | 24 | same in all runs, but written by a search, or not known to be written |
| varying | 24 | differs between runs |

The RX gain memory (190 indices) is unsettled: only two runs log it.

Corrections to the five-run picture:

- The start value of `I2C_ANA+0x0c0` is not a two-way switch. It is
  whatever the previous run left. The B runs started at 0, `00fb87e7`,
  `00fd87e7` and `00fe87e7`, and all fixed values but one held.
- The one that broke: `BB+0x004` bit 31 is set at the end of init in
  some runs. It is left over from the previous run. Now varying.
- The RF-top trims (`blk 0x67` 0x14–0x17, 0x1c–0x1f) do not follow the
  hooks. Five of six hooked B1 runs ended on 17/12/21, one on 16/11/20.
- FE `0x014`–`0x020` and `0x07c` do not follow the start value either.
- Classes are now given per field. A word with status bits can still
  hold fixed fields: `I2C_ANA+0x05c` bits 31:30 vary, but bits 15:0
  are `0x016a` in every run. Bits equal in all five runs at the end of
  init and different from the modem power-on value count as a fixed
  field. 33 of the status and varying words hold one. They are
  candidates; none is in the tables yet.
- Eight analog registers in blocks `0x62` and `0x63` are written inside
  `phy_i2c_init1`, not through the table, so the call logs miss them.
  The step snapshots show the reset value before and the end value
  after. Two of them (`0x62` 7 and 0x0c) are PLL search flags.

### Measured facts [measured]

- `0x62` regs 3, 4, 8 end at `7f 3f 00` (reset `71 2c 80`); regs 9 and
  0x0a end at `02 f0`; `0x63` reg 1 at `f3` (reset `a3`). All are
  written by `phy_i2c_init1` (`20261221-154324-snap`).
- FE `0x014`–`0x020` are written between `phy_i2c_init1` and the end of
  `agc_reg_init`; the TX rate power offsets are written in that window
  (`write_txrate_power_offset`). FE `0x024`–`0x030` are written after
  `phy_reg_init` (`20261221-154324-snap`). Hooked runs leave other
  values there than unhooked runs.
- `0x6003509C` is `0c800000` after init in all eight B runs. libphy
  sets it in `set_chan_freq_hw_init`, the hardware frequency-setting
  setup [static]. With it set, our code received nothing
  (`20261221-160038-b3-m2a`). Our tuning is in software, so it stays 0.
- NRX spur word `0x6001CC48` per channel, 1 to 13: `17043ed5 17043c95
  17043a58 1704381d 170435e5 170433ae 1704317b 17042f49 17042d1a
  17042aed 170428c2 1704269a 17042473`. The hop byte (`0x6000E14C`
  byte 3, `0x6000E168` byte 1) is `17` on channel 1 and `ff` on the
  others. Same in all six sweep13 runs.
- Hop memory per channel, f in MHz: `0x6000E0C4` bits 7:0 =
  2(f − 2400); `0x6000E150` bits 28:20 = f − 2144; `0x6000E168`
  bits 31:24 = f − 2400; `0x6000E170` bits 23:16 = 2(f − 2400). All 13
  channels (`20261221-154117-sweep13`).
- RF PLL divider into `blk 0x63` regs 3–5: n = f·2^16/30 − 32·2^16;
  matches all 13 channels.
- `blk 0x64` reads all zero before the PHY runs, so the PHY writes it.
  `blk 0x69` and `blk 0x6A` reg 4 read the same before and after, so
  they are not written by init (`20261221-153522-a1-pre1`).
- The hop memory at `0x6000E150`–`0x6000E170` holds a different value
  at every start (`pre` stage of every m2-rx run). libphy ends init
  with the whole words set; our tables set only some fields.
- FE `0x60006114` bit 23 resets the AGC, BB and FE `0x118`–`0x120`
  words and reads back as 0. Set at the end of `phy_start`, it undid
  everything written before (`20261221-160224-b3-m2b`).
- `0x6000E154` bits 27 and 29 come up set or clear at modem power-on
  (boot `0080261a`, `ac80261a` after modem power-on in
  `20261221-154324-snap`). A modem reset pulse (`SYSCON_WIFI_RST_EN`
  `0x2A1F`, and FE alone) does not clear them. While they are set,
  `0x6000E0c4` bit 31 is clear and CPU writes to these bits do not
  land. Writing the analog-master
  setup words (`0x040`–`0x060`) and the FE i2c renew bits did not clear
  it either (`20261221-182015-l1-ladder`, `20261221-182229-l2-ladder`).
- Its active-low reset, `0x6000E130` bit 17, clears it: `0x6000E154`
  read `ac80261a`, `3880261a` and `ac80261a` before and `0080261a` right
  after the pulse (`20261221-182404-x1-hopreset` to
  `20261221-182534-x3-hopreset`).
- [static] libphy pulses the same bit, low then high, when a frequency
  set stays busy for 1 ms.
- `0x6000E0c4` bit 31 reads back 0 after a write of 1 in these runs, so
  it is status, not a setting.
- Reading AGC or FE `0x114` words between PHY writes can stall the bus.
  A traced image hung inside `phy_start` twice
  (`20261221-161526-trace1`, `20261221-161820-trace2`).

### Device results

The comparison image runs our PHY and our MAC from RAM with a receive
calibration captured from Espressif's code on the same board (lab
only, not in the repository). It does not link libphy. Its check
refuses the libphy image.

Receiving runs, channel 6, 5 s dwell, three networks:

| Run | Delivery | RSSI median | Noise floor |
| --- | --- | --- | --- |
| reference `20261221-155753-b3-ref1` | 1.00 | −72 | −99 |
| reference `20261221-161044-b3-ref2` | 1.00 | −65 | −99 |
| reference `20261221-162124-b3-ref3` | 1.00 | −70 | −99 |
| ours `20261221-153605-a2-smoke` | 0.98–1.00 | −66 | −99 |
| ours `20261221-160635-bis1-62-030408` | 1.00 | −65 | −99 |
| ours `20261221-160926-bis4-all-pllfirst` | 1.00 | −65 to −64 | −99 |

When it receives, it hears the same networks with the same delivery
and noise floor. Its RSSI is within the spread of the reference runs
of the same hour.

Before the hop reset it did not receive reliably: 7 of 10 runs heard nothing on
any channel. In those runs the AGC and BB words read back at reset
values right after `phy_start`. The bisect of the new analog values
did not settle it. The image that received in
`20261221-160926-bis4-all-pllfirst` received nothing in
`20261221-161323-b3-m2-2` with one change only (FE `0x014`–`0x020`
written).

One pattern holds in all 16 runs with data, the causal runs included:
before the PHY ran, `0x6000E154` bits 27 and 29 were set (`a8` or `ac`
in bits 31:24) in all 11 silent runs and clear (`10`, `80`, `90`) in all
5 receiving runs. No other word read before the PHY separates them.

The causal test did not settle it: writes to those bits did not land,
and the outcome followed the start value (`20261221-174030-c1-bis4-ac`
to `20261221-174445-c6-m23-10`).

The cause is the frequency-hop module (see "Measured facts"). With its
reset pulse at the start of `phy_start`, all three runs that started
in the silent state received (`20261221-182404-x1-hopreset`,
`20261221-182452-x2-hopreset`, `20261221-182534-x3-hopreset`). The
deaf AGC and baseband are gone.

In those runs the receiver heard channel 1 and not channel 6, and in
the runs up to 16:09 it heard channel 6 and not channel 1. This was
the room, not the PHY. The Mac scan logged with every run shows that
the strong nearby AP changed channel: channel 6 from 15:35 to 16:24
(−31 to −44 dBm on the Mac), channel 1 from 17:40 on (−46 to −49).
After 17:40 channel 6 holds only networks at −88 to −93 on the Mac.
Our receiver and the reference read about 25–30 dB below the Mac, so
they hear nothing there.

### Tuning through the hop module

`phy_tune` now starts the hop module after the channel words: it pulses
`0x6000E0c4` bit 8, waits while `0x6000E168` bit 31 is set (bounded),
and reads the channel the module reached from `0x6000E170` bits
23:17, up to three tries. If the module does not reach the channel,
`phy_start` and `phy_tune` return `PHY_NO_HOP`. [static] This is the
order libphy uses for a software channel set (`set_chan_freq_sw_start`
in `phy_hw_freq.o`). Our code no longer writes `0x6000E170`; the
module sets it.

One image tuned 1 → 6 → 11 → 6 → 1 in a single run
(`20261221-190633-t1-tuneseq`, start `0x154` `10`;
`20261221-190802-t2-tuneseq`, start `ac`). Every tune returned
`PHY_OK` and `0x6000E170` held the channel. `0x6000E0c4` ended at
`c14228xx`, as in the reference. Each dwell heard what the channel
held then: four BSSIDs on channel 1 at delivery 0.98–1.00 and −73 to
−75 dBm in both channel 1 dwells, one network on channel 11 at −97,
and nothing on channel 6.

### Tuning by frequency for the Bluetooth receiver

`phy_tune_mhz` tunes to 2402–2482 MHz. It first sets `0x6000E0C4` bit 25
and waits 2 µs, so software and not the Bluetooth core chooses the
channel. libphy does the same before a software tune
(`ram_phy_dis_hw_set_freq`) [static]. Then it runs the same PLL step and
the same hop start as `phy_tune`, but writes only the frequency into the
hop module: no spur filter, hop byte, AGC or baseband word. `phy_tune`
clears bit 25 again. `phy_stop` sets it, so a start after a stop has it set
until the last tune of that start.

**The Bluetooth receiver sits 2 MHz above its channel.** The caller of
`phy_tune_mhz` must add 2 MHz for reception. With both sides of the
coexistence set up, the core heard 54, 55 and 53 good PDUs in three trials
tuned 2 MHz above the channel, and none on it or 1 MHz above, or 1 or 2 MHz
below (`20261222-031356-gain`) [measured].

The hop module carries the same number. `0x6000E0C4` has two four-bit fields,
19:16 and 23:20. libphy sets them to 2 and 4 (`set_chan_freq_hw_init`)
[static], and our table holds the same values. The core numbers frequencies
from 2402 MHz, the memory from 2400 MHz. So 2 leads to the channel itself and
4 to 2 MHz above it. 23:20 is the step for receiving: with 2 or 6 there the
PLL stood on the channel or 4 MHz above it, and nothing was heard
(`20261222-050540-hop`) [measured]. Reading: 19:16 is the one for
transmitting, and the receiver works 2 MHz beside the carrier [hypothesis]. Two things fit: the library's Bluetooth test tone tunes to the
channel itself (`bt_tx_tone`) [static], and reception needs the 2 MHz. When
software owns the channel (bit 25), the module adds neither step: the PLL
ends on the divider of the frequency asked for (`pll-3`) [measured].

Channel 39 then needs 2482 MHz, so that is where `phy_tune_mhz` ends. The PLL
locks up to 2484 MHz (`pll-3`) [measured], and the memory has entries up to
there. Channel 39 receives as the others do (`20261222-035013-middle`) [measured].

### Entries for the Bluetooth core's own tuning

In an advertising event or a connection 150 µs separate two packets, so
software cannot tune in between. `phy_hop_fill` prepares the hop module for
the core's own choice: a cap search per frequency, the entry, and a read-back
of its three words. Then it clears bit 25 of `0x6000E0C4`. The core
then hears on all three advertising channels and its PLL stands where the
entries say (`20261222-050540-hop`) [measured], run 8 in [ble.md](ble.md#device-plan-passive-reception).

It searches every frequency and does not interpolate. A search with a
hop start took under 0.96 ms (`20261222-041727-product`) [measured], so the
41 frequencies from 2402 to 2482 MHz that Bluetooth LE needs take about 35 ms,
once per `phy_start`. Interpolating between five searched ones would
save some 35 ms. Whether it is right is open: a window is about 9 codes wide,
which leaves 4 to each side. In one start the lines were at most one code
off (`20261222-050540-hop`) [measured]. One start is not enough.

`phy_divider` computes in 32 bits: 2484 · 2^16 fits. It needs no 64-bit
division from the compiler's library.

### PLL current, lock window and hop memory

**The hop module writes the PLL.** At a hop start it loads cap, mode and
divider from its own memory: 85 frequencies from 2400 MHz, three words
each. Word 0 holds the cap's low byte in bits 7:0 and `0x62` reg 2 in bits
15:8, word 1 the divider, word 2 zero. Our image changed one entry (cap 5
or 6 lower, divider 1 MHz higher), started the module and read the PLL. On
channels 1, 6, 11 and 13 the PLL took both changed values, and the old
ones again when the entry was put back (`hop_write` in
`20261222-023811-pll-short-1`) [measured]. The third byte of word 0 is a
transmit power correction for Bluetooth [static, `bt_txpwr_freq`]; we
write 0.

A CPU write to the memory: address in `0x6000E0C4` bits 7:0, data in
`0x6000E148`, then a pulse of `0x6000E0C4` bit 9. Reading: address, then
`0x6000E0C0`.

The memory outlives a chip reset and 5 and 100 ms without the modem power
domain: no word differed (`20261222-023300-pll-1`) [measured]. So every run
up to this one used entries that libphy had written earlier. Older logs show
the same. After the start on channel 11, address `7c` held `315ddd`, the
divider of 2441 MHz, which our code never wrote. The cap after a hop start on
channel 11 was `bb` before the board had been without power and `bd` after
it. A board where libphy never ran has no such entries, and a hop start there
would have left the PLL on whatever the memory held.

**The current was wrong.** `0x62` reg 2 holds the PLL's current in bits 3:0;
bit 7 makes the PLL use it, and bit 4 is bit 8 of the cap. With bit 7 clear
the PLL finds the current itself and reports it in reg 6 bits 3:0. libphy
does this once, at 2437 MHz, and then searches the caps with the current
fixed [static]. In the traced reference start reg 2 came up as `88`, went to
`08`, and ended as `84` (`20261221-014525-full`) [measured]. Our code copied
only bits 2:0, so bit 3 stayed set from reset: all 24 of our runs before the
hop start was added end with `8c`, `8e` or `8f` (`20261221-153605-a2-smoke` to
`20261221-182534-x3-hopreset`) [measured]. They also show that what the PLL
finds differs from start to start.

**The lock window moves with the current** [measured, `pll-1`]. On channel 1
the middle was at `e3` or `e4` in the first search of a start and `d6` in the
third, after the code had copied three bits. With `87` from the hop memory it
was `df`. All windows were clean and about 9 codes wide, and none of them was
a search error. The cap that our step chose was therefore right for its own
current and wrong for the one the hop memory imposed a moment later. Writing
that cap into the memory would not have been enough: the current has to be
right first.

`phy.c` now takes all four bits, and sets them before every search but the one
that finds them, because a hop start may have left another current in reg 2. It writes its own
memory entry before each hop start and compares the PLL with it afterwards.

`20261222-031623-pll-3` tested this with junk in the memory before every
start but the first [measured]:

- 1682 starts and 171 single tunes, none failed, no search repeated.
- The PLL found current 4 in 1272 starts, 5 in 99 and 6 in 311. Every centre
  was within 1 code of the median of its frequency and current. The third
  centre of a start was 0 or 1 below the first; before it was 13.
- The window moves down steadily with the current, about 1.7 codes a step, on
  2412, 2437 and 2480 MHz.
- A memory entry that did not land gave `PHY_NO_LOCK` in 8 of 8 cases.
- On channel 1 our entry heard 1841 beacons of four networks, the entry
  libphy had left 1821.

**Still open: a board where libphy never ran.** The junk shows that the old
contents of the hop memory no longer matter. This board has had libphy's full
calibration many times, and other state that outlives a reset may remain.

**Still open: starts without a lock.** `20261222-020655-d2a` returned
`PHY_NO_LOCK` on the first start after a load. `pll-1` made 1682 starts in
one image, with a modem power-off before half of them, and none failed (below
0.22 % at 95 %). Five more were lost since, all in the first start after a load
("A start from a known state"). The cause is not known. The hop
memory cannot explain it through our own hop start, which comes after all
searches. The restart covers such a start and counts it.

### B3: product image against the reference, same hour

Product `phy/` with the hop reset and the hop start, no lab wrapper,
interleaved with three reference runs (`20261221-191152-b3n-ref1` to
`20261221-191959-b3n-ref3`, ours `20261221-191430-b3n-m2a`,
`-191514-b3n-m2b`, `-191834-b3n-m2c`, `-191916-b3n-m2d`). Comparison
channel 1: the Mac scan before the runs had the strong networks there
(about −47 dBm) and only one network near −89 on channel 6.

| Channel 1, 4 BSSIDs | Delivery | RSSI medians | Noise floor |
| --- | --- | --- | --- |
| reference, 3 runs | 0.98–1.00 | −73 to −82 | −99 |
| ours, 4 runs | 0.96–1.00 | −75 to −80 | −99 |

- All four runs heard the same four BSSIDs as the reference.
- Per network, our medians sit inside the reference spread, except
  two BSSIDs of one AP in two runs: −78 and −77 against a reference
  span of −73 to −76. The other AP moved 7 dB between reference runs
  in the same 8 minutes.
- All four runs started with `0x6000E154` bits 27/29 set (`ac`, `3c`)
  and received, so the hop reset held in four more silent starts.
- At the edge of sensitivity we hear less: one channel 11 network at
  −96 to −99 gave 0.80, 0.04 and 0 in the reference runs, and 0.10,
  0.08, 0 and 0 in ours.

### Cold start and own receive calibration

`20261221-222252-c-powercycle` was the first run after the board had been
without power, with the PHY of the B3 runs and captured calibration. It
received as before. The hop module's memory was already filled then (see
"PLL current, lock window and hop memory"), so this does not show a start
on a board where libphy has not run.

`20261221-225803-rxcal-1` ran the calibration described above. The same
image as in the cold start, with captured calibration, followed one minute
later (`20261221-225905-c-after-rxcal`). Channel 1, two networks with two
BSSIDs each:

| Run | A: RSSI, delivery | B: RSSI, delivery | Noise |
| --- | --- | --- | --- |
| cold start, captured | −74, 1.00 / 1.00 | −80, 0.98 / 1.00 | −99 |
| own calibration | −73, 1.00 / 0.98 | −88, 0.92 / 0.94 | −99 |
| captured, after | −73, 1.00 / 1.00 | −80, 1.00 / 0.98 | −99 |

- The calibration itself did what it should. The TX lines read zero in all
  244 estimates and after every write of the loop. No estimate was noisy
  (highest variance 170, limit 1024). The RC code was `0x2b`, one of the two
  known codes. Of 26 DC codes 22 lie in the range of the ten reference
  runs and 4 are one code outside.
- Reception does not match yet: network B read 8 dB lower and lost
  beacons. The cause is open. RSSI is steady within a run and moves between
  runs: over the other 11 pairs of runs at most five minutes apart, a
  network moved by up to 6 dB. The 8 dB are therefore unusual, but one run
  cannot separate the calibration from the room. The next test has to
  switch the calibration inside one run.
- The DC codes are for 2484 MHz. In nine of ten reference runs the top
  gain needed a lower I code on channel 1 than there, by 1 code on average.
  Our run had 3 codes more than the captured values on channel 1, about 22
  estimator units at the highest gain, where the noise is about 25. This can
  cost sensitivity at the highest gain. It does not explain a lower RSSI.

### Own and captured calibration in one run

`20261221-230456-ab-1` switched between both every 3 s on channel 1
[measured]:

- RSSI is the same in neighbouring dwells. Network B drifted from −77 to
  −82 dBm by itself. The 8 dB above were the room.
- Network A arrives at 0.99 or more in every state. Network B, near
  −80 dBm, arrives at 0.87 with the own calibration (9 dwells) and at 0.97
  with the captured one (4 dwells).
- Losses come in groups: they vary 2.9 times more between dwells than
  independent losses would. The dwell is the unit to count. The difference
  is 3.2 standard errors.

`20261221-233743-nab-1` compared five states in ten balanced blocks of 3 s
dwells [measured]. Delivery of network B, near −81 dBm:

| State | Delivery | Loss against the own calibration |
| --- | --- | --- |
| own calibration | 0.917 | |
| own, highest gain nulled on channel 1 | 0.898 | +0.018 ± 0.026 |
| own, captured DC codes | 0.913 | +0.003 ± 0.024 |
| own, captured IQ correction | 0.973 | −0.057 ± 0.016 |
| all captured | 0.968 | −0.052 ± 0.019 |

The DC codes and the filter trims are therefore good enough. The missing IQ
correction costs the beacons. The state with captured IQ wrote the entries
and the whole IQ word, so the run does not tell which of them matters. An
image at −35 dB is far too weak to disturb a 1 Mb/s beacon, so the reason
is open.

`20261222-001413-iq-1` split the correction into its RX and TX parts and
added an own value of −1 and −1 steps in the entries. The run is invalid by
the rule set before it: network A, meant as a control, arrived at 0.963 in
one state, below the limit of 0.97. It was at −75 to −80 dBm in this run and
lost beacons in the same states as network B. Its figures for B, as a
record only [measured]:

| Part | Loss it takes away |
| --- | --- |
| RX part | 0.050 ± 0.008 |
| TX part | 0.002 ± 0.005 |
| own value, entries only | 0.048 ± 0.009 |

Open question: the benefit does not follow the image. Measured on receiver
noise at three stages, the image was already at −41 to −49 dB with zero in
the fields and at −38 to −41 dB with the captured ones.

`20261222-002326-sign-1` tried fixed values in the entries, gain and phase
in field steps, in the same balanced form [measured]. Network B was at
−79 dBm on average and moved by almost 10 dB during the run:

| Gain, phase | Delivery of B | Loss it takes away |
| --- | --- | --- |
| 0, 0 | 0.958 | |
| −1, −1 | 0.983 | 0.025 ± 0.011 |
| +1, +1 | 0.960 | 0.002 ± 0.012 |
| −1, 0 | 0.952 | −0.007 ± 0.011 |
| 0, −1 | 0.958 | 0.000 ± 0.016 |

- A field that is merely not zero is not enough.
- Neither field alone is shown to help. −1 for the gain alone is worse than
  −1 for both, by 0.032 ± 0.008. For the phase alone and for +1, +1 the run
  does not separate them from −1, −1.
- Why −1, −1 helps stays open.

The entries stay zero. The loss is 2 to 5 % of the beacons near −79 dBm,
and retries cover that for data. A pass that estimates the values took
2.8 s.

### What a start takes from the state before it

Every run so far followed the installed ESP-IDF firmware, so a good start does
not show by itself that our code is complete. This list comes from the code
and from the dumps that 47 runs made before their start.

- **Written by us, whatever stood there.** PLL, sigma-delta, front end, bias
  and RF top registers in `measured.c`, the filter trims, the PLL current, the
  hop memory entry of the tuned frequency. Block `0x67` outlives a chip reset,
  so in 46 runs it held the values of an earlier PHY. One run found it at its
  reset state, and that start worked too (`20261222-014157-ob-1`) [measured].
- **Not written, inherited while the bias stays on.** `0x62` regs 9 and 0x0a,
  `0x63` reg 1, `0x6B` regs 1 and 2. After a libphy run with the bias still
  on, our start left them at libphy's values (`20261221-191430-b3n-m2a`,
  `20261221-191834-b3n-m2c`). With the bias off before the start they end at
  their reset values. Both kinds of start received alike on channel 1
  [measured, with the PHY of that time].
- **Not written, but at reset.** The other registers of block `0x67`: the same
  in all runs, the one with the block at reset included [measured].
- **Was missing: the temperature sensor's power**, bits 23:22 of `0x60008850`.
  They outlive a reset: four runs found them set, and only there the reading
  worked [measured]. `phy.c` now sets them, see "Steps still open".
- **Set by the boot loader, never by us, never tested.** BBPLL registers
  (`0x66` regs 2, 3, 4 and 6), digital bias `0x61`, `0x69`, `0x6D`, `0x6A`
  reg 3, the RTC words for power-up times, regulators and the RC clock, and
  `0x6000E05C` and `0x6000E080`–`0x6000E08C`. ESP-IDF's boot loader had run
  since power-on before every run, and a chip reset keeps the RTC domain.
  Our own boot keeps the ROM's clock setup instead. Only a load after a cold
  power-on, before any firmware has run, can test this.
- **Not checked.** The gain memory from index `0x53` on, see "Receive
  calibration".

The first start after a load differs from the later ones in one more way: it
changes the BBPLL's regs 9 and 0x0a right before the first PLL search, and
raises the bias after a long pause. Whether this explains the one start
without a lock is open [hypothesis].

### Steps still open

- RC filter, digital LDO and bias trim searches. Their results are in
  the tables as measured values (`blk 0x6A` reg 4 and the
  `blk 0x64` values are unsettled).
- The own gain ladder and the fixed filter trims deliver as much as the
  captured values between −75 and −83 dBm (`ob-n1`). Strong inputs, other
  channels and other boards have not been compared.
- RX IQ correction: stays zero, see above. Open: why −1, −1 in the fields
  helps although the image is small without it.
- Noise floor and CCA loop.
- Temperature: read once at start. The sensor needs its clock (`SENS` `0x104`
  bit 29), the range in `blk 0x69` reg 6 bits 3:0, and power by software
  (`0x050` bits 23:22). The request bit 24 works only with bit 23 set
  [external: ESP32-S3 TRM 1.8, 39.4 and register descriptions]. The wait of
  300 us before the first reading is the header driver's [external].
  - Proven: with power it answers, 200 of 200 readings over 20 s, raw 66 to
    69; without power it does not answer [measured: `20261222-044959-tsens`].
  - Proven: the reference has the same range and the same scale. It reads
    `0x2f` back from reg 6 (setting 15, offset 0) right before each reading.
    In 32 readings on this board its raw values were 69 to 91, and it made 9 to
    19 °C of them, as `0.4386 * raw - 20.52` does [measured: calls 91, 121 and
    125 in the runs of `20261221`]. A low value is thus no sign of a wrong
    range.
  - Proven: the formula's steps. Over the settings 15, 11, 10 and 7 (offsets
    0, 1, 2 and -1) one offset moves the raw value by 63.5, against
    27.88 / 0.4386 = 63.6. Setting 5 (-2) reads 0, below the scale. A new range
    counts without a power cycle, but the first reading after it is still the
    old range's; with the power off around the change it is right at once.
    Setting 15 read 66 before, between and after [measured:
    `20261222-051540-range`]. `phy_temperature()` changes the range only with
    the power off, and reads it back.
  - The chip's own offset is in its eFuse: `EFUSE_RD_SYS_PART1_DATA4`
    (`0x6000706C`) bits 12:4 in steps of 0.1 °C, bit 12 the sign, valid when
    the block version in bits 1:0 is not 0; it is subtracted [header]. Our board
    has version 1 and `0x1a9`, -16.9 °C, so raw 66 is 25.3 °C and not 8.4
    [measured, same run]. `temperature_x10` has it applied. We only read it.
  - Not proven: the absolute value. 25.3 °C is plausible for a chip just
    started; nothing was compared with a thermometer.
  - The transmit hook compares raw values, which no chip's offset can shift.
    Raw 66 to 91 is far from both ends of the scale. At 0 the hook takes the
    reading for a failure, and at 255 it is far from any evidence taken in the
    middle: both refuse. The accuracy at the ends of a range is not known.

## Transmit path

`txpower.c` prepares the path for one low gain, holds the transmitter off
and tells the MAC driver how much power it may assume. It is compiled only
with `-DPHY_TRANSMIT=1`, which nothing but the host test sets. It has never
run on a board. Facts below are read from code or from captures of
Espressif's PHY; none was checked by transmitting.

### Why nothing may be sent yet

Three things are missing. None can be had from paper.

1. **An upper bound of the output power.** The gain steps are known only as
   nominal, relative values. The datasheet's 21 dBm at 1 Mbit/s is a typical
   figure for the calibrated output without an antenna, not a limit
   [external: [ESP32-S3 datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf),
   "Wi-Fi RF transmitter characteristics"]. So no
   source bounds the radiated power below 8 dBm, or even below 20 dBm.
2. **The sequencer programs.** The words that switch the transmitter and PA
   are constants in libphy. This repository does not hold them, and our PHY
   leaves that memory as it finds it. Its content is unknown.
3. **Proof that the hold works.** The bits that force the transmitter off
   are known from function names and use only.

### How a frame is sent

The MAC starts it. The front end then plays short programs onto the pbus
lines: TX on, PA on, PA off, TX off. The CPU sets no line.

| Part | Where | Evidence |
| --- | --- | --- |
| Program memory | FE `0x0CC` data; `0x0C8` address in 15:8, bit 17 writes, low nibble `0xF` | [static: `set_pbus_mem`] |
| Program ranges | FE `0x0E0`–`0x0F4`, first and last word, one byte each. TX on and off in `0x0E4`, PA on and off in `0x0E8` | [static: `set_pbus_mem`], [measured: `20261221-154324-snap`] |
| Program word | bits 8:0 mask, 17:9 value, 19:18 register, 22:20 block | [static: words of `set_pbus_mem` against the commands of `rom_pbus_xpd_tx_on`] |
| Load word | bits 23:20 all ones: bits 19:16 pick a field of the gain entry, 3 is the PA code | [hypothesis] from the place of these words in the programs of `set_pbus_mem` |
| Transmit lines | block 4 reg 1 RF stage, reg 2 zero for Wi-Fi, block 5 reg 1 PA code | [static: `rom_pbus_xpd_tx_on`], [measured: pbus log of `20261221-154324-snap`] |
| Line readback | FE `0x120` 8:0; FE `0x124` 8:0 block 5, 17:9 block 4 reg 2 | [static: `rom_pbus_rd_addr`] |

libphy writes the program memory with plain stores, so the call log does
not show it, and no way to read it back was found. The ranges after reset
differ from the ones libphy sets. The program for receiving does run on our
PHY: FE `0x118` reads the same as with libphy, also after a power cycle
[measured: `20261221-222252-c-powercycle`].

### Gain

- **Gain memory.** Transmit entries follow the receive ladder. FE `0x000`
  bits 25:18 hold the first index, `0xA0` after reset. Wi-Fi has 14, one
  per class of rates; Bluetooth has 16 from `0xB0` [static:
  `phy_tx_gain.o`], [measured: base in `20261221-154324-snap`].
- **Entry.** Low word: 31:21 IQ correction, 20:12 and 11:3 DC 1 for I and
  Q, 2:0 upper bits of DC 2 I. High word: 31:26 the rest of it, 25:17 DC 2
  Q, 16:10 PA code, 8:0 baseband gain [static: the packing in
  `phy_tx_gain.o` before [write_gain_mem]]; a logged entry decodes to
  plausible values [measured: `20261221-014525-full`].
- **Digital gain.** FE `0x014`–`0x020` for Bluetooth, `0x024`–`0x030` for
  Wi-Fi: one signed byte per entry, quarter dB [static: `rom_bt_tx_dig_gain`,
  `ram_wifi_tx_dig_gain_reg`], 0 after reset [measured:
  `20261221-154324-snap`].
- **Rate to entry.** Tables in FE `0x180`–`0x1BC` [hypothesis], equal in all
  runs named in this section [measured].

An acknowledgement goes out at a rate the hardware picks. So `txpower.c`
gives all 32 entries the same gain, and evidence must hold for all rates.

The call logs of the full runs are no source for transmit gains. The hook
drops arguments that are passed on the stack, and the gain functions
have such arguments: all PA codes are zero there but not in the runs
without hooks [measured: `20261221-014046-nohooks` against
`20261221-014525-full`].

### What a slow, weak frame needs

| Step | Without it | 1 and 6 Mbit/s |
| --- | --- | --- |
| Sequencer programs, gain entries | unknown lines and unknown power | required |
| TX DC | carrier leak. Despreading 11 chips suppresses it by 20.8 dB; OFDM has no data on that carrier | not needed; leak must be measured |
| TX IQ | image near −30 dBc for a correction of the size libphy finds [hypothesis: scale of the code] | not needed: 6 Mbit/s allows an error of −5 dB [external: [IEEE 802.11](https://standards.ieee.org/ieee/802.11/7028/), OFDM PHY, relative constellation error] |
| PA capacitors | less power, a few dB [hypothesis] | not needed, but evidence is valid only for the setting it was measured with |
| Filter trims | wider or narrower spectrum | done by the receive calibration, which sets the same RC trims |
| Detector, power control | power not known absolutely | needed as evidence, or a second receiver instead |
| Temperature tracking | power drifts | not needed; the hook adds to its bound beyond 15 °C from the evidence |

Weak analog gain is better than strong digital attenuation: attenuating
the signal by x dB in front of a fixed carrier leak raises the relative
leak by x dB.

### Hold and off

FE `0x110` bits 11:10 set the transmitter: 0 automatic, 2 forced off, 3
forced on [static: `force_txrx_off`, `rom_force_txon`]. libphy closes the PA
with value 2 there and by clearing FE `0x10C` bits 2 and 4 [static:
`phy_close_pa`]. That these bits stop emission, acknowledgements included,
is a [hypothesis] until measured.

`phy_tx_off()` therefore has three layers:

1. Two register updates that wait for nothing: force off, PA steps closed.
2. Read the three transmit lines. If one is not zero, set all to zero by
   hand over the pbus, with bounded polls.
3. If that hangs or a line stays up, isolate the Wi-Fi power domain and
   switch it off.

It runs first and last in the set-up, and around a retune. It does not
help if the CPU hangs: a lab image needs a watchdog that resets the chip.

A chip reset ends the hold as well: FE `0x110` is `0x50` afterwards, which
is automatic [measured: `20261222-003337-survey-1`]. The first write of a
transmit build after power-on must therefore be the hold, before the baseband
is enabled. This matters because address filter 0 of the MAC, and with it the
automatic acknowledgement, reads enabled after a MAC reset, with address zero
and a full mask [measured: `20261221-222252-c-powercycle`]. BSSID filter 0 reads
enabled as well [measured: `20261222-052419-wifi-scan-1`]. No sign that it
acknowledges by itself [static], but it is closed too.

So the receive PHY does the same in every build. `phy_start()` turns the
baseband off, holds the transmitter, closes the four address and four BSSID
filters and reads all back before anything enables the baseband, which the receive
calibration does first. `phy_mac_reset()` keeps that order around a MAC
reset, and the MAC driver closes the filters before its other writes.
`radio_quiet_mutants.py` changes the order in 16 ways and expects a failure
each time. Reception with the transmitter held is normal [measured:
`20261222-020507-d0`].

### The power hook

`phy_tx_power()` returns an upper bound in quarter dBm EIRP, or −1000. It
adds the margin to the measured value. It reads no register. It refuses
unless all of this holds:

- The transmitter was released on this channel, and the channel is still
  tuned.
- The evidence is of one of three kinds, with at least the margin given.
  The margins are our choice.
  - On-chip detector: 6 dB.
  - A second receiver in a known geometry: 15 dB.
  - Substitution: 6 dB. See below.
- Another 6 dB are added for the spread between boards. The data that ships is
  measured on one board and serves every Cardputer ADV. **The 6 dB are our
  assumption.** Nobody has compared two boards. Only a lab build that runs on
  the measured board itself may leave them out, with `this_board`.
- PA code, digital gain, sequencer words and PA capacitors are those of the
  measurement. `phy_tx_setting()` gives a sum over the last two. The channel
  is one it covers.
- The temperature sensor answered both times. A raw value of 0 counts as no
  answer and refuses. Within 15 °C of the evidence the bound stays as it is.
  Beyond that it grows by 1 dB for every 10 °C begun, warmer or colder. **The
  slope is an assumption** that a device has to check, at two temperatures at
  least. With `this_board` more than 15 °C is refused.
- The PA code is the one the build names with `PHY_TX_PA`, 0 by default. A
  higher code thus takes a new build and new evidence.
- The bound is at most 8 dBm.

The rate matters only in that an unknown code is refused. A restart, a stop,
a retune with `phy_tune()` or `phy_tune_mhz()` or a second set-up ends the vouching. It does
not hold the transmitter off by itself: use `phy_tx_tune()`. The MAC
calls its hook with its own context. `../wifi_power.h` holds the function
for that: the context must begin with a `wifi_radio_t`. The same file asserts
that both sides use the same value for "unknown" and the same cap.

**Substitution.** The board sends with a firmware of known power, then with
this code, and a second receiver compares the two. Path, antenna and most of
the receiver's error cancel out. What remains is the accuracy of the
reference. The evidence counts only if:

- board, place, receiver and session are the same for both;
- at least two power settings of the reference show that the receiver follows
  a change by the same number of dB;
- the measured value is the maximum over at least 60 frames in all, from at
  least three positions.

### Inputs that are not in the repository

`phy_tx_cal_t` takes the sequencer words and the two PA capacitor
registers (`blk 0x6B` regs 1 and 2). Their place is
[../phy/txdata.c](../phy/txdata.c), with the gain and the evidence. It is
empty, so the set-up refuses. It will get programs of our own, written from the
word format with line values measured on the lines, and a capacitor pair
that our own sweep supports. With a margin of 6 dB and 6 dB for the spread, the
measured power may be at most -4 dBm. The capacitor values were equal in all 13 full reference
runs from `20261221-013512-full` to `20261221-154328-snap` [measured], but a
search found them, so they are unsettled. `phy_tx_open()` checks what the
words do: only the PA-on program may raise a transmit line, the PA code
comes from the gain entry alone, and the off programs end at zero.

### Tests

`test_phy_tx.c` runs the code against a register model. It fails on a write
outside the listed registers, on a pbus command other than "transmit line
to zero", and on any change of the path while the transmitter is not held.
It hangs every handshake from each poll on. `phy_quiet.py` checks that a
build without the switch holds none of it. `phy_tx_mutants.py` breaks the
code in 103 ways and expects a failure each time.

## Open questions

Ranked by how much they block RX bring-up.

1. Which writes `register_chipv7_phy` makes as raw MMIO stores, not
   through the table. The oracle dumps show the end state only. We
   need diffs between stages and, ideally, a single-step trace.
2. Why one first start after a load found no lock window, and what
   `blk 0x62` reg 0x0c bit 1 means. It was set with the wrong current.
3. Whether a captured RX DC/IQ result from one board works on another
   board, or across temperature.
4. The hop module's settings at `0x6000E0C8`–`0x6000E12C` and the
   triggers at `0x6000E150` and `0x6000E170`.
5. Whether FE2 (`0x60005000`) has any role in RX, and what the blocks at
   `0x6001C400` and `0x6001C800` are.
6. What PARTIAL calibration skips compared with FULL.
7. How strongly calibration tones reach the antenna. The PA lines are on
   during them.
8. The purpose of command bit 26 in the regi2c command word.
9. The cal blob layout beyond the restored 236-byte region.
10. What `0x60035000` is, and why the noise floor and spur code read it.

## Related libraries

- `libbtbb.a`: BT baseband setup (`bt_bb_v2_init_cmplx`, RX sense, TX
  power table, channel set) and coexistence timers [static, `nm`]. It is
  not needed for Wi-Fi RX.
- `librftest.a`: certification and RF test commands. It covers
  continuous TX, TX tone and frame TX/RX tests for Wi-Fi and BLE
  (`esp_phy_wifi_tx`, `esp_phy_wifi_tx_tone`, `esp_phy_ble_tx`,
  `esp_phy_wifi_rx`, `test_noise_floor`) [static, `nm`]. The RX-side
  routines (`esp_phy_wifi_rx`, `do_rx_poll`, `get_rx_result`) may later
  show minimal RX setup. It calls `phy_get_romfunc_addr` itself and
  `phy_reg_check`.
