"""The check that keeps the closed radio drivers behind their switch, on made-up
maps, names and images."""
import unittest

import rom_radio
import test_ramcheck
import vendor_quiet as quiet

RADIO = 0x40005D54
MAP = """Discarded input sections

 .text.gone     0x00000000       0x10 ../../build/vendor/espressif/lib/libpp.a(pp.o)

Linker script and memory map

.flash.text     0x42000000      0x100
 .literal.first
                0x{text:08x}        0x4 {first}
 .text.second   0x{more:08x}        0x4 {second}
"""
CLOSED = "../../build/vendor/espressif/lib/libpp.a(lmac.o)"
OWN = "../../build/vendor/obj/kernel.c.o"
JOINS = {"hal_mac_txq_enable", "vr_transmitter_off", "esp_wifi_scan_start", "esp_wifi_set_config",
         "esp_wifi_internal_tx", "esp_wifi_connect_internal", "wpa_sm_rx_eapol"}
LISTENS = {"__wrap_hal_mac_txq_enable", "vr_transmitter_off", "esp_wifi_scan_start"}


def linked(first, second, words=(RADIO, RADIO)):
    """The faults of an image with two words of code from these files."""
    found = [f for f in rom_radio.in_image(test_ramcheck.image(words)) if f[0] < test_ramcheck.IROM]
    text = MAP.format(text=test_ramcheck.TEXT, more=test_ramcheck.TEXT + 4, first=first, second=second)
    return found, quiet.places(text)


class Check(unittest.TestCase):
    def test_exception(self):
        self.assertEqual(quiet.rom(*linked(CLOSED, CLOSED)), [])
        for first, second in ((OWN, CLOSED), (CLOSED, OWN)):
            wrong = quiet.rom(*linked(first, second))
            self.assertEqual(len(wrong), 1)
            self.assertIn("kernel.c.o", wrong[0])
        # Neither a library that is not pinned nor a place the map does not know.
        for file in ("lib/libbt.a(x.o)", "lib/libpp.a", "my/libpp.a(lmac.o)", "lib/libpp.a(lmac.o).o"):
            self.assertEqual(len(quiet.rom(*linked(file, CLOSED))), 1, file)
        found, _ = linked(CLOSED, CLOSED)
        self.assertEqual(len(quiet.rom(found, [])), 2)
        self.assertEqual(len(quiet.rom(found, [(test_ramcheck.TEXT, 4, CLOSED)])), 1)

    def test_only_listens(self):
        found, sections = linked(CLOSED, CLOSED)
        self.assertEqual(quiet.alone(LISTENS, found, sections), [])
        for name in ("hal_mac_txq_enable", "__real_hal_mac_txq_enable", "esp_wifi_connect", "esp_wifi_set_config",
                     "esp_wifi_80211_tx", "esp_wifi_internal_tx", "esp_wifi_set_promiscuous", "esp_now_init",
                     "wifi_softap_start", "esp_flash_write", "spi_flash_erase_range", "esp_rom_spiflash_erase_sector",
                     "esp_partition_write", "nvs_set_blob", "esp_efuse_write_field_blob", "ets_efuse_program"):
            self.assertEqual(len(quiet.alone(LISTENS | {name}, found, sections)), 1, name)
        for name in LISTENS:
            self.assertEqual(len(quiet.alone(LISTENS - {name}, found, sections)), 1, name)
        self.assertEqual(len(quiet.alone(LISTENS, [], sections)), 1)

    def test_joins(self):
        found, sections = linked(CLOSED, CLOSED)
        self.assertEqual(quiet.alone(JOINS, found, sections, joins=True), [])
        for name in ("esp_wifi_80211_tx", "esp_wifi_connect", "esp_wifi_set_promiscuous", "esp_now_init",
                     "wifi_softap_start", "esp_flash_write", "nvs_set_blob", "esp_efuse_write_field_blob"):
            self.assertEqual(len(quiet.alone(JOINS | {name}, found, sections, joins=True)), 1, name)
        for name in JOINS:
            self.assertEqual(len(quiet.alone(JOINS - {name}, found, sections, joins=True)), 1, name)
        self.assertTrue(quiet.alone(LISTENS, found, sections, joins=True))
        self.assertTrue(quiet.alone(JOINS, found, sections))

    def test_renewed(self):
        at = {"vendor_data": 0x3fc98000, "vendor_data_end": 0x3fc98100, "vendor_bss": 0x3fc98200, "vendor_bss_end": 0x3fc98300}
        obj = "../../build/vendor/obj-join/"
        inside = [(0x3fc98000, 0x80, CLOSED), (0x3fc98080, 0x80, obj + "wpa-wpa.c.o"), (0x3fc98200, 0x40, obj + "vendor-osi.c.o"),
                  (0x3fc98240, 0xc0, obj + "wpa-ours-join.o")]
        outside = [(0x3fc98100, 0x40, obj + "vendor-network.c.o"), (0x3fc98300, 4, obj + "vendor-air.c.o"),
                   (0x42000000, 4, CLOSED), (0x3fc98140, 4, "*fill*")]
        self.assertEqual(quiet.renewed(at, inside + outside), [])
        self.assertTrue(quiet.renewed(at, outside[1:]))
        for bad in ((0x3fc98300, 4, CLOSED), (0x3fc982fe, 4, CLOSED), (0x3fc98100, 4, obj + "wpa-sae.c.o"),
                    (0x3fc98000, 4, obj + "vendor-network.c.o"), (0x3fc98200, 4, "../../build/s3/app.o")):
            self.assertEqual(len(quiet.renewed(at, inside + [bad])), 1, bad)

    def test_system(self):
        found, sections = linked(CLOSED, CLOSED)
        at = {"vendor_data": 0x3fce9c00, "vendor_data_end": 0x3fce9d00, "vendor_bss": 0x3fce9d00, "vendor_bss_end": 0x3fce9e00}
        driver = [(0x3fce9c00, 0x100, CLOSED), (0x3fce9d00, 0x100, CLOSED)] + sections
        # Nothing in a product asks for the transmitter's switch, and the services have an nvs_ of their own.
        names = JOINS - {"vr_transmitter_off"} | {"nvs_set_blob", "nvs_open", "s3_wifi_run"}
        self.assertEqual(quiet.system(names, found, driver, at), [])
        self.assertEqual(len(quiet.system(names, found, [(0x3fcb0000, 4, CLOSED)] + driver, at)), 1)
        for name in quiet.RADIO | {"esp_now_init", "esp_wifi_80211_tx", "wifi_softap_start"}:
            self.assertEqual(len(quiet.system(names | {name}, found, driver, at)), 1, name)
        for name in JOINS & names:
            self.assertEqual(len(quiet.system(names - {name}, found, driver, at)), 1, name)
        found, sections = linked(OWN, CLOSED)
        self.assertEqual(len(quiet.system(names, found, driver[:2] + sections, at)), 1)

    def test_product(self):
        for name in ("vk_run", "vo_osi", "vp_start", "vr_supply", "vs_scan", "vx_hold", "va_turn", "vn_task",
                     "vh_push", "vd_load", "ppTask", "esp_wifi_init_internal",
                     "esp_supplicant_init"):
            self.assertEqual(len(quiet.product({"wifi_mac_start", name}, False)), 1, name)
        self.assertEqual(quiet.product({"wifi_mac_start", "vault_open", "volume"}, False), [])
        self.assertEqual(len(quiet.product({"wifi_mac_start"}, True)), 1)
        # The PHY library's own bt_ functions are no Bluetooth.
        wifi = {"vp_start", "esp_wifi_init_internal", "bt_tx_gain_init", "bt_txpwr_freq", "ble_text"}
        self.assertEqual(quiet.product(wifi, True), [])
        for name in ("btdm_controller_init", "esp_bt_controller_enable", "r_lld_init", "API_vhci_host_send_packet"):
            self.assertEqual(len(quiet.product(wifi | {name}, True)), 1, name)

    def test_switch(self):
        """Wherever a build would find it, on or off, and in the files that may say it once too."""
        lines = [line.replace(b"1", value) for value in (b"0", b"1") for line in (
            b"S3_VENDOR_ON=1 sh build.sh", b"export S3_VENDOR_ON := 1", b"S3_VENDOR_ON ?= 1", b"-DS3_VENDOR_ON=1",
            b"#define S3_VENDOR_ON 1", b"vendor_on=${S3_VENDOR_ON:-1}")]
        for name in ("targets/s3/sources.sh", ".github/workflows/native.yml", *quiet.MAY_SAY):
            may = quiet.MAY_SAY.get(name, "").encode()
            self.assertFalse(quiet.sets(name, may + b"x.c\nS3_VENDOR_ON=$(on) sh build.sh"), name)
            for line in lines:
                self.assertTrue(quiet.sets(name, may + b"x.c\n" + line), (name, line))
            if may:
                self.assertTrue(quiet.sets(name, may + b"x.c\n" + may), name)
                self.assertTrue(quiet.sets("targets/s3/sources.sh", may), name)

    def test_tree(self):
        self.assertEqual(quiet.main([]), 0)


if __name__ == "__main__":
    unittest.main()
