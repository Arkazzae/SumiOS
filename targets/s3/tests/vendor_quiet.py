"""Keeps Espressif's closed radio drivers where their switch puts them.

    python3 targets/s3/tests/vendor_quiet.py                       the tree
    python3 targets/s3/tests/vendor_quiet.py --image primary.elf 0|1
    python3 targets/s3/tests/vendor_quiet.py --alone driver.elf driver.elf.map
    python3 targets/s3/tests/vendor_quiet.py --joins driver.elf driver.elf.map
    python3 targets/s3/tests/vendor_quiet.py --alone-ble driver.elf driver.elf.map [speaks]
    python3 targets/s3/tests/vendor_quiet.py --system primary.elf primary.map

The tree: the switch in vendor/on.h is off, nothing sets it, and it excludes
the switches of our own radio. No library is stored here.

A product with the switch off, the 0, holds no function of vendor/ and none of
the libraries' own.

The driver's own link (vendor/build.sh) may use the radio code in the boot ROM,
which rom_radio.py forbids everything else. The exception goes by the file that
the address comes from: only an object of the pinned libraries may hold one.
Unless it was built to join, the driver only listens. So the library's one
function that starts a transmission must be gone, and with it every way to join
a network, to open one, to send a frame by hand or to write to the flash.

The one that --joins looks at sends, joins and keeps a network's settings in
RAM. All the rest stays forbidden. CPU0 may cut it off anywhere, so the static
data that vd_load() renews has to hold all of the library's and the supplicant's
and nothing of the bridge between the CPUs. --system asks the same of a product
with the switch on, and that nothing of our own radio is in it.

The Bluetooth controller (vendor/build_ble.sh) has one such function too. All
that it does on the air, reception as well, is an event which that function
hands to the radio. It must be gone unless the image was built to advertise,
which the word "speaks" says. The controller keeps its settings in RAM, under
names like nvds_put and r_flash_write, so there it is the addresses that count.

Neither driver may hold a register of the flash controllers, a routine of the
boot ROM for the flash or the eFuses, or an eFuse register beyond the three that
the PHY reads.
"""
import bisect
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

import rom_radio
import xtensa_elf

ROOT = Path(__file__).resolve().parents[3]
VENDOR = ROOT / "targets/s3/vendor"
SWITCH = "S3_VENDOR_ON"
OURS = re.compile(r"^(va|vb|vd|vh|vk|vl|vn|vo|vp|vr|vs|vt|vw|vx)_[a-z]")
# Names that no other code has, one or more from each library.
THEIRS = {"esp_wifi_init_internal", "g_osi_funcs_p", "ieee80211_sta_new_state", "ppTask", "wDev_ProcessFiq",
          "wdev_funcs_init", "lmacInit", "register_chipv7_phy", "phy_init_data", "bb_init", "btdm_controller_init",
          "btdm_controller_enable", "r_sch_prog_push", "bt_bb_v2_init_cmplx", "coex_core_init", "esp_supplicant_init",
          "wpa_sm_rx_eapol", "wpa_register"}
# These look at the switch, tell how to set it, or test on the host what the system does with it on.
MAY_SET = {f"targets/s3/tests/{n}" for n in ("vendor_quiet.py", "test_vendor_quiet.py", "test_vendor_across.c",
                                             "test_vendor_adc.c", "vendor_path_reg.h", "wifi_quiet.py", "ble_quiet.py")} | {
    "targets/s3/vendor/build.sh", "targets/s3/vendor/README.md"}
# The Makefile builds a host test with it. Each of these once, and nowhere else.
HOST_TESTS = tuple("\t$(CC) $(CFLAGS) $(SAN) -DS3_VENDOR_ON=1 " + more for more in (
    "-I$(BUILD)/vendor_texts ", "-DWIFI_SCAN_MAX=4 "))
STARTS, STARTS_BLE = "hal_mac_txq_enable", "r_sch_prog_push"
# Ours: the MAC, the PHY, what joins them, and sending. Then the same of Bluetooth.
RADIO = {"wifi_mac_start", "phy_tune", "rxcal_dc", "s3_radio_init", "wifi_tx_start",
         "ble_core_start", "ble_ll_done", "ble_peripheral_start", "s3_ble_interrupt"}
# A product with the switch on has both drivers, from the system's side down.
HOLDS = {"vp_start", "va_turn", "esp_wifi_init_internal", "s3_ble_system_run", "s3_ble_radio_start", "vb_task",
         "btdm_controller_enable", STARTS_BLE}
STORES = (r"esp_(rom_spi)?flash_\w*(write|erase)\w*|spi_flash_\w+|esp_partition_\w+|nvs_(set|open|commit)\w*|"
          r"esp_efuse_write\w*|ets_efuse_\w+")
NEVER = re.compile(r"^(hal_mac_txq_enable|__real_\w+|esp_now_\w+|esp_wifi_(connect|set_config|80211_tx|internal_tx\w*|"
                   r"set_promiscuous|deauth_sta|ap_get_sta_list|ftm_\w+|wps_\w+)|wifi_softap_start|" + STORES + ")$")
# The second one is what the first calls to start the radio.
NEVER_BLE = re.compile(r"^(r_sch_prog_push|r_sch_prog_ble_push\w*|__real_\w+)$")
STORES = re.compile(f"^({STORES})$")
# The boot ROM's entries, 12 bytes apart: SPI flash with its caches' helpers, eFuses, and the flash behind DFU.
ROM_STORES = [range(*r, 12) for r in ((0x40000870, 0x400009D8), (0x400009FC, 0x40000A2C), (0x40000A50, 0x40000C6C),
                                      (0x40000D38, 0x400011D0), (0x40001E90, 0x400020AC), (0x40002760, 0x40002808))]
FLASH, FUSES = range(0x60002000, 0x60004000, 4), range(0x60007000, 0x60008000, 4)
FUSES_READ = {0x60007044, 0x60007048, 0x60007050}
# What joining needs of it. The last one sends the supplicant's key frames.
JOINS = {STARTS, "esp_wifi_set_config", "esp_wifi_internal_tx"}
# Their objects by the names that build.sh gives them.
RENEWED = re.compile(r"(/espressif/lib/lib\w+\.a\(.*\)|/wpa-[\w.-]+\.o|/vendor-(station|osi|parts)\.c\.o)$")
DATA = 0x3fc88000, 0x3fd00000    # internal RAM as data
SECTION = re.compile(r"^ (\.[^\s]+)?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$")


def tool(name):
    return f"xtensa-esp32s3-elf-{name}"


def symbols(elf, kinds="TtDdBbRrVvWw"):
    """Defined names, as nm prints them, without the ROM's, which are absolute."""
    lines = subprocess.run([tool("nm"), "--defined-only", str(elf)], check=True, capture_output=True, text=True).stdout
    return {p[2] for p in (line.split() for line in lines.splitlines()) if len(p) == 3 and p[1] in kinds}


def product(names, on):
    """Faults of the names in a linked product."""
    held = sorted(n for n in names if OURS.match(n) or n in THEIRS)
    if on:
        return [f"{n} is missing: a closed driver is not linked" for n in sorted(HOLDS - names)]
    return [f"{n} belongs to the closed driver, whose switch is off" for n in held]


def places(text):
    """[(address, size, file)] of the input sections in a linker map, sorted."""
    text = text[text.index("Linker script and memory map"):]
    # A long section name stands on a line of its own.
    text = re.sub(r"^( \.\S+)\n +0x", r"\1 0x", text, flags=re.M)
    found = [(int(m[2], 16), int(m[3], 16), m[4]) for m in map(SECTION.match, text.splitlines()) if m]
    return sorted((a, n, f) for a, n, f in found if a and n)


def closed(file):
    """Whether an input file of the map is an object of a pinned library."""
    libraries = {where for s in json.loads((VENDOR / "libs.json").read_text())["sources"]
                 for where, _ in s["files"].values() if where.startswith("lib/")}
    m = re.search(r"(?:^|/)(lib/lib\w+\.a)\([^()]+\)$", file)
    return bool(m) and m[1] in libraries


def rom(found, sections):
    """Of the ROM's radio addresses in a link, those the exception does not cover."""
    starts, wrong = [a for a, _, _ in sections], []
    for at, what in found:
        i = bisect.bisect_right(starts, at) - 1
        file = sections[i][2] if i >= 0 and at < sections[i][0] + sections[i][1] else "no known object"
        if not closed(file):
            wrong.append(f"0x{at:08x} in {file} holds {what}")
    return wrong


def stores(data):
    """Words of a linked image with which it could write to the flash or to eFuses."""
    program, wrong = xtensa_elf.Elf(data), []
    for s in program.sections:
        if s.kind != xtensa_elf.PROGBITS or not s.flags & 2:
            continue
        skip = -s.address % 4
        body = program.contents(s)[skip:]
        for i, (word,) in enumerate(struct.iter_unpack("<I", body[:len(body) & ~3])):
            if any(word in r for r in ROM_STORES) or word in FLASH or word in FUSES and word not in FUSES_READ:
                wrong.append(f"0x{s.address + skip + 4 * i:08x} holds 0x{word:08x}, of the flash or the eFuses")
    return wrong


def alone_ble(names, found, sections, speaks):
    wrong = [f"{n} is linked, and this image does not write to the flash" for n in sorted(names) if STORES.match(n)]
    needs = {"vb_task", "btdm_controller_enable", STARTS_BLE if speaks else "__wrap_" + STARTS_BLE}
    if not speaks:
        wrong += [f"{n} is linked, and this image keeps off the air" for n in sorted(names) if NEVER_BLE.match(n)]
    wrong += [f"{n} is missing: this check looks at something else" for n in sorted(needs - names)]
    if not found:
        wrong.append("no radio address at all: this check is blind")
    return wrong + rom(found, sections)


def addresses(elf):
    lines = subprocess.run([tool("nm"), str(elf)], check=True, capture_output=True, text=True).stdout.splitlines()
    return {p[2]: int(p[0], 16) for p in map(str.split, lines) if len(p) == 3}


def renewed(at, sections):
    """Static data on the wrong side of the border that vd_load() goes by. The
    linker's own padding belongs to nobody."""
    parts = [(at[f"vendor_{n}"], at[f"vendor_{n}_end"]) for n in ("data", "bss")]
    wrong, seen = [], 0
    for a, size, file in sections:
        if not DATA[0] <= a < DATA[1] or "/" not in file:
            continue
        inside = any(low <= a and a + size <= high for low, high in parts)
        seen += inside
        if inside != bool(RENEWED.search(file)):
            wrong.append(f"0x{a:08x} of {file} is {'' if inside else 'not '}renewed at a start")
    return wrong if seen else ["nothing is renewed at a start"]


def alone(names, found, sections, joins=False, whole=False):
    wrong = [f"{n} is linked, and this driver only {'joins' if joins else 'listens'}" for n in sorted(names)
             if NEVER.match(n) and not (joins and n in JOINS)]
    needs = JOINS | {"esp_wifi_connect_internal", "wpa_sm_rx_eapol"} if joins else {"__wrap_" + STARTS}
    if not whole:                   # only a test of listening asks it
        needs = needs | {"vr_transmitter_off"}
    for need in sorted(needs | {"esp_wifi_scan_start"}):
        if need not in names:
            wrong.append(f"{need} is missing: this check looks at something else")
    if not found:
        wrong.append("no radio address at all: this check is blind")
    return wrong + rom(found, sections)


def system(names, found, sections, at):
    """Faults of a product with the switch on."""
    own = [f"{n} belongs to our own radio" for n in sorted(names & RADIO)]
    # svc/system.c has nvs_ functions for the services. The library's go through
    # osi.c, and it names none of these.
    return own + alone({n for n in names if not n.startswith("nvs_")}, found, sections, True, True) + renewed(at, sections)


def switched(*flags):
    """The switch as on.h leaves it, None where it refuses."""
    done = subprocess.run([os.environ.get("CC", "cc"), "-E", "-dM", "-x", "c", *flags, str(VENDOR / "on.h")],
                          capture_output=True, text=True)
    m = re.search(rf"^#define {SWITCH} (\d)$", done.stdout, re.M)
    return None if done.returncode else int(m[1])


def sets(name, data):
    """The file turns the switch on for a build."""
    if name in MAY_SET:
        return False
    if name == "Makefile":
        for line in HOST_TESTS:
            data = data.replace(line.encode(), b"", 1)
    return bool(re.search(rb"S3_VENDOR_ON( *[:?+]?= *| +|:-)1\b", data))


def tree():
    wrong = []
    if switched() != 0 or f"#define {SWITCH} 0\n" not in (VENDOR / "on.h").read_text():
        wrong.append("vendor/on.h must leave the switch off")
    if switched(f"-D{SWITCH}=1") != 1:
        wrong.append("vendor/on.h does not take the switch")
    for other in ("S3_WIFI_ON", "S3_BLE_ON"):
        if switched(f"-D{SWITCH}=1", f"-D{other}=1") is not None:
            wrong.append(f"vendor/on.h lets {other} stand beside it")
    names = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-co", "--exclude-standard"], check=True,
                           capture_output=True, text=True).stdout.splitlines()
    for name in names:
        path = ROOT / name
        if not path.is_file() or path.is_symlink():
            continue
        data = path.read_bytes()
        if data.startswith((b"!<arch>\n", b"\x7fELF")):
            wrong.append(f"{name} is a library or an object: they are fetched, never stored")
        if sets(name, data):
            wrong.append(f"{name} sets the switch")
    return wrong


def main(args):
    if args[:1] == ["--image"] and len(args) == 3 and args[2] in ("0", "1"):
        wrong = product(symbols(args[1]), args[2] == "1")
    elif args[:1] == ["--system"] and len(args) == 3:
        elf = Path(args[1])
        wrong = system(symbols(elf, "TDBRVW"), rom_radio.in_image(elf.read_bytes()),
                       places(Path(args[2]).read_text()), addresses(elf))
    elif args[:1] in (["--alone"], ["--joins"]) and len(args) == 3:
        elf = Path(args[1])
        found = rom_radio.in_image(elf.read_bytes())
        joins = args[0] == "--joins"
        wrong = alone(symbols(elf, "TDBRVW"), found, places(Path(args[2]).read_text()), joins) + stores(elf.read_bytes())
        if joins:
            wrong += renewed(addresses(elf), places(Path(args[2]).read_text()))
        if not wrong:
            print(f"{elf.name} {'joins networks' if joins else 'only listens'}; {len(found)} uses of the ROM's radio code, all in the pinned libraries")
    elif args[:1] == ["--alone-ble"] and len(args) in (3, 4) and args[3:] in ([], ["speaks"]):
        elf = Path(args[1])
        found = rom_radio.in_image(elf.read_bytes())
        wrong = alone_ble(symbols(elf, "TDBRVW"), found, places(Path(args[2]).read_text()), len(args) == 4)
        wrong += stores(elf.read_bytes())
        if not wrong:
            print(f"{elf.name} {'may advertise' if args[3:] else 'keeps off the air'} and stores nothing; "
                  f"{len(found)} uses of the ROM's radio code, all in the pinned libraries")
    elif not args:
        wrong = tree()
        if not wrong:
            print("the closed driver is off and no part of it is stored")
    else:
        sys.exit(__doc__)
    for line in wrong:
        print(line, file=sys.stderr)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
