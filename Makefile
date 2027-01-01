# Host tests, desktop tools and freestanding ESP32-S3 builds.

CC      ?= cc
BUILD   ?= build/host
WARN    := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wpointer-arith -Werror
CFLAGS  := -std=c17 -D_DEFAULT_SOURCE -O2 -g $(WARN) \
           -Icomponents/gfx/include -Icomponents/ui/include -Icomponents/shell/include \
           -Icomponents/board/include -Icomponents/system/include -Icomponents/audio/include \
           -Icomponents/player/include -Icomponents/radio/include -Icomponents/update/include \
           -Icomponents/portal/include -Icomponents/shot/include -Icomponents/inbox/include \
           -Isdk -Isdk/include -Itests -Itools
SAN     := -fsanitize=address,undefined -fno-sanitize-recover=undefined
LDLIBS  := -lm

LIB     := $(wildcard components/gfx/src/*.c components/gfx/assets/*.c components/ui/src/*.c) \
           $(wildcard components/shell/src/*.c components/audio/src/*.c) components/board/src/sweep.c \
           $(wildcard components/player/src/*.c) $(wildcard components/update/src/*.c) \
           $(wildcard components/portal/src/*.c) components/inbox/src/inbox.c \
           components/system/src/awake.c components/system/src/keymap.c components/system/src/catalog.c \
           components/system/src/forecast.c components/system/src/album.c components/system/src/chat_wire.c \
           components/system/src/album_jpeg.c \
           components/system/src/library.c components/system/src/opener.c \
           components/radio/src/machine.c \
           $(wildcard tools/common/*.c)
OBJECTS := $(LIB:%.c=$(BUILD)/%.o)
# Texts in every language. tools/text/make.py turns a text/ folder into text.h and text.c.
PYTHON  ?= python3
TEXT    := $(BUILD)/text
SHELL_TEXT := $(TEXT)/components/shell/text
S3_PREFS := targets/s3/preferences.c targets/s3/preferences.h targets/s3/store.c targets/s3/store.h \
            $(TEXT)/targets/s3/text/text.h $(TEXT)/targets/s3/text/text.c
OBJECTS += $(SHELL_TEXT)/text.o
STAGE   := $(filter-out tools/stage/cities.c,$(wildcard tools/stage/*.c)) \
           targets/s3/svc/rules.c $(BUILD)/stage/cities.o
OPENSSL_ROOT ?= $(firstword $(wildcard /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3))
$(BUILD)/app_passwords: LDLIBS += $(if $(OPENSSL_ROOT),-I$(OPENSSL_ROOT)/include -L$(OPENSSL_ROOT)/lib) -lcrypto
$(BUILD)/app_passwords: tools/vault/openssl.c
TESTS   := $(patsubst tests/test_%.c,$(BUILD)/test_%,$(wildcard tests/test_*.c)) \
           $(patsubst apps/%/test.c,$(BUILD)/app_%,$(wildcard apps/*/test.c))
PYTESTS := $(addprefix $(BUILD)/test_,app_rom app_names publish media xtensa_elf flash_layout ram_plan s3_flash apps_list shot portal_pack network opens openers app_memory release)
TESTS   += $(BUILD)/test_make $(BUILD)/test_site $(BUILD)/test_docs $(PYTESTS)
TESTS   += $(BUILD)/test_pictures_compare
TESTS   += $(BUILD)/test_s3_keys $(BUILD)/test_s3_badge $(BUILD)/test_s3_banner $(BUILD)/test_s3_shot $(BUILD)/test_s3_launcher $(BUILD)/test_s3_loader
TESTS   += $(BUILD)/test_s3_boot $(BUILD)/test_s3_guest $(BUILD)/test_s3_guest_page $(BUILD)/test_s3_storage $(BUILD)/test_s3_start $(BUILD)/test_s3_menu $(BUILD)/test_s3_lock
TESTS   += $(BUILD)/test_s3_scheduler $(BUILD)/test_s3_store $(BUILD)/test_s3_motion $(BUILD)/test_s3_battery
TESTS   += $(BUILD)/test_s3_guard $(BUILD)/test_s3_rtc $(BUILD)/test_s3_ram_start $(BUILD)/test_s3_clock $(BUILD)/test_s3_flash_speed $(BUILD)/test_s3_arena
TESTS   += $(BUILD)/test_s3_ir $(BUILD)/test_s3_fiber $(BUILD)/test_s3_svc $(BUILD)/test_s3_svc_stack $(BUILD)/test_s3_svc_room
TESTS   += $(BUILD)/test_s3_svc_store $(BUILD)/test_s3_dev_store $(BUILD)/test_s3_svc_update
TESTS   += $(BUILD)/test_s3_lockstep $(BUILD)/test_s3_svc_apps $(BUILD)/test_s3_svc_mail $(BUILD)/test_s3_svc_jobs $(BUILD)/test_s3_svc_play
TESTS   += $(BUILD)/test_s3_svc_toolkit $(BUILD)/test_s3_svc_toolkit_wired
TESTS   += $(BUILD)/test_s3_svc_github
TESTS   += $(BUILD)/test_s3_svc_ssh
TESTS   += $(BUILD)/test_s3_svc_vpn
TESTS   += $(BUILD)/test_s3_display $(BUILD)/test_s3_display_probe
TESTS   += $(BUILD)/test_s3_send $(BUILD)/test_s3_send_order $(BUILD)/test_s3_core1
TESTS   += $(BUILD)/test_s3_clock_probe
TESTS   += $(BUILD)/test_s3_speaker $(BUILD)/test_s3_notes $(BUILD)/test_s3_voice $(BUILD)/test_s3_recorder $(BUILD)/test_s3_calculator $(BUILD)/test_s3_civil $(BUILD)/test_s3_notify
TESTS   += $(BUILD)/test_s3_rules $(BUILD)/test_s3_svc_http $(BUILD)/test_s3_consent $(BUILD)/test_s3_home_wifi $(BUILD)/test_s3_home_store $(BUILD)/test_s3_hosts $(BUILD)/test_s3_sideload
TESTS   += $(BUILD)/test_s3_accounts $(BUILD)/test_s3_openwith
TESTS   += $(BUILD)/test_s3_large $(BUILD)/test_s3_svc_held $(BUILD)/test_large_app
TESTS   += $(BUILD)/test_s3_format $(BUILD)/test_s3_string $(BUILD)/test_s3_sd $(BUILD)/test_s3_fat $(BUILD)/test_s3_files
TESTS   += $(BUILD)/test_s3_pictures
TESTS   += $(BUILD)/test_s3_files_large
TESTS   += $(BUILD)/test_s3_card $(BUILD)/test_s3_update $(BUILD)/test_s3_official
TESTS   += $(BUILD)/test_s3_map $(BUILD)/test_s3_apps $(BUILD)/test_s3_apps_data $(BUILD)/test_s3_permit $(BUILD)/test_s3_transfer_apps
TESTS   += $(BUILD)/test_s3_tls_interop $(BUILD)/test_s3_tls_cert $(BUILD)/test_s3_tls
TESTS   += $(BUILD)/test_s3_tls_server
TESTS   += $(BUILD)/test_s3_wifi_crypto $(BUILD)/test_s3_wifi_sae
TESTS   += $(BUILD)/test_s3_wifi_frames
TESTS   += $(BUILD)/test_s3_wifi_station $(BUILD)/test_s3_wifi_mac $(BUILD)/test_s3_wifi_tx $(BUILD)/test_s3_wifi_air
TESTS   += $(BUILD)/test_s3_phy $(BUILD)/test_s3_phy_tx $(BUILD)/test_s3_phy_txdata $(BUILD)/test_s3_wifi_radio
TESTS   += $(BUILD)/test_s3_wifi_radio_tx $(BUILD)/test_s3_wifi_radio_on $(BUILD)/test_s3_wifi_system $(BUILD)/test_s3_wifi_hidden
TESTS   += $(BUILD)/test_s3_wifi_system_on
ifneq ($(wildcard targets/s3/wifi/mac_tx.h),)
TESTS   += $(BUILD)/test_s3_wifi_power
endif
TESTS   += $(patsubst targets/s3/tests/test_ip_%.c,$(BUILD)/test_s3_ip_%,$(wildcard targets/s3/tests/test_ip_*.c))
TESTS   += $(BUILD)/test_s3_vendor_kernel $(BUILD)/test_s3_vendor_osi $(BUILD)/test_s3_vendor_radio
TESTS   += $(BUILD)/test_s3_vendor_across $(BUILD)/test_s3_vendor_adc
TESTS   += $(BUILD)/test_s3_vendor_ring $(BUILD)/test_s3_vendor_hci $(BUILD)/test_s3_vendor_ble_osi
TESTS   += $(BUILD)/test_s3_vendor_bluetooth $(BUILD)/test_s3_vendor_watch $(BUILD)/test_s3_vendor_data
TESTS   += $(BUILD)/test_s3_vendor_log $(BUILD)/test_s3_vendor_texts $(BUILD)/test_s3_vendor_ble
TESTS   += $(BUILD)/test_s3_ble_crypto
TESTS   += $(BUILD)/test_s3_ble_host
TESTS   += $(BUILD)/test_s3_ble_p256
TESTS   += $(BUILD)/test_s3_ble_ll $(BUILD)/test_s3_ble_ll_251 $(BUILD)/test_s3_ble_ll_silent
TESTS   += $(BUILD)/test_s3_ble_core
TESTS   += $(BUILD)/test_s3_ble_peripheral $(BUILD)/test_s3_ble_board $(BUILD)/test_s3_ble_txpath $(BUILD)/test_s3_ble_system
TESTS   += $(BUILD)/test_s3_hid_ble $(BUILD)/test_s3_arena_ble $(BUILD)/test_s3_home_ble $(BUILD)/test_s3_keyboard_ble $(BUILD)/test_s3_large_ble
TESTS   += $(BUILD)/test_s3_tls_ec
TESTS   += $(BUILD)/test_s3_ssh_crypto $(BUILD)/test_s3_ssh_key $(BUILD)/test_s3_ssh
TESTS   += $(BUILD)/test_s3_wg
TESTS   += $(BUILD)/test_vpn_sdk $(BUILD)/test_vpn_wg $(BUILD)/test_vpn_openvpn
TESTS   += $(BUILD)/test_s3_ram_map $(BUILD)/test_s3_ram_map_results
TESTS   += $(BUILD)/test_s3_vendor_wpa_crypto
HEADERS := $(wildcard components/*/include/*/*.h components/*/src/*.h tests/*.h tools/*/*.h \
           sdk/*.h sdk/include/*.h sdk/include/*/*.h)

.PHONY: test clean test-s3-host test-s3-lock-mutants test-s3-clock-mutants test-s3-flash-mutants test-s3-ota test-s3-interop test-s3-ssh-interop test-s3-ssh-time test-s3-wg-interop test-s3-wifi test-s3-wifi-mutants test-s3-ble test-s3-ble-mutants s3-ble test-s3-isolated test-s3-vectors test-s3-vendor-wpa test-s3-vendor-network
test: $(TESTS) test-s3-phy-quiet test-s3-host test-s3-interop test-s3-ssh-time test-s3-wifi test-s3-ble test-s3-vectors test-s3-vendor-wpa test-s3-vendor-network
	@fail=0; for t in $(TESTS); do \
	  if $$t; then echo "ok    $$(basename $$t)"; else echo "FAIL  $$(basename $$t)"; fail=1; fi; \
	done; exit $$fail

# The desktop simulator already links OpenSSL. Leave its headers out of
# the standalone firmware and emulator prerequisites.
test-s3-interop:
	CC="$(CC)" OPENSSL_ROOT="$(OPENSSL_ROOT)" $(PYTHON) -BS targets/s3/tests/test_vault_interop.py

test-s3-host: $(BUILD)/check_update $(BUILD)/transfer_bridge $(BUILD)/settings_image \
              $(BUILD)/test_s3_vault $(BUILD)/test_s3_vault_random $(BUILD)/test_s3_hid $(BUILD)/test_s3_otg \
              $(BUILD)/test_s3_ncm $(BUILD)/test_s3_msc $(BUILD)/test_s3_msc_fat $(BUILD)/test_s3_drive \
              $(BUILD)/net_bridge $(BUILD)/net_bridge_dev test-s3-ota
	$(BUILD)/test_s3_hid
	$(BUILD)/test_s3_otg
	$(BUILD)/test_s3_ncm
	$(BUILD)/test_s3_msc
	$(BUILD)/test_s3_msc_fat
	$(BUILD)/test_s3_drive
	$(PYTHON) -BS targets/s3/tests/test_net.py $(BUILD)/net_bridge
	$(PYTHON) -BS targets/s3/tests/test_net.py $(BUILD)/net_bridge_dev DevStore
	$(BUILD)/test_s3_vault
	$(BUILD)/test_s3_vault_random
	$(BUILD)/check_update tests/data/signed_list.json tests/data/signed_list.json.sig
	$(PYTHON) -BS tests/test_s3_install.py
	$(PYTHON) -BS tests/test_s3_tty.py
	$(PYTHON) -BS tests/test_s3_settings.py $(BUILD)/settings_image
	$(PYTHON) -BS targets/s3/tests/test_transfer.py $(BUILD)/transfer_bridge
	$(PYTHON) -B targets/s3/tests/test_image.py
	$(PYTHON) -B targets/s3/tests/test_known.py
	$(PYTHON) -B targets/s3/tests/test_ramcheck.py
	$(PYTHON) -B targets/s3/tests/test_resident.py
	$(PYTHON) -B targets/s3/tests/test_summaries.py
	$(PYTHON) -B targets/s3/tests/test_rom.py
	$(PYTHON) -B targets/s3/tests/test_rom_radio.py
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/test_vendor_quiet.py
	$(PYTHON) -B targets/s3/tests/test_vendor_plan.py
	$(PYTHON) -B targets/s3/tests/test_vendor_fetch.py
	$(PYTHON) -B targets/s3/tests/test_notices.py

test-s3-ota: $(BUILD)/loader_vectors.h
	$(PYTHON) -BS tests/device/update/ota_vectors.py $(BUILD)/ota
	$(CC) $(CFLAGS) $(SAN) -include $(BUILD)/ota/key.h -o $(BUILD)/test_s3_ota \
	    targets/s3/tests/test_ota.c targets/s3/boot/loader/slots.c targets/s3/boot/loader/image.c \
	    targets/s3/boot/loader/sha256.c targets/s3/update/ota.c targets/s3/update/auth.c targets/s3/update/p256.c
	$(BUILD)/test_s3_ota $(BUILD)/ota/first.s3u $(BUILD)/ota/second.s3u
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -DS3_AB_BOOT -include $(BUILD)/ota/key.h -o $(BUILD)/test_s3_boot_ab \
	    targets/s3/tests/test_boot.c targets/s3/guest/move.c targets/s3/boot/loader/slots.c targets/s3/boot/loader/image.c \
	    targets/s3/boot/loader/sha256.c targets/s3/update/ota.c targets/s3/update/auth.c targets/s3/update/p256.c
	$(BUILD)/test_s3_boot_ab $(BUILD)/ota/first.s3u $(BUILD)/ota/second.s3u

$(BUILD)/%.o: %.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -c -o $@ $<

S3_UPDATE := targets/s3/update/p256.c targets/s3/update/auth.c targets/s3/update/verify.c targets/s3/boot/loader/sha256.c \
             components/update/src/json.c components/update/src/update.c
S3_UPDATE_HEADERS := $(wildcard components/update/include/update/*.h targets/s3/update/*.h) \
                     targets/s3/boot/loader/sha256.h targets/s3/boot/loader/image.h

$(BUILD)/check_update: tools/release/check_update.c $(S3_UPDATE) $(S3_UPDATE_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Itargets/s3 -o $@ $(filter %.c,$^)

# The release's update file and lists through the device's own update code.
# The second one trusts the key a test made, and only tests build it.
RELEASE_CHECK := tools/release/check_release.c targets/s3/svc/system_update.c \
                 $(addprefix targets/s3/boot/loader/,slots.c image.c sha256.c) \
                 $(addprefix targets/s3/update/,ota.c auth.c p256.c) $(addprefix components/update/src/,update.c json.c)
RELEASE_CHECK_FLAGS := -Itargets/s3 -Itargets/s3/svc -Itargets/s3/svc/compat -Itargets/s3/tls -I$(BUILD)
$(BUILD)/release_apps.h: tools/flash_layout.py partitions.csv
	@mkdir -p $(@D)
	cd tools && $(PYTHON) -BSc 'from flash_layout import apps_identity as a; \
	  print("static const unsigned char release_apps[32] = {%s};" % ",".join(map(str, a())))' > $(abspath $@).tmp
	mv $@.tmp $@

$(BUILD)/check_release: $(RELEASE_CHECK) $(S3_UPDATE_HEADERS) $(BUILD)/release_apps.h \
                        $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*/*.h targets/s3/boot/loader/*.h) $(HEADERS)
	$(CC) $(CFLAGS) $(RELEASE_CHECK_FLAGS) -o $@ $(filter %.c,$^)

.PHONY: check-release-test
check-release-test: $(BUILD)/release_apps.h
	$(CC) $(CFLAGS) $(SAN) $(RELEASE_CHECK_FLAGS) -DCHECK_RELEASE_TEST -include $(KEY)/key.h -o $(KEY)/check_release $(RELEASE_CHECK)

$(BUILD)/settings_image: tools/settings_image.c targets/s3/store.c targets/s3/store.h targets/s3/flash.h \
                         targets/s3/tests/nor.c targets/s3/tests/nor.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Itargets/s3 -DS3_FLASH_STORE -o $@ $(filter %.c,$^)

$(BUILD)/update_vectors.h: tests/device/update/native_vectors.py tests/data/signed_list.json tests/data/signed_list.json.sig
	@mkdir -p $(@D)
	$(PYTHON) -B $< > $@.tmp && mv $@.tmp $@

$(BUILD)/update_test_key.h: tests/device/update/native_vectors.py
	@mkdir -p $(@D)
	$(PYTHON) -B $< --key > $@.tmp && mv $@.tmp $@

$(BUILD)/test_s3_update: tests/device/update/native.c $(S3_UPDATE) $(S3_UPDATE_HEADERS) tests/test.h \
                         $(BUILD)/update_vectors.h $(BUILD)/update_test_key.h
	$(CC) $(CFLAGS) $(SAN) -Itargets/s3 -I$(BUILD) -include $(BUILD)/update_test_key.h \
	    -o $@ $(filter %.c,$^)

# The signed list of official packages on the NOR model. Lists are signed
# with a key made for each build into $(BUILD)/official, trusted only here.
$(BUILD)/official/vectors.h: tests/device/official/vectors.py tools/release/apps_list.py \
                             tools/release/public_keys.py sumios.json tests/data/signed_list.json
	$(PYTHON) -B $< $(@D)

$(BUILD)/test_s3_official: tests/device/official/native.c targets/s3/update/official.c \
                           targets/s3/update/official.h targets/s3/tests/nor.c targets/s3/tests/nor.h \
                           $(S3_UPDATE) $(S3_UPDATE_HEADERS) tests/test.h $(BUILD)/official/vectors.h
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -Itargets/s3 -I$(BUILD)/official \
	    -include $(BUILD)/official/key.h -o $@ $(filter %.c,$^)

# The apps on the card through the library, and the launch gate on the
# list of official packages signed by the key of this build.
$(BUILD)/test_s3_apps: targets/s3/tests/test_apps.c targets/s3/card/apps.c targets/s3/card/apps.h \
                       targets/s3/boot/catalog/gate.c targets/s3/boot/catalog/gate.h \
                       targets/s3/update/official.c targets/s3/update/official.h \
                       targets/s3/tests/nor.c targets/s3/tests/nor.h components/system/src/library.c \
                       components/system/src/catalog.c components/system/include/system/library.h \
                       components/system/src/opener.c components/system/include/system/opener.h \
                       targets/s3/card/permit.c targets/s3/card/permit.h targets/s3/store.c targets/s3/store.h \
                       $(S3_UPDATE) $(S3_UPDATE_HEADERS) tests/test.h $(BUILD)/official/vectors.h
	$(CC) $(CFLAGS) $(SAN) -Itargets/s3 -I$(BUILD)/official -include $(BUILD)/official/key.h \
	    -o $@ $(filter %.c,$^)

# Data of an app in the pages that no app uses, with a power cut in every change.
$(BUILD)/test_s3_apps_data: targets/s3/tests/test_apps_data.c targets/s3/card/apps.c targets/s3/card/apps.h \
                            targets/s3/boot/catalog/gate.c targets/s3/boot/catalog/gate.h targets/s3/boot/loader/sha256.c \
                            components/system/src/library.c components/system/src/catalog.c \
                            components/system/include/system/library.h components/system/include/system/catalog.h \
                            components/system/src/opener.c components/system/include/system/opener.h \
                            sdk/include/sumios/flash.h targets/s3/tests/nor.h targets/s3/flash.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Itargets/s3 -o $@ $(filter %.c,$^)

comma := ,

# The owner's list of allowed apps in the settings store. The reserved ids are
# compared with direct.c for every app here.
$(BUILD)/test_s3_permit: targets/s3/tests/test_permit.c targets/s3/card/permit.c targets/s3/card/permit.h \
                         targets/s3/card/apps.h targets/s3/store.c targets/s3/store.h targets/s3/tests/nor.c \
                         targets/s3/tests/nor.h components/system/src/direct/direct.c \
                         components/system/src/direct/direct.h tests/test.h $(wildcard apps/*/app.json)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FLASH_STORE -Itargets/s3 -Icomponents/system/src/direct \
	    -DAPP_IDS='$(patsubst apps/%/app.json,"%"$(comma),$(sort $(wildcard apps/*/app.json)))' -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_card: targets/s3/tests/test_card.c targets/s3/tests/card_disk.c targets/s3/tests/card_model.c \
                      targets/s3/tests/card_disk.h targets/s3/tests/card_model.h tests/test.h \
                      targets/s3/card/read.c targets/s3/card/blocks.c targets/s3/card/sd.c targets/s3/card/fat.c targets/s3/update/ota.c \
                      $(wildcard targets/s3/card/*.h) $(S3_UPDATE) $(S3_UPDATE_HEADERS) \
                      $(BUILD)/update_vectors.h $(BUILD)/update_test_key.h
	$(CC) $(CFLAGS) $(SAN) -DS3_FILE_TEST -I$(BUILD) -include $(BUILD)/update_test_key.h -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_map: targets/s3/tests/test_map.c targets/s3/boot/catalog/map.c targets/s3/boot/catalog/map.h \
                     targets/s3/boot/loader/sha256.c targets/s3/boot/loader/sha256.h \
                     targets/s3/boot/loader/image.h components/system/src/catalog.c \
                     components/system/include/system/catalog.h sdk/package.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

S3_FILES := $(addprefix targets/s3/card/,sd.c fat.c blocks.c names.c volume.c directory.c files.c) \
            components/portal/src/path.c targets/s3/tests/card_model.c targets/s3/tests/files_disk.c
S3_NCM := targets/s3/usb/ncm.c targets/s3/usb/otg.c targets/s3/tests/usb_model.c \
          targets/s3/usb/ncm.h targets/s3/usb/otg.h targets/s3/tests/usb_model.h
$(BUILD)/test_s3_otg: targets/s3/tests/test_otg.c targets/s3/usb/otg.c targets/s3/usb/otg.h \
                     targets/s3/tests/usb_model.c targets/s3/tests/usb_model.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

S3_MSC := targets/s3/usb/msc.c targets/s3/usb/otg.c targets/s3/tests/msc_host.c targets/s3/tests/usb_model.c \
          targets/s3/usb/msc.h targets/s3/usb/otg.h targets/s3/tests/msc_host.h targets/s3/tests/usb_model.h
$(BUILD)/test_s3_msc: targets/s3/tests/test_msc.c $(S3_MSC) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# A computer writes a FAT through the drive, then the system mounts the card.
$(BUILD)/test_s3_msc_fat: targets/s3/tests/test_msc_fat.c $(S3_MSC) \
                         $(addprefix targets/s3/card/,fat.c names.c volume.c directory.c files.c) \
                         components/portal/src/path.c components/portal/src/utf8.h \
                         components/portal/include/portal/path.h components/portal/include/portal/private.h \
                         components/system/src/fat.h sdk/include/sumios/files.h sdk/include/sumios/system.h \
                         $(wildcard targets/s3/card/*.h) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DMSC_DISK_BLOCKS=4137 -Icomponents/portal/src -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_storage: targets/s3/tests/test_storage.c targets/s3/card/storage.c targets/s3/card/format.c \
                         $(filter-out targets/s3/tests/files_disk.c,$(S3_FILES)) $(wildcard targets/s3/card/*.h) \
                         targets/s3/tests/card_model.h $(BUILD)/ram/ram_plan.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FILE_TEST -I$(BUILD)/ram -Icomponents/portal/src -o $@ $(filter %.c,$^)

# The card lent and taken back, with what else in the system reads the card.
# The test includes files.c to look into its table.
$(BUILD)/test_s3_drive: targets/s3/tests/test_drive.c targets/s3/drive.c targets/s3/drive.h $(S3_MSC) $(S3_FILES) \
                       targets/s3/card/read.c targets/s3/playback.c targets/s3/transfer.c \
                       $(addprefix targets/s3/svc/,card.c accounts.c access.c rules.c) targets/s3/ssh/key.c \
                       targets/s3/boot/loader/sha256.c $(wildcard components/audio/src/*.c) \
                       $(addprefix components/player/src/,machine.c resample.c tracks.c) targets/s3/tests/silence.h \
                       $(wildcard targets/s3/*.h targets/s3/card/*.h targets/s3/svc/*.h targets/s3/tests/*.h) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_CARD -DS3_BOOT_APPS -DS3_FILE_TEST -Icomponents/portal/src \
	    -Icomponents/system/src/direct -o $@ $(filter-out targets/s3/card/files.c,$(filter %.c,$^)) -lm

$(BUILD)/test_s3_ncm: targets/s3/tests/test_ncm.c $(S3_NCM) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# Shared SHA-384/512, AES-GCM, P-256 and P-384, checked against OpenSSL
# and the vendored NIST CAVP and Wycheproof files.
S3_CRYPTO := $(addprefix targets/s3/crypto/,aes_soft.c bn.c bn_soft.c ec.c ec_map.c gcm.c ghash.c sha512.c sha512_soft.c)
S3_CRYPTO_HEADERS := $(wildcard targets/s3/crypto/*.h)
$(BUILD)/test_s3_tls_ec: targets/s3/tests/test_tls_ec.c $(S3_CRYPTO) $(S3_CRYPTO_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -o $@ $(filter %.c,$^) -lcrypto

# The SSH client's own primitives: Ed25519 and OpenSSH's chacha20-poly1305
# pieces, against RFC 8032, RFC 8439 and OpenSSL.
S3_SSH_CRYPTO := targets/s3/ssh/ed25519.c targets/s3/tls/aead.c targets/s3/tls/curve.c targets/s3/tls/hash.c \
                 targets/s3/boot/loader/sha256.c $(S3_CRYPTO)
$(BUILD)/test_s3_ssh_crypto: targets/s3/tests/test_ssh_crypto.c $(S3_SSH_CRYPTO) targets/s3/ssh/ed25519.h \
                             $(S3_CRYPTO_HEADERS) targets/s3/tls/crypto.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -o $@ $< $(S3_SSH_CRYPTO) -lcrypto

# The names of login keys and OpenSSH's private key files.
S3_SSH_KEY := $(addprefix targets/s3/ssh/,key.c keyfile.c ed25519.c) $(filter-out targets/s3/ssh/%,$(S3_SSH_CRYPTO))
$(BUILD)/test_s3_ssh_key: targets/s3/tests/test_ssh_key.c $(S3_SSH_KEY) targets/s3/tls/cert.c targets/s3/tls/rsa.c $(BUILD)/s3_roots.c \
                          $(wildcard targets/s3/ssh/*.h) $(S3_CRYPTO_HEADERS) $(wildcard targets/s3/tls/*.h) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tls -o $@ $(filter %.c,$^) -lcrypto

# The SSH client against a scripted server on OpenSSL, one break at a time.
S3_SSH := targets/s3/ssh/ssh.c targets/s3/ssh/packet.c targets/s3/tls/rsa.c $(S3_SSH_CRYPTO)
$(BUILD)/test_s3_ssh: targets/s3/tests/test_ssh.c targets/s3/tests/ssh_server.c $(S3_SSH) \
                      $(wildcard targets/s3/ssh/*.h) targets/s3/tests/ssh_server.h $(S3_CRYPTO_HEADERS) \
                      targets/s3/tls/crypto.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -o $@ $< \
	    targets/s3/tests/ssh_server.c $(S3_SSH) -lcrypto -lpthread

# WireGuard (wg/): BLAKE2s and HChaCha20 vectors, then the handshake,
# data and timers against a scripted peer written on OpenSSL alone.
S3_WG := targets/s3/wg/wg.c targets/s3/wg/blake2s.c targets/s3/tls/aead.c targets/s3/tls/curve.c targets/s3/tls/hash.c \
         targets/s3/boot/loader/sha256.c $(S3_CRYPTO)
$(BUILD)/test_s3_wg: targets/s3/tests/test_wg.c targets/s3/tests/wg_peer.c $(S3_WG) \
                     $(wildcard targets/s3/wg/*.h) targets/s3/tests/wg_peer.h targets/s3/tls/crypto.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -o $@ $< targets/s3/tests/wg_peer.c $(S3_WG) -lcrypto

# The same engine against a real peer: the Linux kernel's, in a network
# namespace of its own, which needs root. Skips without it. WG_INTEROP
# takes the script's options, such as --quick or --peer COMMAND.
$(BUILD)/wg_try: targets/s3/tests/wg_try.c $(S3_WG) $(wildcard targets/s3/wg/*.h) targets/s3/tls/crypto.h $(S3_CRYPTO_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(S3_WG)

test-s3-wg-interop: $(BUILD)/wg_try targets/s3/tests/wg_interop.py
	$(PYTHON) -BS targets/s3/tests/wg_interop.py $(WG_INTEROP) $(BUILD)/wg_try

# The VPN files the native build takes from components/: the os_vpn_* calls,
# the WireGuard profile and route rules and the OpenVPN profile grammar.
VPN_HEADERS := $(wildcard components/vpn/*.h components/vpn/include/vpn/*.h)
$(BUILD)/test_vpn_%: CFLAGS += -Icomponents/vpn -Icomponents/vpn/include
$(BUILD)/test_vpn_sdk: tools/vpn/test_sdk.c components/system/src/vpn.c $(VPN_HEADERS) $(HEADERS)
$(BUILD)/test_vpn_wg: tools/vpn/test_wg.c components/vpn/wg_profile.c components/vpn/wg_transport.c $(VPN_HEADERS)
$(BUILD)/test_vpn_openvpn: tools/vpn/test_openvpn.c components/vpn/openvpn.c $(VPN_HEADERS)
$(BUILD)/test_vpn_sdk $(BUILD)/test_vpn_wg $(BUILD)/test_vpn_openvpn:
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The SSH client against OpenSSH's sshd, run unprivileged on 127.0.0.1
# with its own config and keys in $(BUILD)/ssh_interop. Skips without sshd.
$(BUILD)/ssh_try: targets/s3/tests/ssh_try.c $(S3_SSH) $(addprefix targets/s3/ssh/,key.c keyfile.c) targets/s3/tls/cert.c \
                  $(BUILD)/s3_roots.c $(wildcard targets/s3/ssh/*.h targets/s3/tls/*.h)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tls -o $@ $(filter %.c,$^) -lcrypto

test-s3-ssh-interop: $(BUILD)/ssh_try targets/s3/tests/ssh_interop.py
	$(PYTHON) -BS targets/s3/tests/ssh_interop.py $(BUILD)/ssh_try $(BUILD)/ssh_interop

# Signing in the code of the chip takes the same way for every key. Skips
# without its compiler.
test-s3-ssh-time:
	CC="$(CC)" OPENSSL_FLAGS="$(OPENSSL_FLAGS)" $(PYTHON) -BS targets/s3/tests/ssh_time.py $(BUILD)/ssh_time

$(BUILD)/test_s3_tls_vectors: targets/s3/tests/test_tls_vectors.c $(S3_CRYPTO) $(S3_CRYPTO_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

test-s3-vectors: $(BUILD)/test_s3_tls_vectors targets/s3/tests/tls_vectors.py
	$(PYTHON) -BS targets/s3/tests/tls_vectors.py | $(BUILD)/test_s3_tls_vectors

# The TLS client, checked against OpenSSL keys, certificates and a local
# openssl s_server. Nothing leaves 127.0.0.1. The trust store is made
# from the checked-in Mozilla roots; the build never fetches them.
$(BUILD)/s3_roots.c: targets/s3/tls/roots.py targets/s3/tls/roots/names.txt targets/s3/tls/roots/mozilla.crt
	@mkdir -p $(@D)
	$(PYTHON) -BS $< targets/s3/tls/roots/names.txt targets/s3/tls/roots/mozilla.crt $@

S3_TLS := $(addprefix targets/s3/tls/,aead.c cert.c curve.c hash.c rsa.c) targets/s3/boot/loader/sha256.c \
          $(S3_CRYPTO) $(BUILD)/s3_roots.c
S3_TLS_HEADERS := $(wildcard targets/s3/tls/*.h) targets/s3/boot/loader/sha256.h targets/s3/vault.h tests/test.h \
                  $(S3_CRYPTO_HEADERS)
S3_TLS_CHAIN := targets/s3/tests/tls_chain.c targets/s3/tests/tls_chain.h
OPENSSL_FLAGS := $(if $(OPENSSL_ROOT),-I$(OPENSSL_ROOT)/include -L$(OPENSSL_ROOT)/lib)
$(BUILD)/test_s3_tls_interop: targets/s3/tests/test_tls_interop.c $(S3_TLS) $(S3_TLS_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tls -o $@ $(filter %.c,$^) -lcrypto

$(BUILD)/test_s3_tls_cert: targets/s3/tests/test_tls_cert.c $(S3_TLS_CHAIN) $(S3_TLS) $(S3_TLS_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tls -o $@ $(filter-out targets/s3/tls/cert.c,$(filter %.c,$^)) -lcrypto

$(BUILD)/test_s3_tls: targets/s3/tests/test_tls.c targets/s3/tls/client.c $(S3_TLS_CHAIN) $(S3_TLS) $(S3_TLS_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tls -o $@ $< targets/s3/tests/tls_chain.c $(S3_TLS) -lssl -lcrypto

# The TLS server against libssl clients and openssl s_client on 127.0.0.1,
# with an identity made by the release script in the build directory.
$(BUILD)/test_s3_tls_server: targets/s3/tests/test_tls_server.c targets/s3/tls/server.c tools/portal/portal-tls.sh \
                             $(S3_TLS_CHAIN) $(S3_TLS) $(S3_TLS_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tls -DSCRATCH='"$(BUILD)/tls_server"' -o $@ $< \
	    targets/s3/tests/tls_chain.c $(S3_TLS) -lssl -lcrypto

# The IPv4 stack and its services against simulated peers. The QEMU
# test link is Xtensa only. Nothing leaves the process.
S3_IP := $(filter-out targets/s3/ip/opencores.c,$(wildcard targets/s3/ip/*.c)) targets/s3/boot/loader/sha256.c
S3_IP_HEADERS := $(wildcard targets/s3/ip/*.h) targets/s3/tests/ip_wire.h targets/s3/boot/loader/sha256.h tests/test.h
$(BUILD)/test_s3_ip_%: targets/s3/tests/test_ip_%.c $(S3_IP) $(S3_IP_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(S3_IP)

# TLS on top of the native TCP, with OpenSSL as the server.
$(BUILD)/test_s3_ip_tls: targets/s3/tests/test_ip_tls.c targets/s3/tls/client.c $(S3_IP) $(S3_IP_HEADERS) $(S3_TLS) $(S3_TLS_CHAIN) $(S3_TLS_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tls -o $@ $< targets/s3/tls/client.c targets/s3/tests/tls_chain.c $(filter-out targets/s3/boot/loader/sha256.c,$(S3_TLS)) $(S3_IP) -lssl -lcrypto

# What the native Portal says of itself.
$(BUILD)/s3_version.h: targets/s3/version.sh version.txt
	@mkdir -p $(@D)
	sh $< > $@

# The desktop of the Portal, as the release firmware carries it.
$(BUILD)/portal_web.c: tools/portal/pack.py components/portal/extensions.json \
                       $(shell find components/portal/web components/portal/text apps/*/portal -type f ! -name '.*') \
                       $(wildcard apps/*/app.json components/ui/icons/*.svg)
	@mkdir -p $(@D)
	$(PYTHON) -BS $< $@

# The Portal with the real account files, forms and direct.c. Its heap goes
# to the room as on the board.
S3_PEM := $(filter-out targets/s3/boot/loader/sha256.c,$(S3_TLS))
S3_SETTINGS := $(addprefix targets/s3/svc/,settings.c access.c accounts.c rules.c room.c glue.c) $(S3_PEM) \
               $(addprefix targets/s3/ssh/,key.c keyfile.c ed25519.c) \
               targets/s3/card/apps.c targets/s3/card/install.c targets/s3/boot/catalog/gate.c targets/s3/fiber.c targets/s3/tests/fiber_host.c \
               components/system/src/library.c components/system/src/opener.c components/system/src/catalog.c
$(BUILD)/net_bridge_dev: CFLAGS += -DS3_STORE_DEV
$(BUILD)/net_bridge: CFLAGS += -DS3_WIFI_SHOWN
$(BUILD)/net_bridge_dev: targets/s3/update/official.c targets/s3/update/p256.c targets/s3/update/dev_apps_key.h
$(BUILD)/net_bridge_dev $(BUILD)/net_bridge: targets/s3/tests/net_bridge.c targets/s3/store_source.h $(S3_SETTINGS) components/system/src/direct/direct.c \
                     $(S3_TLS_HEADERS) $(wildcard targets/s3/svc/*.h targets/s3/wifi/*.h) targets/s3/fiber.h $(S3_NCM) $(S3_FILES) $(BUILD)/s3_version.h \
                     $(BUILD)/portal_web.c \
                     $(wildcard targets/s3/net/*.[ch] targets/s3/ip/*.[ch] targets/s3/card/*.h) $(HEADERS) \
                     targets/s3/boot/loader/sha256.c targets/s3/boot/loader/sha256.h \
                     targets/s3/vault.h targets/s3/civil.h targets/s3/tests/files_disk.h \
                     targets/s3/net/usb_dhcp.h components/portal/src/utf8.h \
                     targets/s3/mirror.c targets/s3/tests/vault_engine.c $(wildcard targets/s3/*.h) \
                     $(addprefix components/portal/src/,auth.c request.c name.c json.c mdns.c store.c screen.c) \
                     $(S3_PREFS) $(BUILD)/components/shell/src/cities.o components/system/src/city_api.c $(SHELL_TEXT)/text.o components/update/src/json.c
	$(CC) $(CFLAGS) $(SAN) -Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free \
	    -c components/system/src/direct/direct.c -o $@_direct.o
	$(CC) $(CFLAGS) $(SAN) -DS3_FILE_TEST -DS3_LARGE_DISK -DS3_FLASH_STORE -DS3_BOOT_APPS -Icomponents/portal/src -Icomponents/system/src/direct -I$(BUILD) \
	    -Itargets/s3/tls -I$(TEXT)/targets/s3 -o $@ \
	    $(filter-out targets/s3/ip/opencores.c targets/s3/net/portal.c targets/s3/store.c %/text.c %/direct.c,$(filter %.c,$^)) $(filter %.o,$^) $@_direct.o

# What a package from USB goes through: the library, the owner's list and the
# settings store are the device's own.
S3_TRANSFER_APPS := targets/s3/transfer_apps.c $(addprefix targets/s3/card/,apps.c permit.c install.c) $(S3_FILES) \
                    targets/s3/boot/catalog/gate.c targets/s3/boot/loader/sha256.c targets/s3/store.c \
                    targets/s3/tests/nor.c components/system/src/library.c components/system/src/opener.c components/system/src/catalog.c \
                    targets/s3/tests/transfer_library.h targets/s3/tests/card_model.h targets/s3/tests/files_disk.h \
                    targets/s3/tests/nor.h $(wildcard targets/s3/*.h targets/s3/card/*.h targets/s3/boot/loader/*.h \
                    targets/s3/boot/catalog/*.h targets/s3/svc/settings.h)
$(BUILD)/transfer_bridge: targets/s3/tests/transfer_bridge.c targets/s3/transfer.c $(S3_TRANSFER_APPS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FILE_TEST -DS3_FLASH_STORE -Icomponents/portal/src -o $@ $(filter %.c,$^)

# Its install, with flash that fails or stops at every step, and the texts of
# the transfer screen in every language.
$(BUILD)/test_s3_transfer_apps: targets/s3/tests/test_transfer_apps.c $(S3_TRANSFER_APPS) $(TEXT)/targets/s3/text/text.c \
                                $(addprefix components/gfx/src/,text.c color.c surface.c) \
                                $(addprefix components/gfx/assets/,latin.c font_inter_12_600.c font_inter_15_600.c) \
                                tests/test.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FILE_TEST -DS3_FLASH_STORE -Icomponents/portal/src -I$(TEXT)/targets/s3 \
	    -o $@ $(filter %.c,$^)

# The large disk keeps more than one sector of links.
$(BUILD)/test_s3_files $(BUILD)/test_s3_files_large: targets/s3/tests/test_files.c $(S3_FILES) targets/s3/ssh/key.c targets/s3/svc/accounts.c targets/s3/svc/access.c targets/s3/svc/rules.c \
                       targets/s3/store.c targets/s3/store.h targets/s3/boot/loader/sha256.c targets/s3/svc/access.h targets/s3/svc/rules.h $(wildcard targets/s3/card/*.h) \
                       targets/s3/tests/card_model.h targets/s3/tests/files_disk.h components/system/src/fat.h \
                       components/portal/include/portal/private.h components/portal/src/utf8.h \
                       components/portal/include/portal/path.h sdk/include/sumios/files.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FILE_TEST $(if $(findstring _large,$@),-DS3_LARGE_DISK) -Icomponents/portal/src -Icomponents/system/src/direct -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_fat: targets/s3/tests/test_fat.c targets/s3/tests/card_disk.c targets/s3/tests/card_disk.h \
                     targets/s3/card/fat.c targets/s3/card/fat.h targets/s3/tests/card_model.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_sd: targets/s3/tests/test_sd.c targets/s3/tests/card_model.c targets/s3/tests/card_model.h \
                    targets/s3/card/sd.c targets/s3/card/sd.h targets/s3/card/spi.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_format: targets/s3/tests/test_format.c targets/s3/format.c targets/s3/format.h \
                         targets/s3/decimal.c targets/s3/decimal.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The freestanding string functions, renamed beside the C library's.
$(BUILD)/test_s3_string: targets/s3/tests/test_string.c targets/s3/app_string.c targets/s3/decimal.c \
                        targets/s3/decimal.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< targets/s3/decimal.c

# Fibers on the host: one thread per fiber, one turn token.
$(BUILD)/test_s3_fiber: targets/s3/tests/test_fiber.c targets/s3/fiber.c targets/s3/tests/fiber_host.c \
                        targets/s3/fiber.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^) -lpthread

# The service seam on host fibers against a local OpenSSL server, with the
# release weather.c, forecast.c and city_api.c unchanged on top.
S3_SVC := $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c network.c download.c md5.c trust.c tasks.c) \
          targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/tests/svc_posix.c \
          components/system/src/weather.c components/system/src/city_api.c \
          components/system/src/direct/ftp.c targets/s3/tls/client.c
$(BUILD)/test_s3_svc: targets/s3/tests/test_svc.c $(S3_SVC) $(S3_TLS_CHAIN) $(S3_TLS) $(S3_TLS_HEADERS) \
                      $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                      targets/s3/fiber.h targets/s3/tests/svc_posix.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -Itargets/s3/tls -Itargets/s3/svc/compat -Icomponents/system/src/direct \
	    -Itargets/s3/tests -o $@ $< $(S3_SVC) targets/s3/tests/tls_chain.c $(S3_TLS) $(OBJECTS) \
	    $(LDLIBS) -lssl -lcrypto -lpthread

# The native Store and system update on the same seam. The update key is
# made for each build into $(BUILD)/svc_store and trusted only here.
$(BUILD)/svc_store/key.h: tests/device/svc_store/keys.py tools/release/public_keys.py
	@mkdir -p $(@D)
	$(PYTHON) -BS $< $(@D)

S3_SVC_FETCH := $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c download.c trust.c tasks.c) \
                targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/tests/svc_posix.c targets/s3/tls/client.c \
                targets/s3/update/auth.c targets/s3/update/p256.c components/update/src/json.c \
                components/update/src/update.c
S3_SVC_FETCH_HEADERS := targets/s3/tests/svc_server.h $(S3_TLS_CHAIN) $(S3_TLS) $(S3_TLS_HEADERS) \
                        $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h \
                        targets/s3/update/*.h targets/s3/card/*.h) $(BUILD)/svc_store/key.h $(HEADERS)
S3_SVC_FETCH_FLAGS = $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -Itargets/s3/tls -Itargets/s3/svc/compat -Itargets/s3/tests \
                     -include $(BUILD)/svc_store/key.h -DSVC_TEST_KEY_FILE='"$(BUILD)/svc_store/key.pem"'
$(BUILD)/test_s3_svc_update: targets/s3/tests/test_svc_update.c targets/s3/svc/system_update.c targets/s3/update/ota.c \
                             $(S3_SVC_FETCH) $(S3_SVC_FETCH_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(S3_SVC_FETCH_FLAGS) -o $@ $< targets/s3/svc/system_update.c targets/s3/update/ota.c \
	    $(S3_SVC_FETCH) targets/s3/tests/tls_chain.c $(S3_TLS) $(LDLIBS) -lssl -lcrypto -lpthread

# The Store with the installer, the library, the signed list and the file
# system as on the board. Its card and its flash are in memory.
$(BUILD)/svc_store/store_summaries.h: targets/s3/svc/summaries.py tools/apps/publish.py apps/shelves.json $(wildcard apps/*/app.json) \
                                      $(wildcard components/portal/text/*.json)
	@mkdir -p $(@D)
	$(PYTHON) -BS $< $@
S3_SVC_STORE := targets/s3/svc/app_store.c targets/s3/card/install.c targets/s3/card/apps.c targets/s3/update/official.c \
                targets/s3/boot/catalog/gate.c components/system/src/library.c components/system/src/opener.c components/system/src/catalog.c \
                $(filter %.c,$(S3_FILES)) $(S3_SVC_FETCH)
$(BUILD)/test_s3_dev_store: CFLAGS += -DS3_STORE_DEV
$(BUILD)/test_s3_dev_store $(BUILD)/test_s3_svc_store: targets/s3/tests/test_svc_store.c $(S3_SVC_STORE) $(S3_SVC_FETCH_HEADERS) \
                            targets/s3/store_source.h \
                            targets/s3/boot/catalog/gate.h targets/s3/tests/files_disk.h targets/s3/tests/card_model.h \
                            components/system/include/system/library.h $(BUILD)/svc_store/store_summaries.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(S3_SVC_FETCH_FLAGS) -I$(BUILD)/svc_store -DS3_FILE_TEST -DS3_LARGE_DISK -Icomponents/portal/src \
	    -o $@ $< $(S3_SVC_STORE) targets/s3/tests/tls_chain.c $(S3_TLS) $(LDLIBS) -lssl -lcrypto -lpthread

# News, Nami and the chat service on the same seam. The release direct
# files compile unchanged with their calloc, malloc and free on the fixed
# pool in svc/glue.c, except mail.c, whose block is a lease in the room.
S3_DIRECT := $(addprefix components/system/src/direct/,direct.c feeds.c api.c ftp.c mail.c)
S3_DIRECT_OBJECTS = $(addprefix $(@D)/svc_apps/,direct.o feeds.o api.o ftp.o mail.o)
S3_SVC_APPS := $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c network.c md5.c trust.c tasks.c glue.c chat.c music.c) \
               targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/tests/svc_posix.c targets/s3/tls/client.c
$(BUILD)/test_s3_svc_apps: targets/s3/tests/test_svc_apps.c $(S3_SVC_APPS) $(S3_DIRECT) $(S3_TLS_CHAIN) $(S3_TLS) \
                           $(S3_TLS_HEADERS) components/system/src/direct/direct.h components/system/src/chat_wire.h \
                           $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                           targets/s3/fiber.h targets/s3/tests/svc_posix.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)/svc_apps
	for f in $(S3_DIRECT); do \
	    heap="-Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free"; \
	    case $$f in *mail.c) heap="-Dmalloc=svc_lent_malloc -Dfree=svc_lent_free";; esac; \
	    $(CC) $(CFLAGS) $(SAN) $$heap -c $$f -o $(@D)/svc_apps/$$(basename $$f .c).o || exit 1; \
	done
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -Itargets/s3/tls -Itargets/s3/svc/compat -Icomponents/system/src/direct \
	    -Itargets/s3/tests -o $@ $< $(S3_SVC_APPS) $(S3_DIRECT_OBJECTS) \
	    targets/s3/tests/tls_chain.c $(S3_TLS) $(OBJECTS) $(LDLIBS) -lssl -lcrypto -lpthread

# Mail and FTP on the same seam, against scripted local servers, with FTP's
# files on the native FAT (svc/card.c) of a card in RAM.
S3_SVC_MAIL := $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c network.c md5.c trust.c tasks.c glue.c card.c music.c) \
               targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/tests/svc_posix.c targets/s3/tests/lockstep.c \
               targets/s3/tls/client.c $(addprefix targets/s3/card/,fat.c names.c volume.c directory.c files.c) \
               targets/s3/tests/ram_card.c
$(BUILD)/test_s3_lockstep: targets/s3/tests/test_lockstep.c targets/s3/tests/lockstep.c targets/s3/tests/svc_posix.c \
                          targets/s3/tests/lockstep.h targets/s3/tests/svc_posix.h targets/s3/svc/transport.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -Itargets/s3/tests -o $@ $(filter %.c,$^) $(LDLIBS) -lssl -lcrypto

$(BUILD)/test_s3_svc_mail: targets/s3/tests/test_svc_mail.c $(S3_SVC_MAIL) $(S3_DIRECT) $(S3_TLS_CHAIN) $(S3_TLS) \
                           $(S3_TLS_HEADERS) components/system/src/direct/direct.h $(wildcard targets/s3/card/*.h) \
                           $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                           targets/s3/fiber.h targets/s3/tests/svc_posix.h targets/s3/tests/lockstep.h \
                           targets/s3/tests/ram_card.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)/svc_apps
	for f in $(S3_DIRECT); do \
	    heap="-Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free"; \
	    case $$f in *mail.c) heap="-Dmalloc=svc_lent_malloc -Dfree=svc_lent_free";; esac; \
	    $(CC) $(CFLAGS) $(SAN) $$heap -c $$f -o $(@D)/svc_apps/mail-$$(basename $$f .c).o || exit 1; \
	done
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Icomponents/system/src/direct -Icomponents/portal/src -Itargets/s3/tests -o $@ $< $(S3_SVC_MAIL) \
	    $(addprefix $(@D)/svc_apps/mail-,direct.o feeds.o api.o ftp.o mail.o) \
	    targets/s3/tests/tls_chain.c $(S3_TLS) $(OBJECTS) $(LDLIBS) -lssl -lcrypto -lpthread

# Host tests of memory that is left while idle (targets/s3/tests/idle.h).
# AddressSanitizer does not look at an access to a static array that it can
# prove to be in bounds, unless clang is told to; the poison would miss it.
S3_IDLE = -DS3_IDLE_TEST $(shell $(CC) -mllvm -asan-opt-globals=0 -x c -fsyntax-only /dev/null \
	2>/dev/null && echo -mllvm -asan-opt-globals=0)

# The stream player (svc/play.c), the play_* calls (svc/player.c) and
# music_command (svc/music.c) feeding
# the native player against a local server that paces the repository's
# test MP3s by the client's virtual clock. The last cases take the arena
# (arena.c) from under them.
S3_SVC_PLAY := $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c tasks.c trust.c play.c player.c music.c album_fetch.c) targets/s3/playback.c \
               targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/tests/svc_posix.c targets/s3/tests/lockstep.c targets/s3/tls/client.c \
               targets/s3/arena.c
$(BUILD)/test_s3_svc_play: targets/s3/tests/test_svc_play.c $(S3_SVC_PLAY) $(S3_TLS_CHAIN) $(S3_TLS) \
                           $(S3_TLS_HEADERS) targets/s3/tests/idle.h targets/s3/playback.h components/system/src/direct/direct.h \
                           $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                           targets/s3/fiber.h targets/s3/tests/svc_posix.h targets/s3/tests/lockstep.h $(OBJECTS) $(HEADERS) \
                           targets/s3/arena.h targets/s3/tests/arena_block.h $(wildcard targets/s3/wifi/*.h) \
                           sdk/package.h $(BUILD)/ram/ram_plan.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -DS3_BOOT_APPS $(S3_IDLE) -Itargets/s3 -Itargets/s3/tls \
	    -Itargets/s3/svc/compat -Icomponents/system/src/direct -Itargets/s3/tests -I$(BUILD)/ram -Isdk \
	    -o $@ $< $(S3_SVC_PLAY) \
	    targets/s3/tests/tls_chain.c $(S3_TLS) $(OBJECTS) $(LDLIBS) -lssl -lcrypto -lpthread

# GitHub and Docker on the same seam, against a local GitHub REST server and
# a Docker Engine server that asks for a client certificate.
S3_SVC_GITHUB := $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c network.c md5.c trust.c tasks.c glue.c music.c) \
                 targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/tests/svc_posix.c \
                 targets/s3/tests/lockstep.c targets/s3/tls/client.c
$(BUILD)/test_s3_svc_github: targets/s3/tests/test_svc_github.c $(S3_SVC_GITHUB) $(S3_DIRECT) $(S3_TLS_CHAIN) \
                             $(S3_TLS) $(S3_TLS_HEADERS) components/system/src/direct/direct.h \
                             $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                             targets/s3/fiber.h targets/s3/tests/svc_posix.h targets/s3/tests/lockstep.h \
                             $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)/svc_apps
	for f in $(S3_DIRECT); do \
	    heap="-Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free"; \
	    case $$f in *mail.c) heap="-Dmalloc=svc_lent_malloc -Dfree=svc_lent_free";; esac; \
	    $(CC) $(CFLAGS) $(SAN) $$heap -c $$f -o $(@D)/svc_apps/github-$$(basename $$f .c).o || exit 1; \
	done
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Icomponents/system/src/direct -Itargets/s3/tests -o $@ $< $(S3_SVC_GITHUB) \
	    $(addprefix $(@D)/svc_apps/github-,direct.o feeds.o api.o ftp.o mail.o) \
	    targets/s3/tests/tls_chain.c $(S3_TLS) $(OBJECTS) $(LDLIBS) -lssl -lcrypto -lpthread

# SSH through the release direct.c and svc/ssh.c on the same seam, against
# the scripted SSH server.
$(BUILD)/test_s3_svc_ssh: targets/s3/tests/test_svc_ssh.c targets/s3/svc/ssh.c targets/s3/tests/ssh_server.c \
                          $(S3_SVC_MAIL) $(S3_DIRECT) $(S3_TLS) $(S3_TLS_HEADERS) $(wildcard targets/s3/ssh/*) \
                          components/system/src/direct/direct.h targets/s3/tests/ssh_server.h \
                          $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                          targets/s3/fiber.h targets/s3/tests/svc_posix.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)/svc_apps
	for f in $(S3_DIRECT); do \
	    heap="-Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free"; \
	    case $$f in *mail.c) heap="-Dmalloc=svc_lent_malloc -Dfree=svc_lent_free";; esac; \
	    $(CC) $(CFLAGS) $(SAN) $$heap -c $$f -o $(@D)/svc_apps/ssh-$$(basename $$f .c).o || exit 1; \
	done
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Icomponents/system/src/direct -Icomponents/portal/src -Itargets/s3/tests -o $@ $< targets/s3/svc/ssh.c \
	    targets/s3/tests/ssh_server.c $(addprefix targets/s3/ssh/,ssh.c packet.c ed25519.c key.c) \
	    $(filter-out %/music.c,$(S3_SVC_MAIL)) $(addprefix $(@D)/svc_apps/ssh-,direct.o feeds.o api.o ftp.o mail.o) \
	    $(S3_TLS) $(OBJECTS) $(LDLIBS) -lssl -lcrypto -lpthread

# The clock start against a register model that fails on a wrong order.
# It includes the source, and checks that runtime.c takes its answer.
$(BUILD)/test_s3_clock: targets/s3/tests/test_clock.c targets/s3/clock.c targets/s3/clock.h \
                        targets/s3/runtime.c tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $<

# Breaks the clock start in a copy and expects its test to fail.
test-s3-lock-mutants:
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/lock_mutants.py

test-s3-clock-mutants:
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/clock_mutants.py

# The faster flash, likewise. It includes flash.c too, for writes after each outcome.
$(BUILD)/test_s3_flash_speed: targets/s3/tests/test_flash_speed.c targets/s3/flash_speed.c targets/s3/flash_speed.h \
                              targets/s3/flash.c targets/s3/flash.h targets/s3/ram_data.h targets/s3/runtime.c \
                              targets/s3/vendor/on.h $(BUILD)/ram/ram_plan.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD)/ram -o $@ $<

test-s3-flash-mutants: $(BUILD)/ram/ram_plan.h
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/flash_mutants.py $(BUILD)/ram

$(BUILD)/test_s3_scheduler: targets/s3/tests/test_scheduler.c targets/s3/scheduler.c \
                            targets/s3/scheduler.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_store: targets/s3/tests/test_store.c $(S3_PREFS) targets/s3/flash.h \
                        targets/s3/tests/nor.c targets/s3/tests/nor.h \
                        components/board/include/board/backlight.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FLASH_STORE -I$(TEXT)/targets/s3 -o $@ $< \
	    targets/s3/store.c targets/s3/preferences.c targets/s3/tests/nor.c

# The PIN, on the store over the model flash, and its pictures.
$(BUILD)/test_s3_lock: targets/s3/tests/test_lock.c targets/s3/lock.c targets/s3/lock_view.c targets/s3/vault.c \
                       targets/s3/tests/vault_engine.c targets/s3/boot/loader/sha256.c targets/s3/tests/nor.c \
                       $(wildcard targets/s3/*.h) targets/s3/tests/nor.h $(S3_PREFS) $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -DS3_FLASH_STORE -DS3_VAULT_TEST -DS3_LOCK_ROUNDS=1000 -I$(TEXT)/targets/s3 \
	    -o $@ $(filter targets/s3/%.c,$^) $(OBJECTS) $(LDLIBS)

$(BUILD)/test_s3_guard: targets/s3/tests/test_guard.c targets/s3/guard.c targets/s3/guard.h targets/s3/g0.h \
                        targets/s3/crash.c targets/s3/crash.h targets/s3/played.c targets/s3/played.h \
                        targets/s3/scheduler.c targets/s3/scheduler.h targets/s3/boot/loader/trial.h \
                        targets/s3/store.c targets/s3/store.h targets/s3/tests/nor.c \
                        targets/s3/tests/nor.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FLASH_STORE -DS3_GUARD -o $@ $(filter %.c,$^)

# The wall clock over a restart, on a model of the RTC timer.
$(BUILD)/test_s3_rtc: targets/s3/tests/test_rtc.c targets/s3/rtc.c targets/s3/rtc.h targets/s3/civil.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The pass rule of the display probe, tests/device/display.
$(BUILD)/test_s3_display_probe: tests/device/display/test_results.py tests/device/display/results.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(%s -B $< 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(PYTHON)" > $@
	@chmod +x $@

# The pass rule of the clock probe, tests/device/clock.
$(BUILD)/test_s3_clock_probe: tests/device/clock/test_results.py tests/device/clock/results.py \
                              tests/device/clock/layout.py tests/device/clock/parts.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(%s -B $< 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(PYTHON)" > $@
	@chmod +x $@

# display.c, panel.c and show.c against a model of the pads, SPI2, GDMA and the panel.
$(BUILD)/test_s3_display: targets/s3/tests/test_display.c targets/s3/tests/display_model.h \
                          targets/s3/boot/loader/screen.c targets/s3/boot/loader/screen.h targets/s3/boot/loader/image.h \
                          targets/s3/boot/loader/menu_draw.c targets/s3/boot/loader/menu.h targets/s3/boot/loader/pick.h $(BUILD)/menu/letters.h \
                          targets/s3/display.c targets/s3/display.h targets/s3/panel.c targets/s3/panel.h \
                          targets/s3/show.c targets/s3/show.h targets/s3/desktop.h \
                          targets/s3/clock.h components/board/src/sweep.h tests/test.h $(HEADERS) $(OBJECTS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_PANEL_TEST -DS3_DISPLAY_TEST -DS3_COLD_BOOT -DS3_BOOT_SCREEN -Icomponents/board/src -I$(BUILD)/menu -o $@ $< \
	    targets/s3/display.c targets/s3/panel.c targets/s3/show.c targets/s3/boot/loader/screen.c targets/s3/boot/loader/menu_draw.c $(OBJECTS) $(LDLIBS)

# send.c on that board, with a second CPU that takes its turn at any step.
S3_SENDS := $(addprefix targets/s3/,send.c send.h g0.h boot/loader/trial.h strips.h core1.h display.h clock.h desktop.h tests/send_model.h) \
            $(BUILD)/ram/ram_plan.h tests/test.h
$(BUILD)/test_s3_send: targets/s3/tests/test_send.c targets/s3/tests/display_model.h $(S3_SENDS) \
                       targets/s3/display.c targets/s3/panel.c targets/s3/panel.h targets/s3/show.c targets/s3/show.h \
                       targets/s3/boot/loader/screen.h components/board/src/sweep.h $(HEADERS) $(OBJECTS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_SEND=1 -DS3_SEND_TEST -DS3_PANEL_TEST -DS3_DISPLAY_TEST -DS3_COLD_BOOT -Icomponents/board/src \
	    -I$(BUILD)/ram -Itargets/s3 -o $@ $< targets/s3/send.c \
	    targets/s3/display.c targets/s3/panel.c targets/s3/show.c $(OBJECTS) $(LDLIBS) -lpthread

# Who has CPU1, and the registers that hold it.
$(BUILD)/test_s3_core1: targets/s3/tests/test_core1.c targets/s3/core1.c targets/s3/core1.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $<

# Every order of the steps of the two, up to two turns taken away.
$(BUILD)/test_s3_send_order: targets/s3/tests/test_send_order.c $(S3_SENDS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_SEND=1 -DS3_SEND_TEST -DS3_COLD_BOOT -I$(BUILD)/ram -Itargets/s3 -o $@ $< targets/s3/send.c -lpthread

# The chip's RAM ranges and the product's buffers, as the builds take them.
$(BUILD)/ram/ram_plan.h: tools/ram/plan.py tools/ram/chip.json tools/ram/modes.json tools/ram/buffers.json
	$(PYTHON) -B $< --write $(@D)

$(BUILD)/test_s3_ram_start: targets/s3/tests/test_ram_start.c targets/s3/ram_start.c targets/s3/ram_start.h \
                            targets/s3/ram_table.c targets/s3/ram_data.h targets/s3/flash.c targets/s3/flash.h \
                            targets/s3/crash.c targets/s3/crash.h targets/s3/guard.h targets/s3/store.c \
                            targets/s3/store.h \
                            $(BUILD)/ram/ram_plan.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FLASH_STORE -DS3_GUARD -I$(BUILD)/ram -o $@ $< \
	    targets/s3/crash.c targets/s3/store.c

# The arena with a stand-in for every owner of the memory it lies over.
$(BUILD)/test_s3_arena_ble: S3_WITH := -DS3_BLE
$(BUILD)/test_s3_arena $(BUILD)/test_s3_arena_ble: targets/s3/tests/test_arena.c targets/s3/ble/system.h targets/s3/tests/arena_block.h targets/s3/arena.c \
                        targets/s3/arena.h targets/s3/app.h \
                        targets/s3/playback.h $(wildcard targets/s3/svc/*.h targets/s3/wifi/*.h) targets/s3/fiber.h \
                        sdk/package.h \
                        $(BUILD)/ram/ram_plan.h $(HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -I$(BUILD)/ram -Isdk $(S3_WITH) -o $@ $< targets/s3/arena.c

$(BUILD)/test_s3_speaker: targets/s3/tests/test_speaker.c targets/s3/tests/i2s_model.h \
                          targets/s3/i2s.c targets/s3/i2s.h targets/s3/speaker.c targets/s3/speaker.h \
                          targets/s3/effects.c targets/s3/effects.h targets/s3/bus.h \
                          components/system/src/synth.h components/board/src/es8311.h targets/s3/tests/codec_model.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/board/src -Icomponents/system/src -o $@ $< targets/s3/speaker.c targets/s3/effects.c

$(BUILD)/test_s3_notes: targets/s3/tests/test_notes.c targets/s3/tests/i2s_model.h \
                        targets/s3/i2s.c targets/s3/i2s.h targets/s3/notes.c targets/s3/notes.h \
                        targets/s3/voices.h targets/s3/speaker.c targets/s3/speaker.h \
                        targets/s3/effects.c targets/s3/effects.h targets/s3/bus.h targets/s3/pcm.h \
                        targets/s3/playback.h targets/s3/voice.h sdk/include/sumios/devices.h \
                        components/player/src/mix.c components/player/include/player/mix.h \
                        components/system/src/synth.h components/board/src/es8311.h targets/s3/tests/codec_model.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_CARD -DS3_BOOT_APPS -Icomponents/board/src -Icomponents/system/src \
	    -o $@ $< targets/s3/speaker.c targets/s3/effects.c components/player/src/mix.c -lm

S3_PLAYBACK := targets/s3/playback.c targets/s3/pcm.c targets/s3/notes.c $(wildcard components/audio/src/*.c) \
               $(addprefix components/player/src/,machine.c mix.c resample.c tracks.c)
$(BUILD)/test_s3_voice: targets/s3/tests/test_voice.c targets/s3/tests/silence.h $(S3_FILES) $(S3_PLAYBACK) targets/s3/voice.c \
                        $(wildcard components/player/include/player/*.h components/audio/include/audio/*.h) \
                        components/audio/src/mp3_internal.h components/shell/include/shell/live.h \
                        targets/s3/tests/i2s_model.h targets/s3/tests/card_model.h targets/s3/tests/files_disk.h \
                        targets/s3/speaker.c targets/s3/effects.c targets/s3/i2s.c targets/s3/tests/idle.h \
                        $(wildcard targets/s3/card/*.h targets/s3/*.h) components/board/src/es8311.h targets/s3/tests/codec_model.h \
                        components/system/src/synth.h components/system/src/fat.h components/player/include/player/mix.h \
                        targets/s3/svc/board.c targets/s3/svc/svc.h \
                        sdk/include/sumios/files.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_CARD -DS3_BOOT_APPS -DS3_FILE_TEST $(S3_IDLE) -Icomponents/portal/src -Icomponents/board/src -Icomponents/system/src \
		-o $@ $(filter-out targets/s3/i2s.c targets/s3/svc/board.c,$(filter %.c,$^))

# Recorder on the card's real code, on a card that gets full.
$(BUILD)/test_s3_recorder: targets/s3/tests/test_recorder.c apps/recorder/app.c $(wildcard apps/common/*.h targets/s3/card/*.h) \
                           $(S3_FILES) targets/s3/tests/card_model.h targets/s3/tests/files_disk.h components/system/src/fat.h \
                           components/system/src/fonts.c $(TEXT)/apps/recorder/text/text.c $(TEXT)/apps/recorder/text/text.h \
                           $(OBJECTS) $(HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FILE_TEST -DS3_LARGE_DISK -Icomponents/portal/src -I$(TEXT)/apps/recorder/text -o $@ \
		$(filter-out %/path.c,$(filter %.c,$^)) $(APP_OBJECTS) $(LDLIBS)

$(BUILD)/test_s3_ir: targets/s3/tests/test_ir.c targets/s3/ir.c targets/s3/ir.h targets/s3/app.h \
                     targets/s3/clock.h components/board/include/board/pins.h sdk/include/sumios/devices.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $<

$(BUILD)/test_s3_hid_ble: S3_WITH := -DS3_BLE -Icomponents/shell/include
$(BUILD)/test_s3_hid $(BUILD)/test_s3_hid_ble: targets/s3/tests/test_hid.c targets/s3/ble/system.h targets/s3/tests/usb_model.c targets/s3/tests/usb_model.h \
                      targets/s3/usb/hid.c targets/s3/usb/otg.c targets/s3/usb/turn.c targets/s3/usb/hid.h \
                      targets/s3/usb/otg.h targets/s3/app.h sdk/include/sumios/devices.h \
                      components/board/src/bmi270.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS $(S3_WITH) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_vault: targets/s3/tests/test_vault.c targets/s3/tests/vault_engine.c \
                        targets/s3/tests/vault_random.c targets/s3/vault.c targets/s3/vault_gcm.c \
                        targets/s3/crypto/ghash.c targets/s3/crypto/ghash.h \
                        targets/s3/boot/loader/sha256.c targets/s3/boot/loader/sha256.h \
                        targets/s3/vault.h targets/s3/app.h sdk/include/sumios/vault.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -DS3_VAULT_TEST -o $@ $(filter %.c,$^)

# Native Wi-Fi station: host-only, no radio or driver code. The manager
# above it needs the network stack and the store.
S3_WIFI := $(filter-out $(addprefix targets/s3/wifi/,manager.c radio.c system.c),$(wildcard targets/s3/wifi/*.c))
S3_WIFI_HEADERS := $(wildcard targets/s3/wifi/*.h) $(S3_CRYPTO_HEADERS) targets/s3/boot/loader/sha256.h
# What SAE needs besides.
S3_WIFI_SAE := $(addprefix targets/s3/crypto/,bn.c bn_soft.c ec.c ec_map.c) targets/s3/boot/loader/sha256.c
$(BUILD)/test_s3_wifi_crypto: targets/s3/tests/test_wifi_crypto.c targets/s3/wifi/crypto.c \
                              targets/s3/wifi/ccmp.c targets/s3/wifi/frame.c $(S3_WIFI_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_wifi_sae: targets/s3/tests/test_wifi_sae.c $(S3_WIFI_SAE) \
                           $(addprefix targets/s3/wifi/,sae.c wpa3.c crypto.c frame.c) $(S3_WIFI_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_wifi_frames: targets/s3/tests/test_wifi_frames.c targets/s3/wifi/frame.c \
                              targets/s3/wifi/frame.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_wifi_mac: targets/s3/tests/test_wifi_mac.c targets/s3/wifi/mac.c \
                           $(S3_WIFI_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The transmit driver, against a model of the MAC. Only these two host
# programs are built with the transmit switch on.
S3_WIFI_TX := $(CFLAGS) $(SAN) -DWIFI_MAC_TRANSMIT=1
$(BUILD)/test_s3_wifi_tx: targets/s3/tests/test_wifi_tx.c targets/s3/wifi/mac.c targets/s3/wifi/mac_tx.c \
                          targets/s3/tests/wifi_tx_model.h $(S3_WIFI_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_WIFI_TX) -o $@ $(filter %.c,$^)

# The same model with the limits of the product.
$(BUILD)/test_s3_wifi_air: targets/s3/tests/test_wifi_air.c targets/s3/wifi/mac.c targets/s3/wifi/mac_tx.c \
                           targets/s3/tests/wifi_tx_model.h $(S3_WIFI_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_WIFI_TX) -DWIFI_TX_PRODUCT=1 -o $@ $(filter %.c,$^)

$(BUILD)/wifi_tx_bridge: targets/s3/tests/wifi_tx_bridge.c $(S3_WIFI) $(S3_WIFI_SAE) targets/s3/tests/wifi_tx_model.h \
                         $(S3_WIFI_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(S3_WIFI_TX) -o $@ $(filter %.c,$^)

# Native receive PHY: host tests against a register model.
S3_PHY := $(wildcard targets/s3/radio/phy/*.c)
$(BUILD)/test_s3_phy: targets/s3/tests/test_phy.c $(S3_PHY) $(wildcard targets/s3/radio/phy/*.h) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# Its transmit set-up, which only this test and lab images switch on.
$(BUILD)/test_s3_phy_tx: targets/s3/tests/test_phy_tx.c $(S3_PHY) $(wildcard targets/s3/radio/phy/*.h) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DPHY_TRANSMIT=1 -DPHY_TX_PA=9 $(SAN) -o $@ $(filter %.c,$^)

# The measured data of the product, empty or complete.
$(BUILD)/test_s3_phy_txdata: targets/s3/tests/test_phy_tx.c $(S3_PHY) $(wildcard targets/s3/radio/phy/*.h) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -DPHY_TRANSMIT=1 -DPHY_TX_DATA -Wno-unused-function -Wno-unused-variable $(SAN) -o $@ $(filter %.c,$^)

# The joint between the two transmit sides, once the tree holds both.
$(BUILD)/test_s3_wifi_power: targets/s3/tests/test_wifi_power.c targets/s3/radio/wifi_power.h $(S3_PHY) \
                              $(wildcard targets/s3/radio/phy/*.h targets/s3/wifi/mac*.h) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_WIFI_TX) -DPHY_TRANSMIT=1 -o $@ $(filter %.c,$^)

.PHONY: test-s3-phy-quiet
test-s3-phy-quiet:
	CC="$(CC)" python3 targets/s3/tests/phy_quiet.py

# The radio under the manager: the PHY code, the receive driver and the
# calibration in slices, against models of both.
S3_RADIO := $(addprefix targets/s3/,wifi/radio.c wifi/mac.c fiber.c tests/fiber_host.c)
$(BUILD)/test_s3_wifi_radio: targets/s3/tests/test_wifi_radio.c $(S3_RADIO) $(S3_PHY) targets/s3/tests/test_phy.c \
                             targets/s3/fiber.h targets/s3/clock.h $(wildcard targets/s3/radio/phy/*.h) \
                             $(S3_WIFI_HEADERS) $(HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(S3_RADIO) $(S3_PHY) -lpthread

# The same with the transmit driver under it. No image is built this way.
$(BUILD)/test_s3_wifi_radio_tx: targets/s3/tests/test_wifi_radio.c $(S3_RADIO) $(S3_PHY) targets/s3/wifi/mac_tx.c \
                                targets/s3/tests/test_phy.c targets/s3/radio/wifi_power.h targets/s3/fiber.h \
                                targets/s3/clock.h $(wildcard targets/s3/radio/phy/*.h) \
                                $(S3_WIFI_HEADERS) $(HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_WIFI_TX) -DS3_WIFI_TX=1 -DPHY_TRANSMIT=1 -o $@ $< $(S3_RADIO) $(S3_PHY) \
	    targets/s3/wifi/mac_tx.c -lpthread

# And as the product would be, with its own limits and runs.
S3_WIFI_PRODUCT := $(S3_WIFI_TX) -DS3_WIFI_TX=1 -DPHY_TRANSMIT=1 -DWIFI_TX_PRODUCT=1
$(BUILD)/test_s3_wifi_radio_on: targets/s3/tests/test_wifi_radio.c $(S3_RADIO) $(S3_PHY) targets/s3/wifi/mac_tx.c \
                                targets/s3/tests/test_phy.c targets/s3/radio/wifi_power.h targets/s3/radio/silence.h \
                                targets/s3/fiber.h targets/s3/clock.h $(wildcard targets/s3/radio/phy/*.h) \
                                $(S3_WIFI_HEADERS) $(HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_WIFI_PRODUCT) -o $@ $< $(S3_RADIO) $(S3_PHY) targets/s3/wifi/mac_tx.c -lpthread

# Wi-Fi as the runtime sees it: the owner, the memory and every stop, with the
# real manager and driver on the same models. Once as a lab build that shows
# the rows for Wi-Fi, and once as the product, where the radio stays off.
# And as a product that may send, still without the measured data.
$(BUILD)/test_s3_wifi_system: S3_WIFI_ROWS := -DS3_WIFI_SHOWN
$(BUILD)/test_s3_wifi_system_on: S3_WIFI_ROWS := -DS3_WIFI_SHOWN -DS3_GUARD $(S3_WIFI_PRODUCT)
$(BUILD)/test_s3_wifi_system $(BUILD)/test_s3_wifi_hidden $(BUILD)/test_s3_wifi_system_on: \
                              targets/s3/tests/test_wifi_system.c targets/s3/tests/test_wifi_radio.c \
                              targets/s3/tests/test_phy.c $(S3_RADIO) $(S3_PHY) $(S3_WIFI) $(S3_WIFI_SAE) \
                              $(addprefix targets/s3/,wifi/system.c wifi/manager.c radio/owner.c radio/owner.h \
                              scheduler.c fiber.h clock.h vault.h store.h svc/net.h svc/svc.h) \
                              $(wildcard targets/s3/radio/phy/*.h) $(S3_WIFI_HEADERS) $(HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(S3_WIFI_ROWS) -DWIFI_SCAN_MAX=4 -o $@ $< \
	    $(sort $(S3_RADIO) $(S3_PHY) $(S3_WIFI) $(S3_WIFI_SAE)) $(addprefix targets/s3/,wifi/system.c wifi/manager.c radio/owner.c scheduler.c) -lpthread

$(BUILD)/test_s3_wifi_station: targets/s3/tests/test_wifi_station.c $(S3_WIFI) $(S3_WIFI_SAE) $(S3_WIFI_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/wifi_bridge: targets/s3/tests/wifi_bridge.c $(S3_WIFI) $(S3_WIFI_SAE) $(S3_WIFI_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The Wi-Fi manager over the real station, network, service room, HTTP
# client and store, with the scan table size of a board build.
S3_WIFI_MANAGER := targets/s3/wifi/manager.c $(filter-out targets/s3/wifi/mac%,$(S3_WIFI)) \
                   $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c trust.c tasks.c net.c stack.c \
                     jobs.c toolkit.c) \
                   $(S3_IP) targets/s3/tls/client.c targets/s3/fiber.c targets/s3/tests/fiber_host.c \
                   targets/s3/scheduler.c targets/s3/store.c components/radio/src/machine.c
$(BUILD)/wifi_manager_bridge: targets/s3/tests/wifi_manager_bridge.c $(S3_WIFI_MANAGER) targets/s3/svc/system.c \
                              $(S3_TLS) $(S3_TLS_HEADERS) $(S3_WIFI_HEADERS) $(S3_IP_HEADERS) targets/s3/store.h \
                              $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                              targets/s3/fiber.h targets/s3/scheduler.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_WIFI -DS3_BOOT_APPS -DWIFI_SCAN_MAX=4 -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Dmalloc=svc_test_malloc -Dfree=svc_test_free -Wno-missing-prototypes -c -o $(@D)/wifi_manager_system.o targets/s3/svc/system.c
	$(CC) $(CFLAGS) $(SAN) -DS3_WIFI -DS3_BOOT_APPS -DWIFI_SCAN_MAX=4 -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Icomponents/system/src/direct -o $@ $< $(sort $(S3_WIFI_MANAGER) $(S3_TLS)) $(@D)/wifi_manager_system.o -lpthread

# The whole path as the product would run it: the same bridge over the system's
# part, both drivers and the PHY code, on a model of the chip.
S3_WIFI_PATH := $(S3_WIFI_PRODUCT) -DS3_GUARD -DS3_WIFI_SHOWN -DWIFI_PATH -DS3_WIFI -DS3_BOOT_APPS -DWIFI_SCAN_MAX=4 \
                -Itargets/s3/tls -Itargets/s3/svc/compat -Icomponents/system/src/direct
S3_WIFI_CHIP := $(addprefix targets/s3/tests/,wifi_path_chip.c wifi_path_phy.c)
$(BUILD)/wifi_path_bridge: targets/s3/tests/wifi_manager_bridge.c $(BUILD)/wifi_manager_bridge $(S3_WIFI_CHIP) \
                           targets/s3/tests/wifi_path.h targets/s3/tests/test_phy.c targets/s3/tests/wifi_tx_model.h \
                           $(S3_PHY) $(wildcard targets/s3/radio/*.h targets/s3/radio/phy/*.h) \
                           $(addprefix targets/s3/,wifi/system.c wifi/radio.c radio/owner.c)
	@mkdir -p $(@D)
	$(CC) $(S3_WIFI_PATH) -Wno-unused-function -Wno-unused-variable -o $@ $< $(S3_WIFI_CHIP) \
	    $(sort $(S3_WIFI_MANAGER) $(S3_WIFI) $(S3_TLS) $(S3_PHY)) \
	    $(addprefix targets/s3/,wifi/system.c wifi/radio.c radio/owner.c) $(@D)/wifi_manager_system.o -lpthread

# The station against an access point and authenticator written in Python.
# Then the same through the transmit driver, a check that a build without
# the switch holds no transmit code, and the manager against several access
# points and the servers behind them.
test-s3-wifi: $(BUILD)/wifi_bridge $(BUILD)/wifi_tx_bridge $(BUILD)/wifi_manager_bridge $(BUILD)/wifi_path_bridge
	$(PYTHON) -BS targets/s3/tests/test_wifi.py $(BUILD)/wifi_bridge
	$(PYTHON) -BS targets/s3/tests/test_wifi_wpa3.py $(BUILD)/wifi_bridge
	$(PYTHON) -BS targets/s3/tests/test_wifi_tx.py $(BUILD)/wifi_tx_bridge
	$(PYTHON) -BS targets/s3/tests/wifi_quiet.py
	$(PYTHON) -BS targets/s3/tests/test_wifi_manager.py $(BUILD)/wifi_manager_bridge
	$(PYTHON) -BS targets/s3/tests/test_wifi_apps.py $(BUILD)/wifi_manager_bridge
	$(PYTHON) -BS targets/s3/tests/test_wifi_path.py $(BUILD)/wifi_path_bridge

# Breaks the manager in a copy and expects its tests to fail.
test-s3-wifi-mutants:
	$(PYTHON) -B targets/s3/tests/wifi_manager_mutants.py
	$(PYTHON) -B targets/s3/tests/wifi_path_mutants.py
	$(PYTHON) -B targets/s3/tests/wifi_wpa3_mutants.py

# What a closed radio driver needs of an operating system (targets/s3/vendor).
# No library is linked here: tests/vendor_host.c models the CPU below, and the
# tests use the driver's own table above.
S3_VENDOR := $(addprefix targets/s3/vendor/,kernel.c heap.c) targets/s3/tests/vendor_host.c
S3_VENDOR_HEADERS := $(wildcard targets/s3/vendor/*.h) targets/s3/tests/vendor_host.h tests/test.h

$(BUILD)/test_s3_vendor_kernel: targets/s3/tests/test_vendor_kernel.c $(S3_VENDOR) $(S3_VENDOR_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^) -lpthread

$(BUILD)/test_s3_vendor_osi: targets/s3/tests/test_vendor_osi.c targets/s3/vendor/osi.c $(S3_VENDOR) $(S3_VENDOR_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^) -lpthread

# This one includes vendor/radio.c and across.c, to give them registers.
$(BUILD)/test_s3_vendor_radio: targets/s3/tests/test_vendor_radio.c targets/s3/vendor/radio.c targets/s3/vendor/across.c \
                               $(S3_VENDOR) $(S3_VENDOR_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter-out %/radio.c %/across.c,$(filter %.c,$^)) -lpthread

# Two real threads, one for each CPU, with the flash and the analog bus between.
$(BUILD)/test_s3_vendor_across: targets/s3/tests/test_vendor_across.c targets/s3/vendor/across.c \
                                targets/s3/flash.c targets/s3/flash.h targets/s3/ram_data.h $(BUILD)/ram/ram_plan.h $(S3_VENDOR_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_FLASH_STORE -I$(BUILD)/ram -o $@ $< -lpthread

# The battery and the random source beside it.
$(BUILD)/test_s3_vendor_adc: targets/s3/tests/test_vendor_adc.c targets/s3/tests/adc_model.h targets/s3/vendor/across.c \
                             targets/s3/battery.c targets/s3/battery.h targets/s3/vault_random.c targets/s3/vault.h \
                             targets/s3/clock.h targets/s3/boot/loader/sha256.h targets/s3/boot/loader/sha256.c \
                             targets/s3/radio/phy/analog.c targets/s3/radio/phy/analog.h targets/s3/radio/phy/phy.h \
                             components/board/src/lipo.h components/board/include/board/pins.h $(S3_VENDOR_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/board/src -o $@ $< targets/s3/boot/loader/sha256.c targets/s3/radio/phy/analog.c -lpthread

# The same for the Bluetooth controller: its table, the rings between the CPUs
# and our host's way into them, against a controller written from the HCI
# specification (tests/hci_model.c). test-s3-ble puts the whole host on it.
S3_VENDOR_HCI := targets/s3/vendor/hci.c targets/s3/vendor/ring.c targets/s3/tests/hci_model.c \
                 targets/s3/vendor/hci.h targets/s3/vendor/ring.h targets/s3/ble/controller.h targets/s3/tests/hci_model.h
$(BUILD)/test_s3_vendor_ble_osi: targets/s3/tests/test_vendor_ble_osi.c targets/s3/vendor/ble_osi.c $(S3_VENDOR) $(S3_VENDOR_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^) -lpthread

$(BUILD)/test_s3_vendor_bluetooth: targets/s3/tests/test_vendor_bluetooth.c targets/s3/vendor/bluetooth.c targets/s3/vendor/ring.c $(S3_VENDOR) $(S3_VENDOR_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter-out %/bluetooth.c,$(filter %.c,$^)) -lpthread

$(BUILD)/test_s3_vendor_ring: targets/s3/tests/test_vendor_ring.c targets/s3/vendor/ring.c targets/s3/vendor/ring.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^) -lpthread

$(BUILD)/test_s3_vendor_hci: targets/s3/tests/test_vendor_hci.c $(S3_VENDOR_HCI) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_vendor_watch: targets/s3/tests/test_vendor_watch.c targets/s3/vendor/watch.c $(S3_VENDOR_HCI) $(S3_VENDOR_HEADERS) targets/s3/tests/vendor_ble_chip.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# This one includes vendor/data.c, to give it the ROM's memory.
$(BUILD)/test_s3_vendor_data: targets/s3/tests/test_vendor_data.c targets/s3/vendor/data.c targets/s3/vendor/data.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $<

$(BUILD)/test_s3_vendor_log: targets/s3/tests/test_vendor_log.c targets/s3/vendor/log.c targets/s3/vendor/log.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# Breaks one rule at a time in a copy and expects the tests to fail.
.PHONY: test-s3-vendor-mutants test-s3-vendor-ble-mutants
test-s3-vendor-mutants:
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/vendor_mutants.py

test-s3-vendor-ble-mutants:
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/vendor_ble_mutants.py

# The task switch on CPU1 as the compiler made it, in a model of the CPU, with
# interrupts after every few instructions. Needs the Xtensa toolchain. The
# mutants leave out one line of port_s3.S at a time.
.PHONY: test-s3-vendor-port test-s3-vendor-port-mutants test-s3-send-code
test-s3-vendor-port:
	$(PYTHON) -B targets/s3/tests/vendor_port.py
test-s3-vendor-port-mutants:
	$(PYTHON) -B targets/s3/tests/vendor_port.py --mutants

# The copy and the turn of send_s3.S as assembled, and their cycles.
test-s3-send-code:
	$(PYTHON) -B targets/s3/tests/send_s3.py

# The closed Wi-Fi driver compiled and linked apart from the system. The first
# run fetches Espressif's libraries by the hashes in vendor/libs.json.
.PHONY: s3-vendor
s3-vendor:
	PYTHON="$(PYTHON)" sh targets/s3/vendor/build.sh

# The closed Bluetooth controller likewise.
.PHONY: s3-vendor-ble
s3-vendor-ble:
	PYTHON="$(PYTHON)" sh targets/s3/vendor/build_ble.sh

# Espressif's wpa_supplicant with our cryptography (targets/s3/vendor/wpa),
# between a model of the closed library and access points written in Python.
# Its sources are fetched by the hashes in vendor/libs.json and kept in
# .cache/vendor, which `make clean` leaves alone.
S3_ESPRESSIF := build/vendor/espressif
S3_WPA_SOURCES := $(S3_ESPRESSIF)/wpa.fetched
$(S3_WPA_SOURCES): targets/s3/vendor/fetch.py targets/s3/vendor/libs.json
	$(PYTHON) -B targets/s3/vendor/fetch.py --open $(if $(S3_VENDOR_FROM),--from "$(S3_VENDOR_FROM)") $(S3_ESPRESSIF)
	@touch $@

S3_WPA := targets/s3/vendor/wpa
S3_WPA_THEIRS := $(shell cat $(S3_WPA)/sources.txt)
S3_WPA_OBJECTS := $(S3_WPA_THEIRS:%.c=$(BUILD)/vendor_wpa/%.o) $(BUILD)/vendor_wpa/loop.o
S3_WPA_FOLDERS := $(S3_ESPRESSIF)/include $(S3_ESPRESSIF)/wpa $(addprefix $(S3_ESPRESSIF)/wpa/,port/include \
                  include src src/utils esp_supplicant/include esp_supplicant/src)
S3_WPA_FLAGS := -std=gnu17 -D_DEFAULT_SOURCE -O2 -g $(SAN) -include supplicant_opt.h -I$(S3_WPA)/port \
                -Itargets/s3/vendor/idf
S3_WPA_HEADERS := $(wildcard $(S3_WPA)/*.h $(S3_WPA)/port/*.h $(S3_WPA)/port/*/*.h $(S3_WPA)/port/*/*/*.h) \
                  $(wildcard targets/s3/vendor/*.h targets/s3/vendor/idf/*.h) $(S3_WIFI_HEADERS)
S3_WPA_OURS := $(addprefix $(S3_WPA)/,ec.c crypto.c port.c) targets/s3/tests/vendor_wpa_host.c \
               $(addprefix targets/s3/crypto/,bn.c bn_soft.c ec.c) $(addprefix targets/s3/wifi/,crypto.c wpa3.c frame.c) \
               targets/s3/boot/loader/sha256.c

# Theirs as they come, without our warnings. loop.c includes one of them, and
# pmksa_cache.c adds 1 to the largest int.
$(S3_WPA_OBJECTS): $(BUILD)/vendor_wpa/%.o: $(S3_WPA_SOURCES) $(S3_WPA_HEADERS) $(S3_WPA)/loop.c
	@mkdir -p $(@D)
	$(CC) $(S3_WPA_FLAGS) -w -fwrapv $(addprefix -I,$(S3_WPA_FOLDERS)) -c -o $@ \
	    $(if $(filter loop,$*),$(S3_WPA)/loop.c,$(S3_ESPRESSIF)/wpa/$*.c)

$(BUILD)/vendor_wpa_bridge: $(addprefix targets/s3/tests/,vendor_wpa_bridge.c vendor_wpa_library.c vendor_wpa_numbers.c) \
                            $(S3_WPA)/join.c $(S3_WPA)/hooks.c $(S3_WPA_OURS) $(S3_WPA_OBJECTS) $(S3_WPA_HEADERS) $(wildcard targets/s3/tests/vendor_wpa_*.h)
	$(CC) $(S3_WPA_FLAGS) $(WARN) $(addprefix -isystem ,$(S3_WPA_FOLDERS)) -o $@ $(filter %.c %.o,$^)

# The closed driver under the system, both CPUs in turns: wifi/system.c, the
# manager, the network stack and air.c on one, the kernel, station.c, network.c,
# the supplicant and the model of the library in tasks on the other. The static
# data of the second half lie in a section of their own, which every start
# renews.
S3_AIR_REGION := -include targets/s3/tests/vendor_region.h
S3_AIR_FLAGS := $(CFLAGS) $(SAN) -DS3_VENDOR_JOIN -DS3_CLOCK_SWITCH -include targets/s3/tests/vendor_path_reg.h
S3_AIR_THEIRS := $(S3_WPA_THEIRS:%.c=$(BUILD)/vendor_air/%.o) $(BUILD)/vendor_air/loop.o
S3_AIR_WPA := $(addprefix $(BUILD)/vendor_air/ours/,join.o hooks.o ec.o crypto.o port.o vendor_network_library.o)
S3_AIR_CPU1 := $(addprefix $(BUILD)/vendor_air/cpu1/,station.o osi.o network.o)
$(BUILD)/vendor_air/cpu1/network.o: S3_AIR_REGION := -include targets/s3/tests/vendor_rest.h
$(S3_AIR_THEIRS): $(BUILD)/vendor_air/%.o: $(S3_WPA_SOURCES) $(S3_WPA_HEADERS) $(S3_WPA)/loop.c targets/s3/tests/vendor_region.h
	@mkdir -p $(@D)
	$(CC) $(S3_WPA_FLAGS) $(S3_AIR_REGION) -w -fwrapv $(addprefix -I,$(S3_WPA_FOLDERS)) -c -o $@ \
	    $(if $(filter loop,$*),$(S3_WPA)/loop.c,$(S3_ESPRESSIF)/wpa/$*.c)
$(S3_AIR_WPA): $(BUILD)/vendor_air/ours/%.o: $(wildcard $(S3_WPA)/*.c targets/s3/tests/vendor_*.c targets/s3/tests/vendor_*.h) \
                                            $(S3_WPA_SOURCES) $(S3_WPA_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(S3_WPA_FLAGS) $(WARN) $(S3_AIR_REGION) $(addprefix -isystem ,$(S3_WPA_FOLDERS)) -c -o $@ \
	    $(firstword $(wildcard $(S3_WPA)/$*.c targets/s3/tests/$*.c))
$(S3_AIR_CPU1): $(BUILD)/vendor_air/cpu1/%.o: targets/s3/vendor/%.c $(wildcard targets/s3/vendor/*.h $(S3_WPA)/*.h) targets/s3/tests/vendor_region.h \
                                              targets/s3/tests/vendor_rest.h
	@mkdir -p $(@D)
	$(CC) $(S3_AIR_FLAGS) $(S3_AIR_REGION) -c -o $@ $<
S3_AIR_BRIDGE := $(addprefix targets/s3/tests/,wifi_manager_bridge.c vendor_path.c vendor_host.c vendor_tls.c tls_chain.c) \
                 $(addprefix targets/s3/vendor/,air.c ring.c kernel.c cut.c log.c tell.c) \
                 $(addprefix targets/s3/,wifi/system.c radio/owner.c) \
                 $(filter-out $(addprefix targets/s3/wifi/,station.c eapol.c sae.c ccmp.c aes.c),$(S3_WIFI_MANAGER)) \
                 $(addprefix targets/s3/wifi/,crypto.c wpa3.c frame.c) $(S3_TLS)
$(BUILD)/vendor_network_bridge: $(S3_AIR_BRIDGE) $(S3_AIR_THEIRS) $(S3_AIR_WPA) $(S3_AIR_CPU1) targets/s3/svc/system.c \
                                $(wildcard targets/s3/vendor/*.h targets/s3/tests/vendor_*.h) targets/s3/tests/wifi_path.h \
                                targets/s3/tests/tls_chain.h $(S3_TLS_HEADERS) $(S3_WIFI_HEADERS) $(S3_IP_HEADERS) $(HEADERS)
	$(CC) $(S3_AIR_FLAGS) -DWIFI_PATH -DS3_WIFI -DS3_WIFI_SHOWN -DS3_BOOT_APPS -DSVC_TEST_TRUST -Itargets/s3/tls \
	    -Itargets/s3/svc/compat -Icomponents/system/src/direct -Dmalloc=svc_test_malloc -Dfree=svc_test_free \
	    -Wno-missing-prototypes -c -o $(@D)/vendor_air/system.o targets/s3/svc/system.c
	$(CC) $(S3_AIR_FLAGS) $(OPENSSL_FLAGS) -DWIFI_PATH -DS3_WIFI -DS3_WIFI_SHOWN -DS3_BOOT_APPS -DSVC_TEST_TRUST -Itargets/s3/tls \
	    -Itargets/s3/svc/compat -Icomponents/system/src/direct -o $@ $(sort $(S3_AIR_BRIDGE)) $(S3_AIR_THEIRS) $(S3_AIR_WPA) \
	    $(S3_AIR_CPU1) $(@D)/vendor_air/system.o -lssl -lcrypto -lpthread

# Published vectors, and the supplicant's own tests of SAE.
S3_WPA_TESTS := $(addprefix $(BUILD)/vendor_wpa/test_apps/main/,test_sae.o test_sae_h2e.o)
$(S3_WPA_TESTS): S3_WPA_FLAGS += -Itargets/s3/tests/vendor_wpa_theirs
$(S3_WPA_TESTS): $(BUILD)/vendor_wpa/%.o: $(S3_WPA_SOURCES) $(S3_WPA_HEADERS) $(wildcard targets/s3/tests/vendor_wpa_theirs/*.h)
	@mkdir -p $(@D)
	$(CC) $(S3_WPA_FLAGS) -w -fwrapv $(addprefix -I,$(S3_WPA_FOLDERS)) -c -o $@ $(S3_ESPRESSIF)/wpa/$*.c

$(BUILD)/vendor_wpa/sswu.o: targets/s3/tests/vendor_wpa_theirs/sswu.c $(S3_WPA_SOURCES) $(S3_WPA_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(S3_WPA_FLAGS) -w $(addprefix -I,$(S3_WPA_FOLDERS)) -c -o $@ $<

$(BUILD)/test_s3_vendor_wpa_crypto: targets/s3/tests/test_vendor_wpa_crypto.c $(S3_WPA_OURS) $(S3_WPA_TESTS) $(BUILD)/vendor_wpa/sswu.o \
                                    $(addprefix $(BUILD)/vendor_wpa/src/,common/dragonfly.o crypto/ccmp.o crypto/sha256-prf.o \
                                    crypto/sha256-kdf.o utils/common.o utils/wpabuf.o common/ieee802_11_common.o common/wpa_common.o) \
                                    $(S3_WPA_HEADERS) targets/s3/tests/vendor_wpa_host.h tests/test.h
	$(CC) $(S3_WPA_FLAGS) $(WARN) -Itests $(addprefix -isystem ,$(S3_WPA_FOLDERS)) -o $@ $(filter %.c %.o,$^)

test-s3-vendor-wpa: $(BUILD)/vendor_wpa_bridge
	$(PYTHON) -BS targets/s3/tests/test_vendor_wpa.py $(BUILD)/vendor_wpa_bridge

test-s3-vendor-network: $(BUILD)/vendor_network_bridge
	$(PYTHON) -BS targets/s3/tests/test_vendor_network.py $(BUILD)/vendor_network_bridge

.PHONY: test-s3-vendor-wpa-mutants
test-s3-vendor-wpa-mutants: $(S3_WPA_SOURCES)
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/vendor_wpa_mutants.py

.PHONY: test-s3-vendor-network-mutants
test-s3-vendor-network-mutants: $(S3_WPA_SOURCES)
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/vendor_network_mutants.py

# The shell with the driver's switch on, and its texts with those of vendor/text.
$(BUILD)/vendor_texts/text.h: targets/s3/vendor/texts.py $(wildcard targets/s3/vendor/text/*.json components/shell/text/*.json) tools/text/make.py
	$(PYTHON) -B targets/s3/vendor/texts.py $(@D)/merged
	$(PYTHON) -B tools/text/make.py $(@D)/merged $(@D)
	@touch $@
$(BUILD)/test_s3_vendor_texts: targets/s3/tests/test_vendor_texts.c $(BUILD)/vendor_texts/text.h $(OBJECTS) $(HEADERS) \
                               $(wildcard components/shell/src/*.c)
	$(CC) $(CFLAGS) $(SAN) -DS3_VENDOR_ON=1 -I$(BUILD)/vendor_texts -Itests -Icomponents/shell/src -o $@ $< $(BUILD)/vendor_texts/text.c \
	    $(filter-out %/editors.c,$(wildcard components/shell/src/*.c)) $(filter-out $(BUILD)/components/shell/% $(SHELL_TEXT)/%,$(OBJECTS)) $(LDLIBS)

# Native Bluetooth LE host: host-only. Its P-256 runs on the shared
# curve code, as in firmware. OpenSSL is only the oracle that
# test_s3_ble_p256 compares the adapter with; firmware never links
# ble_p256_openssl.c.
S3_BLE_HEADERS := $(wildcard targets/s3/ble/*.h) targets/s3/wifi/crypto.h $(S3_CRYPTO_HEADERS)
S3_BLE_P256 := targets/s3/ble/p256.c $(addprefix targets/s3/crypto/,ec.c bn.c bn_soft.c)
S3_BLE_CRYPTO := targets/s3/ble/crypto.c targets/s3/wifi/crypto.c $(S3_BLE_P256)
$(BUILD)/test_s3_ble_crypto: targets/s3/tests/test_ble_crypto.c $(S3_BLE_CRYPTO) $(S3_BLE_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_ble_p256: targets/s3/tests/test_ble_p256.c targets/s3/tests/ble_p256_openssl.c $(S3_BLE_P256) $(S3_BLE_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -o $@ $(filter-out %/ble_p256_openssl.c,$(filter %.c,$^)) -lcrypto

# Without what only the board has: the store, the interrupt and the radio's start.
S3_BLE_BOARD := $(addprefix targets/s3/ble/,native.c interrupt.c board.c txdata.c txpath.c system.c words.c)
S3_BLE := $(filter-out $(S3_BLE_BOARD),$(wildcard targets/s3/ble/*.c)) targets/s3/wifi/crypto.c \
          $(addprefix targets/s3/crypto/,ec.c bn.c bn_soft.c)
$(BUILD)/test_s3_ble_host: targets/s3/tests/test_ble_host.c $(S3_BLE) $(S3_BLE_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# Only these host tests turn transmitting on: they send to a model of the
# radio core, ble_core.c. Every other build refuses to advertise.
S3_BLE_AIR := targets/s3/tests/ble_core.c targets/s3/tests/ble_core.h $(S3_BLE) $(S3_BLE_HEADERS)
$(BUILD)/test_s3_ble_ll: targets/s3/tests/test_ble_ll.c $(S3_BLE_AIR) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DBLE_TRANSMIT=1 -o $@ $(filter %.c,$^)

# The same with the longest receive buffers.
$(BUILD)/test_s3_ble_ll_251: targets/s3/tests/test_ble_ll.c $(S3_BLE_AIR) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DBLE_TRANSMIT=1 -DBLE_RADIO_OCTETS=251 -o $@ $(filter %.c,$^)

# And as in every other build: nothing may be sent.
$(BUILD)/test_s3_ble_ll_silent: targets/s3/tests/test_ble_ll.c $(S3_BLE_AIR) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/ble_bridge: targets/s3/tests/ble_bridge.c $(S3_BLE_AIR)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DBLE_TRANSMIT=1 -o $@ $(filter %.c,$^)

$(BUILD)/ble_bridge_251: targets/s3/tests/ble_bridge.c $(S3_BLE_AIR)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DBLE_TRANSMIT=1 -DBLE_RADIO_OCTETS=251 -o $@ $(filter %.c,$^)

# The register driver in ble/peripheral.c, against a model of the core's
# registers. The switch is on in these host tests only.
S3_BLE_TX := $(CFLAGS) $(SAN) -DBLE_TRANSMIT=1 -DS3_BLE_TX=1
S3_BLE_REGISTERS := targets/s3/tests/ble_registers.c targets/s3/tests/ble_registers.h $(S3_BLE_AIR)
$(BUILD)/ble_bridge_tx: targets/s3/tests/ble_bridge.c $(S3_BLE_REGISTERS)
	@mkdir -p $(@D)
	$(CC) $(S3_BLE_TX) -o $@ $(filter %.c,$^)

$(BUILD)/ble_bridge_tx_251: targets/s3/tests/ble_bridge.c $(S3_BLE_REGISTERS)
	@mkdir -p $(@D)
	$(CC) $(S3_BLE_TX) -DBLE_RADIO_OCTETS=251 -o $@ $(filter %.c,$^)

$(BUILD)/test_s3_ble_peripheral: targets/s3/tests/test_ble_peripheral.c targets/s3/tests/ble_registers.c targets/s3/tests/ble_core.c \
                               $(addprefix targets/s3/ble/,peripheral.c ll.c channel.c ccm.c crypto.c) targets/s3/wifi/crypto.c \
                               targets/s3/tests/ble_registers.h targets/s3/tests/ble_core.h $(S3_BLE_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_BLE_TX) -o $@ $(filter %.c,$^)

# The host on the adapter for a closed controller.
$(BUILD)/ble_bridge_vendor: targets/s3/tests/ble_bridge.c $(S3_BLE_AIR) $(S3_VENDOR_HCI)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DVENDOR_HCI -o $@ $(filter %.c,$^)

# The passive receiver against a model of the real core's registers.
$(BUILD)/test_s3_ble_core: targets/s3/tests/test_ble_core.c targets/s3/ble/core.c targets/s3/ble/scan.c targets/s3/ble/core.h targets/s3/ble/scan.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# What holds and releases the transmitter, with the PHY's real set-up.
S3_BLE_PATH := $(addprefix targets/s3/,ble/txdata.c ble/txpath.c ble/txdata.h ble/txpath.h radio/phy/txpower.c \
                 radio/phy/txpower.h radio/phy/analog.c radio/phy/analog.h radio/phy/phy.h)
$(BUILD)/test_s3_ble_txpath: targets/s3/tests/test_ble_txpath.c $(S3_BLE_PATH) targets/s3/ble/silence.h $(S3_BLE_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_BLE_TX) -DPHY_TRANSMIT=1 -DPHY_TX_PA=9 -o $@ $(filter %.c,$^)

# The start of the radio and its data block, on a PHY and a driver that only
# keep a record.
$(BUILD)/test_s3_ble_board: targets/s3/tests/test_ble_board.c $(filter-out %txpath.c,$(S3_BLE_PATH)) targets/s3/ble/board.c targets/s3/fiber.c \
                            targets/s3/tests/fiber_host.c targets/s3/ble/board.h targets/s3/ble/interrupt.h \
                            targets/s3/radio/phy/phy.h targets/s3/fiber.h $(S3_BLE_HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_BLE_TX) -DPHY_TRANSMIT=1 -DPHY_TX_PA=9 -o $@ $(filter %.c,$^) -lpthread

# Bluetooth's task (ble/system.c) with the real host and link layer. The board,
# Wi-Fi and the store are stand-ins.
$(BUILD)/test_s3_ble_system: targets/s3/tests/test_ble_system.c targets/s3/ble/system.c $(S3_BLE) \
                             $(addprefix targets/s3/,radio/owner.c radio/owner.h scheduler.c scheduler.h store.h wifi/system.h) \
                             $(S3_BLE_HEADERS) components/shell/include/shell/link.h sdk/include/sumios/devices.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(S3_BLE_TX) -DPHY_TRANSMIT=1 -DS3_BLE -DWIFI_SCAN_MAX=4 -o $@ $(filter %.c,$^)

# The same task on the closed controller, down to the rings.
S3_VENDOR_BLE := $(addprefix targets/s3/vendor/,ble_radio.c watch.c log.c tell.c) $(S3_VENDOR_HCI) \
                 $(addprefix targets/s3/ble/,system.c host.c l2cap.c att.c gatt.c smp.c) $(S3_BLE_CRYPTO)
$(BUILD)/test_s3_vendor_ble: targets/s3/tests/test_vendor_ble.c $(S3_VENDOR_BLE) targets/s3/tests/vendor_ble_chip.h \
                             $(addprefix targets/s3/,radio/owner.c radio/owner.h scheduler.c scheduler.h store.h wifi/system.h) \
                             $(S3_BLE_HEADERS) $(S3_VENDOR_HEADERS) components/shell/include/shell/link.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_VENDOR_ON=1 -DS3_VENDOR_BLE=1 -DWIFI_SCAN_MAX=4 -include targets/s3/ble/on.h -o $@ $(filter %.c,$^)

# The host against a central written in Python from the specifications,
# first over HCI, then packet by packet through the link layer, and
# the same with the register driver below it.
test-s3-ble: $(BUILD)/ble_bridge $(BUILD)/ble_bridge_251 $(BUILD)/ble_bridge_tx $(BUILD)/ble_bridge_tx_251 $(BUILD)/ble_bridge_vendor
	$(PYTHON) -BS targets/s3/tests/test_ble.py $(BUILD)/ble_bridge
	$(PYTHON) -BS targets/s3/tests/test_ble.py $(BUILD)/ble_bridge_vendor
	$(PYTHON) -BS targets/s3/tests/test_ble_air.py $(BUILD)/ble_bridge
	$(PYTHON) -BS targets/s3/tests/test_ble_air.py $(BUILD)/ble_bridge_251 Link
	$(PYTHON) -BS targets/s3/tests/test_ble_air.py $(BUILD)/ble_bridge_tx
	$(PYTHON) -BS targets/s3/tests/test_ble_air.py $(BUILD)/ble_bridge_tx_251 Link
	CC="$(CC)" $(PYTHON) -BS targets/s3/tests/ble_quiet.py
	$(PYTHON) -BS targets/s3/tests/test_ble_entry.py

# The host's files compiled for the board with the native flags, and
# their sizes. Nothing links them into an image yet.
s3-ble:
	PYTHON="$(PYTHON)" sh targets/s3/ble/build.sh

# The same images with the network denied and ESP-IDF unreadable (macOS).
test-s3-isolated:
	PYTHON="$(PYTHON)" sh targets/s3/tests/isolated_build.sh

# Breaks the host's security checks in a copy and expects the tests to fail.
test-s3-ble-mutants:
	CC="$(CC)" OPENSSL_ROOT="$(OPENSSL_ROOT)" $(PYTHON) -B targets/s3/tests/ble_mutants.py
	CC="$(CC)" $(PYTHON) -B targets/s3/tests/ble_tx_mutants.py

$(BUILD)/test_s3_vault_random: targets/s3/tests/test_vault_random.c targets/s3/tests/adc_model.h \
                               targets/s3/battery.c targets/s3/battery.h targets/s3/vault_random.c \
                               targets/s3/vault.h targets/s3/clock.h targets/s3/boot/loader/sha256.h \
                               targets/s3/boot/loader/sha256.c \
                               targets/s3/radio/phy/analog.c targets/s3/radio/phy/analog.h targets/s3/radio/phy/phy.h \
                               components/board/src/lipo.h components/board/include/board/pins.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/board/src -o $@ $< targets/s3/boot/loader/sha256.c targets/s3/radio/phy/analog.c

$(BUILD)/test_s3_battery: targets/s3/tests/test_battery.c targets/s3/tests/adc_model.h \
                          targets/s3/battery.c targets/s3/battery.h components/board/src/lipo.h \
                          targets/s3/radio/phy/analog.c targets/s3/radio/phy/analog.h targets/s3/radio/phy/phy.h \
                          components/board/include/board/pins.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/board/src -o $@ $< targets/s3/radio/phy/analog.c

$(BUILD)/test_s3_civil: targets/s3/tests/test_civil.c targets/s3/civil.c targets/s3/civil.h \
                        components/system/src/city_api.c components/shell/include/shell/date.h \
                        $(S3_PREFS) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -I$(TEXT)/targets/s3 -o $@ $< targets/s3/civil.c \
	    components/system/src/city_api.c targets/s3/preferences.c targets/s3/store.c $(OBJECTS) $(LDLIBS)

# Notifications on the board, with the real store, civil time and banner.
$(BUILD)/test_s3_notify: targets/s3/tests/test_notify.c targets/s3/notify.c targets/s3/civil.c targets/s3/banner.c \
                         components/system/src/city_api.c $(wildcard targets/s3/*.h targets/s3/card/*.h) \
                         $(S3_PREFS) $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_CARD -DS3_BOOT_APPS -I$(TEXT)/targets/s3 -o $@ $< $(addprefix targets/s3/,notify.c civil.c banner.c) \
	    components/system/src/city_api.c targets/s3/preferences.c targets/s3/store.c $(OBJECTS) $(LDLIBS)

# What an app may ask of os_http, without a network or a card.
$(BUILD)/test_s3_rules: targets/s3/tests/test_rules.c targets/s3/svc/rules.c targets/s3/svc/rules.h \
                        sdk/include/sumios/http.h sdk/include/sumios/connect.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# How a large app starts and ends: app_host.c over a model of the arena.
$(BUILD)/test_s3_large_ble: S3_WITH := -DS3_BLE
$(BUILD)/test_s3_large $(BUILD)/test_s3_large_ble: targets/s3/tests/test_large.c targets/s3/ble/words.h targets/s3/tests/arena_model.h targets/s3/app_host.c \
                        targets/s3/arena.h targets/s3/send.h targets/s3/g0.h targets/s3/consent.h targets/s3/app.h sdk/large.h sdk/package.h \
                        $(wildcard targets/s3/card/*.h targets/s3/svc/*.h targets/s3/net/*.h) $(S3_PREFS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -DS3_CARD -DS3_SERVICES -DS3_GUARD -DS3_SEND=1 -Wno-missing-prototypes \
	    -Icomponents/portal/src -Itargets/s3/svc/compat -Icomponents/system/src -I$(TEXT)/targets/s3 $(S3_WITH) -o $@ $<

# The page before an app that declares hosts, with the real account files.
$(BUILD)/test_s3_consent: targets/s3/tests/test_consent.c targets/s3/consent.c targets/s3/consent.h \
                          targets/s3/desktop.h $(S3_FILES) $(addprefix targets/s3/svc/,accounts.c access.c rules.c) targets/s3/ssh/key.c \
                          $(wildcard targets/s3/svc/*.h targets/s3/card/*.h) targets/s3/boot/loader/sha256.c \
                          targets/s3/tests/card_model.h targets/s3/tests/files_disk.h \
                          components/system/src/direct/direct.h $(S3_PREFS) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -DS3_FILE_TEST -Icomponents/portal/src -Icomponents/system/src/direct \
	    -I$(TEXT)/targets/s3 -o $@ $< $(filter targets/s3/svc/%.c targets/s3/ssh/%.c targets/s3/card/%.c targets/s3/boot/%.c \
	    targets/s3/tests/files_disk.c targets/s3/tests/card_model.c,$^) \
	    targets/s3/preferences.c targets/s3/store.c $(OBJECTS) $(LDLIBS)

# The time and the bars that Wi-Fi brings to the home screen.
$(BUILD)/test_s3_home_wifi: targets/s3/tests/test_home_wifi.c targets/s3/tests/home_stands.h targets/s3/home.c \
                            $(wildcard targets/s3/*.h targets/s3/wifi/*.h targets/s3/card/*.h) $(S3_PREFS) \
                            $(BUILD)/s3_version.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -DHOST -DS3_WIFI -DS3_WIFI_SHOWN -DS3_BOOT_APPS -DWIFI_SCAN_MAX=4 \
	    -Wno-missing-prototypes -I$(TEXT)/targets/s3 -o $@ $< targets/s3/preferences.c $(OBJECTS) $(LDLIBS)

# The Store as the home screen runs it.
$(BUILD)/test_s3_home_store: targets/s3/tests/test_home_store.c targets/s3/tests/home_stands.h targets/s3/home.c \
                             $(wildcard targets/s3/*.h targets/s3/net/*.h targets/s3/svc/*.h targets/s3/wifi/*.h targets/s3/card/*.h) \
                             $(S3_PREFS) $(BUILD)/s3_version.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -DHOST -DS3_WIFI -DS3_WIFI_SHOWN -DS3_CARD -DS3_BOOT_APPS -DWIFI_SCAN_MAX=4 \
	    -Wno-missing-prototypes -I$(TEXT)/targets/s3 -o $@ $< targets/s3/preferences.c $(OBJECTS) $(LDLIBS)

# Bluetooth's rows, pages and messages, in a build that has it.
$(BUILD)/test_s3_home_ble: targets/s3/tests/test_home_ble.c targets/s3/tests/home_stands.h targets/s3/home.c \
                           targets/s3/ble/words.c $(wildcard targets/s3/*.h targets/s3/ble/*.h targets/s3/wifi/*.h targets/s3/card/*.h) \
                           tests/screen.h $(S3_PREFS) $(BUILD)/s3_version.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -DHOST -DS3_WIFI -DS3_WIFI_SHOWN -DS3_BLE -DS3_BLE_SHOWN -DS3_BOOT_APPS \
	    -DWIFI_SCAN_MAX=4 -Wno-missing-prototypes -I$(TEXT)/targets/s3 -o $@ $< targets/s3/preferences.c $(OBJECTS) $(LDLIBS)

# Who may connect, with everyone who answers that: the app host, os_http, the
# page and the Portal's forms, over the real store and account files.
$(BUILD)/test_s3_hosts: targets/s3/tests/test_hosts.c apps/torch/light.h targets/s3/consent.c targets/s3/consent.h targets/s3/app_host.c \
                        $(addprefix targets/s3/svc/,accounts.c access.c rules.c app_http.c settings.c) targets/s3/ssh/key.c \
                        $(wildcard targets/s3/*.h targets/s3/svc/*.h targets/s3/card/*.h targets/s3/net/*.h) $(S3_FILES) \
                        targets/s3/boot/loader/sha256.c targets/s3/tests/nor.c targets/s3/tests/nor.h \
                        targets/s3/tests/card_model.h targets/s3/tests/files_disk.h targets/s3/tests/arena_model.h \
                        components/system/src/direct/direct.h sdk/large.h $(S3_PREFS) $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Wno-missing-prototypes $(SAN) -DS3_BOOT_APPS -DS3_CARD -DS3_SERVICES -DS3_FLASH_STORE -DS3_FILE_TEST \
	    -Icomponents/portal/src -Icomponents/system/src/direct -Isdk -I$(TEXT)/targets/s3 -o $@ $< \
	    $(filter-out $< %/consent.c %/preferences.c %/store.c,$(filter targets/s3/%.c,$^)) \
	    targets/s3/preferences.c targets/s3/store.c $(OBJECTS) $(LDLIBS)

# The question before an app from outside starts, and its list in Settings,
# over the app host, the owner's list and the store.
$(BUILD)/test_s3_sideload: targets/s3/tests/test_sideload.c targets/s3/sideload.c targets/s3/sideload.h targets/s3/app_host.c \
                           targets/s3/card/permit.c $(wildcard targets/s3/*.h targets/s3/card/*.h targets/s3/net/*.h targets/s3/svc/*.h) \
                           $(S3_FILES) targets/s3/tests/nor.c targets/s3/tests/nor.h targets/s3/tests/arena_model.h \
                           targets/s3/tests/files_disk.h sdk/large.h tests/screen.h $(S3_PREFS) $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Wno-missing-prototypes $(SAN) -DS3_BOOT_APPS -DS3_CARD -DS3_SERVICES -DS3_FLASH_STORE -DS3_FILE_TEST \
	    -Icomponents/portal/src -Isdk -I$(TEXT)/targets/s3 -o $@ $< \
	    $(filter-out $< %/sideload.c %/preferences.c %/store.c,$(filter targets/s3/%.c,$^)) \
	    targets/s3/preferences.c targets/s3/store.c $(OBJECTS) $(LDLIBS)

# The form for an app's account on the device, against the Portal's own calls:
# settings.c, direct.c and the room as in net_bridge.
$(BUILD)/accounts/account_fields.h: tools/apps/accounts.py components/portal/extensions.json $(wildcard apps/*/app.json)
	$(PYTHON) -BS $< $@

$(BUILD)/test_s3_accounts: targets/s3/tests/test_accounts.c targets/s3/account.c targets/s3/account.h targets/s3/app_host.c \
                           $(BUILD)/accounts/account_fields.h components/system/src/direct/direct.c \
                           $(addprefix targets/s3/svc/,accounts.c access.c rules.c settings.c room.c glue.c) $(S3_PEM) $(S3_TLS_HEADERS) \
                           $(addprefix targets/s3/ssh/,key.c keyfile.c ed25519.c) \
                           targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/net/portal.h \
                           $(wildcard targets/s3/*.h targets/s3/svc/*.h targets/s3/card/*.h) $(S3_FILES) \
                           targets/s3/boot/loader/sha256.c targets/s3/tests/nor.c targets/s3/tests/nor.h \
                           targets/s3/tests/arena_model.h sdk/large.h $(S3_PREFS) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -Dcalloc=svc_direct_calloc -Dmalloc=svc_direct_malloc -Dfree=svc_direct_free \
	    -c components/system/src/direct/direct.c -o $@_direct.o
	$(CC) $(CFLAGS) -Wno-missing-prototypes $(SAN) -DS3_BOOT_APPS -DS3_CARD -DS3_SERVICES -DS3_FLASH_STORE -DS3_FILE_TEST \
	    -Icomponents/portal/src -Icomponents/system/src/direct -Isdk -Itargets/s3/tls -I$(<D) -I$(BUILD)/accounts -I$(TEXT)/targets/s3 -o $@ $< \
	    $(filter-out $< %/account.c %/preferences.c %/store.c,$(filter targets/s3/%.c $(BUILD)/s3_roots.c,$^)) $@_direct.o \
	    targets/s3/preferences.c targets/s3/store.c $(OBJECTS) $(LDLIBS)

# A file that one app hands to another, over the card code.
$(BUILD)/test_s3_openwith: targets/s3/tests/test_openwith.c targets/s3/openwith.c targets/s3/openwith.h $(S3_FILES) \
                           $(wildcard targets/s3/*.h targets/s3/card/*.h) targets/s3/tests/files_disk.h $(S3_PREFS) \
                           $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -Wno-missing-prototypes -DS3_BOOT_APPS -DS3_CARD -DS3_FILE_TEST -Icomponents/portal/src \
	    -I$(TEXT)/targets/s3 -o $@ $< $(filter targets/s3/%.c,$(S3_FILES)) $(OBJECTS) $(LDLIBS)

$(BUILD)/test_s3_motion: targets/s3/tests/test_motion.c components/board/src/bmi270.c \
                         components/board/src/bmi270_config.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/board/src -Icomponents/system/src -o $@ $(filter %.c,$^)

# Run the ADV driver and the shared keymap over a simulated GPIO bus.
$(BUILD)/test_s3_keys: targets/s3/tests/test_keys.c components/system/src/keymap.c \
                       targets/s3/keys.c targets/s3/keys.h targets/s3/layout.c targets/s3/layout.h targets/s3/clock.h components/board/src/key.h \
                       targets/s3/bus.c targets/s3/bus.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(wordlist 1,2,$^)

# The word that shows over any picture for a moment.
$(BUILD)/test_s3_badge: targets/s3/tests/test_badge.c targets/s3/badge.c targets/s3/badge.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^) $(OBJECTS) $(LDLIBS)

# The sheet that shows over any picture for a few seconds.
$(BUILD)/test_s3_banner: targets/s3/tests/test_banner.c targets/s3/banner.c targets/s3/banner.h targets/s3/badge.c targets/s3/badge.h \
                         targets/s3/desktop.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -o $@ $(filter %.c,$^) $(OBJECTS) $(LDLIBS)

# The screenshot: its turns, the file and every reason for none.
$(BUILD)/test_s3_shot: targets/s3/tests/test_shot.c targets/s3/shot.c targets/s3/shot.h targets/s3/banner.c targets/s3/banner.h \
                       targets/s3/desktop.h targets/s3/show.h targets/s3/display.h components/shot/src/png.c \
                       components/shot/include/shot/png.h $(S3_FILES) $(wildcard targets/s3/card/*.h) \
                       targets/s3/tests/card_model.h targets/s3/tests/files_disk.h $(S3_PREFS) $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -DS3_CARD -DS3_FILE_TEST -DS3_LARGE_DISK -Icomponents/portal/src -I$(TEXT)/targets/s3 \
	    -o $@ $(filter-out %/text.c %/path.c,$(filter %.c,$^)) $(OBJECTS) $(LDLIBS)

# Draw the standalone carousel and the system launcher with the same host renderer.
$(BUILD)/test_s3_launcher: targets/s3/tests/test_launcher.c targets/s3/launcher.c \
                           targets/s3/launcher.h targets/s3/desktop.h $(OBJECTS) $(HEADERS) $(S3_PREFS)
	$(CC) $(CFLAGS) $(SAN) -I$(TEXT)/targets/s3 -o $@ $< targets/s3/preferences.c \
	    targets/s3/store.c $(OBJECTS) $(LDLIBS)

# Check the S3 image selector on the host without an Xtensa toolchain or emulator.
S3_LOADER := targets/s3/boot/loader
$(BUILD)/loader_vectors.h: $(S3_LOADER)/vectors.py $(S3_LOADER)/cases.py $(S3_LOADER)/pins.py \
                           targets/s3/image.py tools/xtensa_elf.py
	@mkdir -p $(@D)
	$(PYTHON) -B $< > $@.tmp && mv $@.tmp $@

$(BUILD)/test_s3_loader: $(addprefix $(S3_LOADER)/,test_loader.c image.c sha256.c image.h trial.h sha256.h pick.h) \
                         $(BUILD)/loader_vectors.h tests/test.h
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_PICKER -I$(BUILD) -o $@ $(filter %.c,$^)

# Another firmware in flash: its file, its place, power cuts and the start.
S3_GUEST := $(addprefix targets/s3/guest/,file.c image.c record.c install.c next.c)
$(BUILD)/test_s3_guest: targets/s3/tests/test_guest.c $(S3_GUEST) targets/s3/svc/md5.c targets/s3/boot/loader/sha256.c \
                        $(wildcard targets/s3/guest/*.h) targets/s3/update/ota.h targets/s3/boot/loader/trial.h targets/s3/tests/guest_model.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The choice of system from the keys to the flash.
$(BUILD)/test_s3_guest_page: targets/s3/tests/test_guest_page.c targets/s3/tests/home_stands.h targets/s3/tests/guest_model.h \
                             targets/s3/home.c $(wildcard targets/s3/guest/*.[ch] targets/s3/*.h targets/s3/net/*.h) \
                             $(wildcard targets/s3/card/*.h) $(S3_GUEST) targets/s3/svc/md5.c targets/s3/boot/loader/sha256.c \
                             $(S3_PREFS) $(BUILD)/s3_version.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -DHOST -DS3_CARD -DS3_GUARD -DS3_FLASH_STORE -DS3_BOOT_APPS -Wno-missing-prototypes \
	    -I$(TEXT)/targets/s3 -o $@ $< $(S3_GUEST) targets/s3/guest/move.c targets/s3/svc/md5.c \
	    targets/s3/boot/loader/sha256.c targets/s3/preferences.c $(OBJECTS) $(LDLIBS)

# The window at the start, on a clock of its own.
$(BUILD)/test_s3_start: targets/s3/tests/test_start.c $(addprefix targets/s3/guest/,window.c choose.c) \
                        $(wildcard targets/s3/guest/*.h targets/s3/*.h) targets/s3/scheduler.c targets/s3/update/ota.h \
                        targets/s3/boot/loader/trial.h targets/s3/boot/loader/screen.h $(S3_LOADER)/pick.h $(S3_PREFS) $(HEADERS) tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_APPS -DS3_FLASH_STORE -DS3_COLD_BOOT -I$(TEXT)/targets/s3 -o $@ $< targets/s3/scheduler.c

$(BUILD)/menu/letters.h: $(S3_LOADER)/letters.py $(S3_LOADER)/prompt.json components/gfx/assets/font_inter_15_600.c \
                        $(wildcard components/shell/text/*.json)
	@mkdir -p $(@D)
	$(PYTHON) -B $< > $@

$(BUILD)/test_s3_menu: targets/s3/tests/test_menu.c $(addprefix $(S3_LOADER)/,menu.c menu_draw.c menu.h pick.h screen.h) \
                       targets/s3/keys.h targets/s3/store.c targets/s3/store.h $(S3_LOADER)/pick.c \
                       $(wildcard targets/s3/guest/*.h) $(BUILD)/menu/letters.h tests/test.h \
                       tools/common/picture.c tools/common/picture.h tools/common/png.c tools/common/png.h
	$(CC) $(CFLAGS) $(SAN) -DS3_BOOT_SCREEN -DS3_BOOT_PICKER -DS3_FLASH_STORE -I$(BUILD)/menu -o $@ \
	    $(filter-out %/pick.c,$(filter %.c,$^))

# The whole second stage, start after start. test-s3-ota builds it with A/B slots.
$(BUILD)/test_s3_boot: targets/s3/tests/test_boot.c $(addprefix $(S3_LOADER)/,image.c sha256.c boot.c image.h trial.h sha256.h) \
                       $(BUILD)/loader_vectors.h tests/test.h
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -o $@ $(filter-out %/boot.c,$(filter %.c,$^))

DIRECT := $(addprefix components/system/src/direct/,direct.c api.c mail.c feeds.c ftp.c)
$(BUILD)/test_direct: tests/test_direct.c $(DIRECT) components/update/src/json.c \
                      components/system/src/direct/direct.h components/update/include/update/json.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The bundled emulators link their respective cores directly into the app.
$(BUILD)/app_nes: $(wildcard components/nes/src/*.[ch] components/nes/include/nes/*.h)
$(BUILD)/app_nes: CFLAGS += -Icomponents/nes/include

$(BUILD)/app_snes: $(wildcard components/snes/src/*.[ch] components/snes/include/snes/*.h)
$(BUILD)/app_snes: CFLAGS += -Icomponents/snes/include

$(BUILD)/app_sms: $(wildcard components/sms/src/*.[ch] components/sms/include/sms/*.h)
$(BUILD)/app_sms: $(BUILD)/star_gear.h
$(BUILD)/app_sms: CFLAGS += -Icomponents/sms/include -I$(BUILD)
$(BUILD)/star_gear.h: games/retro.py games/build.py
	@mkdir -p $(@D)
	$(PYTHON) -BS $< --gear-header $@.tmp && mv $@.tmp $@

$(BUILD)/app_pce: $(wildcard components/pce/src/*.[ch] components/pce/include/pce/*.h)
$(BUILD)/app_pce: CFLAGS += -Icomponents/pce/include

$(BUILD)/app_gba: $(wildcard components/gba/src/*.[ch] components/gba/include/gba/*.h)
$(BUILD)/app_gba: CFLAGS += -Icomponents/gba/include -DGBA_JIT_MODEL -DGBA_MORE='"../../../apps/gba/loops.h"'

$(BUILD)/app_p8: $(wildcard components/p8/src/*.[ch] components/p8/include/p8/*.h) $(TEXT)/apps/p8/text/glow.p8.inc
$(BUILD)/app_p8: $(BUILD)/p8_carts.h
$(BUILD)/app_p8: CFLAGS += -Icomponents/p8/include -I$(BUILD)
$(BUILD)/p8_carts.h: tests/p8_carts.py
	@mkdir -p $(@D)
	$(PYTHON) -BS $< > $@.tmp && mv $@.tmp $@

$(TEXT)/apps/p8/text/glow.p8.inc: apps/p8/glow.p8 tools/apps/embed.py
	@mkdir -p $(@D)
	$(PYTHON) -BS tools/apps/embed.py $< $@

GB := $(wildcard components/gb/src/*.c)
$(BUILD)/test_gb $(BUILD)/app_gameboy: $(GB) components/gb/src/gb_internal.h components/gb/include/gb/gb.h
$(BUILD)/test_gb $(BUILD)/app_gameboy: CFLAGS += -Icomponents/gb/include
$(BUILD)/test_gb: tests/test_gb.c tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

# The picture decoders of Files, and the same against Pillow and libjpeg where they are installed.
PICTURES := $(wildcard components/pictures/src/*.c)
$(BUILD)/test_pictures: tests/test_pictures.c tests/test.h $(wildcard tests/pictures/*.*)
$(BUILD)/pictures_bridge: tests/pictures_bridge.c
$(BUILD)/test_pictures $(BUILD)/pictures_bridge: $(PICTURES) \
                        $(wildcard components/pictures/src/*.h components/pictures/include/pictures/*.h)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DPICTURES_GUARD -Icomponents/pictures/include -o $@ $(filter %.c,$^)
$(BUILD)/app_files: $(PICTURES) $(wildcard components/pictures/src/*.h components/pictures/include/pictures/*.h)
$(BUILD)/app_files: CFLAGS += -Icomponents/pictures/include
# And on the card code of the device, for the time that a call may take.
S3_PICTURES := $(PICTURES) $(addprefix targets/s3/card/,fat.c names.c volume.c directory.c files.c) \
               components/portal/src/path.c
$(BUILD)/test_s3_pictures: targets/s3/tests/test_pictures.c $(S3_PICTURES) tests/pictures_made.h tests/test.h \
                          $(wildcard components/pictures/src/*.h components/pictures/include/pictures/*.h) \
                          $(wildcard targets/s3/card/*.h) components/system/src/fat.h \
                          components/portal/src/utf8.h components/portal/include/portal/path.h \
                          components/portal/include/portal/private.h \
                          sdk/include/sumios/files.h sdk/include/sumios/system.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/pictures/include -Icomponents/portal/src -o $@ $(filter %.c,$^)
$(BUILD)/test_pictures_compare: tests/test_pictures_compare.py $(BUILD)/pictures_bridge
	printf '#!/bin/sh\nout=$$(%s -B -W ignore $< %s 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(PYTHON)" "$(BUILD)/pictures_bridge" > $@
	@chmod +x $@

$(BUILD)/launcher_icons.inc: tests/launcher_icons.py tools/apps/build.py tools/icons/pack.py \
                             $(wildcard apps/*/app.json apps/*/*.svg brand/icons/*.svg)
	@mkdir -p $(@D)
	$(PYTHON) -B $< > $@.tmp && mv $@.tmp $@

$(BUILD)/test_launcher: tests/test_launcher.c $(OBJECTS) $(HEADERS) $(BUILD)/launcher_icons.inc
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -o $@ $< $(OBJECTS) $(LDLIBS)

# What Sushi does with data, against what Python, zlib and OpenSSL make of the same inputs.
SUSHI_OPS := $(addprefix apps/sushi/,ops.c guess.c hash.c inflate.c make.c)
$(BUILD)/sushi.vectors: tests/sushi_vectors.py apps/sushi/ops.h
	@mkdir -p $(@D)
	$(PYTHON) -BS $< $@.tmp && mv $@.tmp $@
$(BUILD)/test_sushi_ops: tests/test_sushi_ops.c $(SUSHI_OPS) apps/sushi/ops.h apps/sushi/parts.h tests/test.h \
                         $(BUILD)/sushi.vectors
	$(CC) $(CFLAGS) $(SAN) -DSUSHI_VECTORS='"$(BUILD)/sushi.vectors"' -o $@ $(filter %.c,$^) $(LDLIBS)

# The browser's JavaScript parser alone, without the system.
$(BUILD)/test_js: tests/test_js.c apps/browser/js.c apps/browser/js_scan.c apps/browser/js.h apps/browser/js_scan.h \
                  $(wildcard tests/data/js/*.js) tests/js/print.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Iapps/browser -o $@ $(filter %.c,$^)

# The machine that runs what the parser reads, with the cases that Node has answered before, and the
# document that it has. Numbers and dates go through what the device has for them, which knows less
# than the computer's library.
JS_ON_DEVICE = -include targets/s3/format.h -include targets/s3/decimal.h -Dsnprintf=s3_snprintf \
               -Dstrtod=s3_strtod -Dstrtol=s3_strtol -Dstrtoul=s3_strtoul
JS_ENGINE = $(patsubst apps/browser/%.c,$(BUILD)/js/%.o,$(wildcard apps/browser/js*.c))
$(JS_ENGINE): $(BUILD)/js/%.o: apps/browser/%.c $(wildcard apps/browser/js*.h) targets/s3/format.h targets/s3/decimal.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(JS_ON_DEVICE) -c $< -o $@

$(BUILD)/test_js_run $(BUILD)/test_js_page: $(BUILD)/%: tests/%.c $(JS_ENGINE) targets/s3/format.c targets/s3/decimal.c \
                                                       $(wildcard tests/js/run/* tests/js/page/*) tests/test.h
	$(CC) $(CFLAGS) $(SAN) -Iapps/browser -o $@ $< $(JS_ENGINE) targets/s3/format.c targets/s3/decimal.c $(LDLIBS)

$(BUILD)/test_%: tests/test_%.c $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(OBJECTS) $(LDLIBS)

# The device's reader of the window an app brings, against the GitHub one as the build makes it.
$(BUILD)/github.portal: tools/apps/portal.py apps/github/app.json $(wildcard apps/github/portal/* sdk/portal/*)
	@mkdir -p $(@D)
	$(PYTHON) -B tools/apps/portal.py apps/github $@ >/dev/null
$(BUILD)/test_portal_extension: tests/test_portal_extension.c $(OBJECTS) $(HEADERS) $(BUILD)/github.portal
	$(CC) $(CFLAGS) $(SAN) -DFIXTURE='"$(BUILD)/github.portal"' -o $@ $< $(OBJECTS) $(LDLIBS)

$(BUILD)/components/shell/%.o $(BUILD)/test_texts $(BUILD)/test_shell_screens $(BUILD)/test_shell_device: CFLAGS += -I$(SHELL_TEXT)

# The covers of the games as packages have them, for the pictures of the Games screen.
COVERS  := $(patsubst apps/%/cover.png,$(BUILD)/covers/%,$(wildcard apps/*/cover.png))
$(BUILD)/covers/%: apps/%/cover.png tools/apps/cover.py
	@mkdir -p $(@D)
	$(PYTHON) tools/apps/cover.py $< $@
# And the ones that the system brings for its Store.
$(BUILD)/store/store_covers.h: tools/apps/cover.py $(wildcard apps/*/cover.png)
	@mkdir -p $(@D)
	$(PYTHON) -B tools/apps/cover.py --store $@
$(BUILD)/test_shell_screens: $(COVERS) $(BUILD)/store/store_covers.h tests/data/store_catalogue.h
$(BUILD)/test_shell_screens: CFLAGS += -DCOVERS='"$(BUILD)/covers"' -I$(BUILD)/store
$(filter $(BUILD)/components/shell/%,$(OBJECTS)) $(BUILD)/test_texts $(BUILD)/test_shell_screens $(BUILD)/test_shell_device: $(SHELL_TEXT)/text.h

$(TEXT)/%/text.o: $(TEXT)/%/text.c
	$(CC) $(CFLAGS) $(SAN) -c -o $@ $<

# The tool's own tests, which also compile what it makes.
$(BUILD)/test_make: tools/text/test_make.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(CC="%s" CFLAGS="%s" %s tools/text/test_make.py 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(CC)" "$(CFLAGS) $(SAN)" "$(PYTHON)" > $@
	@chmod +x $@

# The RAM range probe: its checker on the host, and its parser and layout rules.
$(BUILD)/test_s3_ram_map: tests/device/ram_map/test_pattern.c tests/device/ram_map/pattern.h \
                          tests/device/ram_map/ranges.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $<

$(BUILD)/test_s3_ram_map_results: tests/device/ram_map/test_results.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(%s -B $< 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(PYTHON)" > $@
	@chmod +x $@

# The files of screenshots, read with Python's zlib.
$(BUILD)/shot_png: tests/shot_png.c components/shot/src/png.c components/shot/include/shot/png.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)
$(BUILD)/test_shot: $(BUILD)/shot_png

# Offline build tools and the published app index.
$(PYTESTS): $(BUILD)/%: tests/%.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(%s -B $< 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(PYTHON)" > $@
	@chmod +x $@

# The documentation against the headers, the tools and the stage, which runs the first app.
$(BUILD)/test_docs: tests/test_docs.py $(STAGE) $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	printf '#!/bin/sh\nCC="%s" exec %s -B %s %s "$$@" 2>&1\n' "$(CC)" "$(PYTHON)" "$<" \
	  "$(filter %.c $(BUILD)/stage/cities.o,$(STAGE)) $(APP_OBJECTS)" > $@
	@chmod +x $@

# The tests of the tool that makes the installer page, on an invented release.
$(BUILD)/test_site: tests/test_site.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(%s -B tests/test_site.py 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(PYTHON)" > $@
	@chmod +x $@

$(BUILD)/test_stage $(BUILD)/test_stage_play: $(BUILD)/%: tests/%.c $(STAGE) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -DAPP_FOLDER='"tests"' -o $@ \
	  $(filter %.c $(BUILD)/stage/cities.o,$^) $(OBJECTS) $(LDLIBS)

# The emulator's large test package. The test includes its source.
$(BUILD)/test_large_app: tests/test_large_app.c $(STAGE) $(OBJECTS) $(HEADERS) \
                         tests/device/large_app/large/app.c tests/device/large_app/pattern.h
	$(CC) $(CFLAGS) $(SAN) -DAPP_FOLDER='"tests"' -o $@ \
	  $(filter-out %/app.c,$(filter %.c $(BUILD)/stage/cities.o,$^)) $(OBJECTS) $(LDLIBS)

# The stage has the cities of the system, with every name of the shell's texts, finding and cities
# given a prefix, so that an app's own texts link next to them.
$(BUILD)/stage/names.h: $(SHELL_TEXT)/stamp $(SHELL_TEXT)/text.h components/shell/src/find.h components/shell/include/shell/cities.h
	@mkdir -p $(@D)
	grep -ho '\<\(text\|find\|city\)_[a-z0-9_]*\>' $^ | sort -u | sed 's/.*/#define & stage_&/' > $@

$(BUILD)/stage/cities.o: tools/stage/cities.c components/system/src/city_api.c $(BUILD)/stage/names.h $(SHELL_TEXT)/text.c $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -I$(SHELL_TEXT) -include $(BUILD)/stage/names.h -c -o $@ $<

# Keep the objects, so that a change to one app builds only that app.
.SECONDARY: $(OBJECTS)

# The encoder.c of these includes the QR encoder, so rebuild when either source changes.
$(BUILD)/app_vpn $(BUILD)/app_sushi: INCLUDED := apps/qr/qr.c
$(BUILD)/app_vpn $(BUILD)/app_sushi: apps/qr/qr.c apps/qr/qr.h

# The browser reuses the Reader image decoders through its own translation units.
BROWSER_CODE := $(addprefix apps/reader/,files.c zip.c scale.c png.c jpeg.c)
$(BUILD)/app_browser: INCLUDED := $(BROWSER_CODE)
$(BUILD)/app_browser: $(BROWSER_CODE) apps/reader/reader.h apps/reader/picture.h apps/reader/test_pictures.h apps/browser/json.h apps/browser/picture_size.h

# The bundled playlist is also available on the host without a card.
$(BUILD)/app_radio: $(TEXT)/apps/radio/text/stations.m3u.inc
$(TEXT)/apps/radio/text/stations.m3u.inc: apps/radio/stations.m3u tools/apps/embed.py
	$(PYTHON) -BS tools/apps/embed.py $< $@

# An app and its test, in front of the stage that plays the system.
.SECONDEXPANSION:
$(BUILD)/app_%: $$(wildcard apps/$$*/*.[ch]) $$(call texts,apps/$$*) $(wildcard apps/common/*.h) $(STAGE) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) -I$(TEXT)/apps/$*/text $(SAN) -DAPP_FOLDER='"apps/$*"' -o $@ \
	  $(filter %.c $(BUILD)/stage/cities.o,$(filter-out $(INCLUDED),$^)) $(APP_OBJECTS) $(LDLIBS)

# The Keyboard app over Bluetooth, with the board's fonts and its usb/hid.c.
$(BUILD)/test_s3_keyboard_ble: targets/s3/tests/test_keyboard_ble.c apps/keyboard/app.c targets/s3/ble/words.c \
                               targets/s3/tests/usb_model.c $(addprefix targets/s3/usb/,hid.c otg.c turn.c) \
                               $(wildcard targets/s3/usb/*.h targets/s3/ble/*.h apps/common/*.h) $(S3_PREFS) \
                               $(TEXT)/apps/keyboard/text/text.c $(TEXT)/apps/keyboard/text/text.h $(OBJECTS) $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -I$(TEXT)/apps/keyboard/text -c -o $(@D)/keyboard_ble_app.o apps/keyboard/app.c
	$(CC) $(CFLAGS) $(SAN) -c -o $(@D)/keyboard_ble_text.o $(TEXT)/apps/keyboard/text/text.c
	$(CC) $(CFLAGS) $(SAN) -DS3_BLE -DS3_BOOT_APPS -I$(TEXT)/targets/s3 -o $@ $< targets/s3/tests/usb_model.c \
	    $(addprefix targets/s3/usb/,hid.c otg.c turn.c) targets/s3/preferences.c \
	    $(@D)/keyboard_ble_app.o $(@D)/keyboard_ble_text.o $(APP_OBJECTS) $(LDLIBS)

# Exercise the full Calculator suite with the same conversions as the S3 ABI.
$(BUILD)/s3/calculator.o: apps/calculator/app.c apps/calculator/units.h $(TEXT)/apps/calculator/text/text.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -I$(TEXT)/apps/calculator/text -Dstrtod=s3_strtod \
	  -Dstrtol=s3_strtol -Dsnprintf=s3_snprintf -c $< -o $@

$(BUILD)/test_s3_calculator: $(BUILD)/s3/calculator.o apps/calculator/test.c apps/calculator/units.c \
                             $(TEXT)/apps/calculator/text/text.c $(STAGE) $(OBJECTS) $(HEADERS) \
                             targets/s3/format.c targets/s3/format.h targets/s3/decimal.c targets/s3/decimal.h
	$(CC) $(CFLAGS) $(SAN) -I$(TEXT)/apps/calculator/text -DAPP_FOLDER='"apps/calculator"' \
	  -o $@ $< $(filter %.c $(BUILD)/stage/cities.o,$^) $(APP_OBJECTS) $(LDLIBS)

# An app with a text/ folder gets its own text.h and text.c, so it is not linked with the shell's.
APP_OBJECTS = $(filter-out $(BUILD)/components/shell/% $(SHELL_TEXT)/%,$(OBJECTS))
texts = $(if $(wildcard $(1)/text),$(TEXT)/$(1)/text/text.c $(TEXT)/$(1)/text/text.h)

# The folder is a prerequisite so that a file added or taken away counts. The tool leaves text.h and
# text.c alone when they stay the same, so only what uses a changed one is built again.
$(TEXT)/%/stamp: $$(wildcard $$*/*.json) $$* tools/text/make.py components/gfx/assets/latin.c
	@mkdir -p $(@D)
	$(PYTHON) tools/text/make.py $* $(@D)
	@touch $@
$(TEXT)/%/text.c $(TEXT)/%/text.h: $(TEXT)/%/stamp ;
.PRECIOUS: $(TEXT)/%/stamp $(TEXT)/%/text.c $(TEXT)/%/text.h

clean:
	rm -rf $(BUILD)

# An app in the browser, built again after every change: make sim APP=snake. Needs Node 20.
.PHONY: sim test-sim test-site
sim:
	$(if $(APP),,$(error Say which app, such as make sim APP=snake))
	node tools/sim/sim.mjs apps/$(APP) $(PORT)

test-sim:
	node --test tools/sim/test_sim.mjs

# The web front of the portal and the mock of the device it talks to, and the device's encoder
# against the browser's decoder. Needs Node 20 and python3.
.PHONY: test-portal
test-portal: $(BUILD)/test_portal_cross
	$(BUILD)/test_portal_cross
	node --test tools/portal/test_api.mjs tools/portal/test_mock.mjs tools/portal/test_codec.mjs tools/portal/test_cross.mjs \
	    tools/portal/test_extensions.mjs tools/portal/test_radio.mjs tools/portal/test_sounds.mjs \
	    tools/portal/test_app_files.mjs tools/portal/test_tiles.mjs
	$(PYTHON) tools/portal/pack.py

# The portal's command line, tried against the mock. Needs Node 20 and python3.
# The service transport on the native stack, against a second stack
# that plays router, DNS server and peer.
# The service room's connection line and task slots, with stand-ins for
# TLS and the transport.
$(BUILD)/test_s3_svc_room: targets/s3/tests/test_svc_room.c targets/s3/svc/room.c targets/s3/svc/tasks.c \
                           targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/svc/room.h \
                           targets/s3/svc/tasks.h targets/s3/svc/svc.h targets/s3/fiber.h targets/s3/tests/idle.h tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(S3_IDLE) -Itargets/s3/tls -Itargets/s3/svc/compat -o $@ $(filter %.c,$^) -lpthread

# The tunnel around an app that takes the services' memory: svc/vpn.c and the
# task pool it holds, on the real network, against the scripted WireGuard peer.
S3_SVC_VPN := $(addprefix targets/s3/svc/,vpn.c tasks.c room.c net.c stack.c) \
              targets/s3/fiber.c targets/s3/scheduler.c targets/s3/tests/fiber_host.c targets/s3/tests/wg_peer.c \
              $(addprefix components/vpn/,wg_profile.c wg_transport.c openvpn.c) targets/s3/arena.c
$(BUILD)/test_s3_svc_vpn: targets/s3/tests/test_svc_vpn.c $(S3_SVC_VPN) $(S3_IP) $(S3_IP_HEADERS) $(S3_WG) \
                          $(wildcard targets/s3/wg/*.h targets/s3/svc/*.h targets/s3/svc/compat/*/*.h) \
                          targets/s3/fiber.h targets/s3/tests/wg_peer.h $(VPN_HEADERS) targets/s3/arena.h \
                          targets/s3/tests/arena_block.h targets/s3/tests/idle.h $(wildcard targets/s3/wifi/*.h) \
                          sdk/package.h $(BUILD)/ram/ram_plan.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DS3_BOOT_APPS $(S3_IDLE) -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Icomponents/vpn -Icomponents/vpn/include -I$(BUILD)/ram -Isdk -o $@ $< $(S3_SVC_VPN) $(S3_IP) \
	    $(filter-out targets/s3/boot/loader/sha256.c,$(S3_WG)) -lcrypto -lpthread

# The weather service while the task pool and the heap are lent.
$(BUILD)/test_s3_svc_held: targets/s3/tests/test_svc_held.c targets/s3/svc/system.c targets/s3/svc/tasks.c \
                           components/system/src/weather.c components/system/src/forecast.c \
                           components/update/src/json.c targets/s3/fiber.c targets/s3/fiber.h \
                           targets/s3/tests/fiber_host.c \
                           $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*.h targets/s3/svc/compat/*/*.h) \
                           $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DS3_WIFI -Itargets/s3/tls -Itargets/s3/svc/compat -o $@ $< targets/s3/svc/tasks.c \
	    components/system/src/forecast.c components/update/src/json.c targets/s3/fiber.c \
	    targets/s3/tests/fiber_host.c -lpthread -lm

# The job layer for the open app on host fibers and the room, with a
# stand-in for the direct services.
$(BUILD)/test_s3_svc_jobs: targets/s3/tests/test_svc_jobs.c targets/s3/svc/jobs.c targets/s3/svc/room.c \
                           targets/s3/svc/tasks.c targets/s3/fiber.c targets/s3/tests/fiber_host.c \
                           $(wildcard targets/s3/svc/*.h) targets/s3/fiber.h components/system/src/direct/direct.h \
                           tests/test.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Itargets/s3/tls -Itargets/s3/svc/compat -Icomponents/system/src/direct \
	    -o $@ $(filter %.c,$^) -lpthread

# Toolkit's service on the real job layer and network over a made-up LAN,
# with Wi-Fi and as a build without it.
S3_SVC_TOOLKIT := $(addprefix targets/s3/svc/,toolkit.c jobs.c room.c tasks.c net.c stack.c) $(S3_IP) \
                  targets/s3/fiber.c targets/s3/scheduler.c targets/s3/tests/fiber_host.c
$(BUILD)/test_s3_svc_toolkit $(BUILD)/test_s3_svc_toolkit_wired: targets/s3/tests/test_svc_toolkit.c $(S3_SVC_TOOLKIT) \
        $(S3_IP_HEADERS) $(wildcard targets/s3/svc/*.h targets/s3/wifi/*.h) targets/s3/fiber.h \
        components/system/src/direct/direct.h components/portal/src/utf8.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(if $(filter %_wired,$@),,-DS3_WIFI) -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Icomponents/system/src/direct -o $@ $< $(S3_SVC_TOOLKIT) -lpthread

# The declared hosts of the QEMU service test's app.
$(BUILD)/asker_network.h: tests/device/svc_qemu/app/app.json tools/apps/network.py
	@mkdir -p $(@D)
	python3 -B tools/apps/network.py $< >$@.tmp && mv $@.tmp $@

# os_http on the same layer and the real client, against a local server.
S3_SVC_HTTP := $(addprefix targets/s3/svc/,room.c conn.c http.c rules.c trust.c tasks.c jobs.c app_http.c access.c) \
               targets/s3/store.c \
               targets/s3/fiber.c targets/s3/tests/fiber_host.c targets/s3/tests/svc_posix.c \
               targets/s3/tests/lockstep.c targets/s3/tls/client.c targets/s3/tests/tls_chain.c
$(BUILD)/test_s3_svc_http: targets/s3/tests/test_svc_http.c $(S3_SVC_HTTP) $(S3_TLS_CHAIN) $(S3_TLS) \
                           $(S3_TLS_HEADERS) $(wildcard targets/s3/svc/*.h targets/s3/svc/compat/*/*.h) \
                           targets/s3/fiber.h targets/s3/tests/svc_posix.h targets/s3/tests/lockstep.h \
                           components/system/src/direct/direct.h tests/device/svc_qemu/app/asks.h \
                           $(BUILD)/asker_network.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(OPENSSL_FLAGS) -DSVC_TEST_TRUST -Itargets/s3/tls -Itargets/s3/svc/compat \
	    -Icomponents/system/src/direct -Itargets/s3/tests -I$(BUILD) -o $@ $< $(S3_SVC_HTTP) $(S3_TLS) \
	    $(LDLIBS) -lssl -lcrypto -lpthread

$(BUILD)/test_s3_svc_stack: targets/s3/tests/test_svc_stack.c targets/s3/svc/stack.c targets/s3/svc/stack.h \
                            targets/s3/svc/svc.h targets/s3/svc/transport.h targets/s3/tests/idle.h $(S3_IP) $(S3_IP_HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) $(S3_IDLE) -o $@ $< targets/s3/svc/stack.c $(S3_IP)

.PHONY: test-sumi
test-sumi:
	$(PYTHON) tools/sumi/test_sumi.py

# The installer page's logic: languages, a browser without Web Serial, the checks of the image.
test-site:
	node --test site/test_site.mjs site/test_rom.mjs

# Standalone Cardputer ADV builds. These targets never open a device.
.PHONY: s3 s3-apps s3-bundle s3-factory s3-release test-s3 test-s3-apps test-s3-product test-s3-release
s3:
	PYTHON="$(PYTHON)" sh targets/s3/build.sh

s3-apps:
	PYTHON="$(PYTHON)" sh targets/s3/build.sh --apps

s3-bundle: s3-apps
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -BS boot/bundle.py

s3-factory: s3-apps
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -BS boot/bundle.py --factory
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -BS ../../tools/release/installer.py

# Starts the product itself in the emulator, to its first picture. The images of
# test-s3 and test-s3-apps are built without Espressif's Wi-Fi driver.
test-s3-product: s3-bundle
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -BS tests/test_bundle.py Bundle.test_exact_inputs

# The release tools on this build, and what they must refuse.
test-s3-release: s3-factory
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -B ../../tests/test_s3_release.py

# The files of a release that need no key, in build/release. TAG=v1.2.0
# also checks what a release from that tag needs. Signs and sends nothing.
s3-release: s3-factory
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -BS ../../tools/release/pack.py $(TAG:%=--tag %)

test-s3:
	PYTHON="$(PYTHON)" sh targets/s3/boot/build.sh

# The start of another firmware alone, in the emulator. test-s3 has it too.
.PHONY: test-s3-guest
test-s3-guest:
	cd targets/s3 && . ./sources.sh && sh guest/qemu/build.sh && "$(PYTHON)" -B boot/disk.py --guest

test-s3-apps: $(BUILD)/settings_image
	PYTHON="$(PYTHON)" sh targets/s3/boot/build.sh --apps
	$(PYTHON) -BS tests/test_s3_migration.py $(BUILD)/settings_image
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -BS boot/bundle.py --factory
	cd targets/s3 && . ./sources.sh && "$(PYTHON)" -BS ../../tools/release/installer.py
	$(PYTHON) -BS tests/test_s3_factory.py
