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

    def test_product(self):
        for name in ("vk_run", "vo_osi", "vp_start", "vr_supply", "vs_scan", "vx_hold", "ppTask", "esp_wifi_init_internal",
                     "esp_supplicant_init"):
            self.assertEqual(len(quiet.product({"wifi_mac_start", name}, False)), 1, name)
        self.assertEqual(quiet.product({"wifi_mac_start", "vault_open", "volume"}, False), [])
        self.assertEqual(len(quiet.product({"wifi_mac_start"}, True)), 1)
        self.assertEqual(quiet.product({"vp_start", "esp_wifi_init_internal"}, True), [])

    def test_tree(self):
        self.assertEqual(quiet.main([]), 0)


if __name__ == "__main__":
    unittest.main()
