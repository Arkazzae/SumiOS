# Everything that runs on a computer: tests and desktop tools. The firmware is built with ESP-IDF.

CC      ?= cc
BUILD   ?= build/host
WARN    := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wpointer-arith -Werror
CFLAGS  := -std=c17 -D_DEFAULT_SOURCE -O2 -g $(WARN) \
           -Icomponents/gfx/include -Icomponents/ui/include -Icomponents/shell/include \
           -Icomponents/board/include -Icomponents/system/include -Icomponents/audio/include \
           -Icomponents/player/include -Icomponents/radio/include -Icomponents/update/include \
           -Icomponents/portal/include \
           -Isdk -Isdk/include -Itests -Itools
SAN     := -fsanitize=address,undefined -fno-sanitize-recover=undefined
LDLIBS  := -lm

LIB     := $(wildcard components/gfx/src/*.c components/gfx/assets/*.c components/ui/src/*.c) \
           $(wildcard components/shell/src/*.c components/audio/src/*.c) components/board/src/sweep.c \
           $(wildcard components/player/src/*.c) $(wildcard components/update/src/*.c) \
           $(wildcard components/portal/src/*.c) \
           components/system/src/awake.c components/system/src/keymap.c components/system/src/catalog.c \
           components/system/src/forecast.c components/system/src/album.c components/system/src/chat_wire.c \
           components/system/src/album_jpeg.c \
           components/system/src/listing.c components/system/src/library.c \
           components/radio/src/machine.c \
           $(wildcard tools/common/*.c)
OBJECTS := $(LIB:%.c=$(BUILD)/%.o)
# Texts in every language. tools/text/make.py turns a text/ folder into text.h and text.c.
PYTHON  ?= python3
TEXT    := $(BUILD)/text
SHELL_TEXT := $(TEXT)/components/shell/text
OBJECTS += $(SHELL_TEXT)/text.o
STAGE   := $(filter-out tools/stage/cities.c,$(wildcard tools/stage/*.c)) $(BUILD)/stage/cities.o
OPENSSL_ROOT ?= $(firstword $(wildcard /opt/homebrew/opt/openssl@3 /usr/local/opt/openssl@3))
$(BUILD)/test_stage $(BUILD)/app_passwords: LDLIBS += $(if $(OPENSSL_ROOT),-I$(OPENSSL_ROOT)/include -L$(OPENSSL_ROOT)/lib) -lcrypto
$(BUILD)/test_stage $(BUILD)/app_passwords: tools/vault/openssl.c
TESTS   := $(patsubst tests/test_%.c,$(BUILD)/test_%,$(wildcard tests/test_*.c)) \
           $(patsubst apps/%/test.c,$(BUILD)/app_%,$(wildcard apps/*/test.c))
TESTS   += $(BUILD)/test_make $(BUILD)/test_app_rom $(BUILD)/test_publish $(BUILD)/test_site
TESTS   += $(BUILD)/test_portal_store_usb
TESTS   += $(BUILD)/test_s3_keys $(BUILD)/test_s3_launcher $(BUILD)/test_s3_loader
HEADERS := $(wildcard components/*/include/*/*.h components/*/src/*.h tests/*.h tools/*/*.h \
           sdk/*.h sdk/include/*.h sdk/include/*/*.h)

.PHONY: test clean
test: $(TESTS)
	@fail=0; for t in $(TESTS); do \
	  if $$t; then echo "ok    $$(basename $$t)"; else echo "FAIL  $$(basename $$t)"; fail=1; fi; \
	done; exit $$fail

$(BUILD)/%.o: %.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -c -o $@ $<

# Compare the standalone ADV decoder with the system keymap on a simulated bus.
$(BUILD)/test_s3_keys: targets/s3/tests/test_keys.c components/system/src/keymap.c \
                       targets/s3/keys.c targets/s3/keys.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(wordlist 1,2,$^)

# Draw the standalone carousel and the system launcher with the same host renderer.
$(BUILD)/test_s3_launcher: targets/s3/tests/test_launcher.c targets/s3/launcher.c \
                           targets/s3/launcher.h targets/s3/desktop.h $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(OBJECTS) $(LDLIBS)

# Check the S3 image selector on the host without an Xtensa toolchain or emulator.
S3_LOADER := targets/s3/boot/loader
$(BUILD)/loader_vectors.h: $(S3_LOADER)/vectors.py $(S3_LOADER)/pins.py
	@mkdir -p $(@D)
	$(PYTHON) -B $< > $@.tmp && mv $@.tmp $@

$(BUILD)/test_s3_loader: $(addprefix $(S3_LOADER)/,test_loader.c image.c sha256.c image.h) \
                         $(BUILD)/loader_vectors.h tests/test.h
	$(CC) $(CFLAGS) $(SAN) -I$(BUILD) -o $@ $(filter %.c,$^)

# Run the real OTA worker and trial timers with simulated partitions and power cuts.
$(BUILD)/test_update_system: tests/test_update_system.c components/system/src/update.c \
                             components/system/src/slots.c components/system/src/catalog.c \
                             components/update/src/update.c components/update/src/json.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/vpn/include -o $@ $< $(wordlist 4,6,$^)

$(BUILD)/test_portal_store_usb: CFLAGS += -DSUMIOS_USB_PORTAL=1
$(BUILD)/test_portal_store $(BUILD)/test_portal_store_usb: tests/test_portal_store.c \
                            components/system/src/web_store.c components/portal/src/request.c \
                            components/portal/src/store.c components/portal/src/json.c \
                            components/update/src/json.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_store_card: tests/test_store_card.c components/system/src/store_card.c components/system/src/catalog.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Icomponents/system/src -o $@ $(filter %.c,$^)

# Run the app lifecycle against simulated tasks, NVS and a bounded host heap.
$(BUILD)/test_run: tests/test_run.c components/system/src/app_ram.c components/system/src/catalog.c \
                   components/gfx/src/surface.c components/system/src/run.c components/system/src/values.c \
                   tests/heap/esp_heap_caps.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -DSUMIOS_VPN=1 -Itests/heap -Icomponents/system/src -o $@ $(wordlist 1,4,$^)

# Exercise the firmware allocator against a fragmented heap on the host.
$(BUILD)/test_app_ram: tests/test_app_ram.c components/system/src/app_ram.c \
                       tests/heap/esp_heap_caps.h $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -Itests/heap -Icomponents/system/src -o $@ $(wordlist 1,2,$^)

DIRECT := $(addprefix components/system/src/direct/,direct.c api.c mail.c feeds.c ftp.c)
$(BUILD)/test_direct: tests/test_direct.c $(DIRECT) components/update/src/json.c \
                      components/system/src/direct/direct.h components/update/include/update/json.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -o $@ $(filter %.c,$^)

$(BUILD)/test_%: tests/test_%.c $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(OBJECTS) $(LDLIBS)

$(BUILD)/components/shell/%.o $(BUILD)/test_texts $(BUILD)/test_shell_screens: CFLAGS += -I$(SHELL_TEXT)

# The Store reuses the Portal's translations for unchanged English summaries.
$(TEXT)/store_summaries.h: tools/portal/pack.py components/portal/text/en.json components/portal/text/pl.json
	@mkdir -p $(@D)
	$(PYTHON) $< --summaries $@
$(BUILD)/components/system/src/listing.o $(BUILD)/test_listing: $(TEXT)/store_summaries.h
$(BUILD)/components/system/src/listing.o $(BUILD)/test_listing: CFLAGS += -I$(TEXT)

# The covers of the games as packages have them, for the pictures of the Games screen.
COVERS  := $(patsubst apps/%/cover.png,$(BUILD)/covers/%,$(wildcard apps/*/cover.png))
$(BUILD)/covers/%: apps/%/cover.png tools/apps/cover.py
	@mkdir -p $(@D)
	$(PYTHON) tools/apps/cover.py $< $@
$(BUILD)/test_shell_screens: $(COVERS)
$(BUILD)/test_shell_screens: CFLAGS += -DCOVERS='"$(BUILD)/covers"'
$(filter $(BUILD)/components/shell/%,$(OBJECTS)) $(BUILD)/test_texts $(BUILD)/test_shell_screens: $(SHELL_TEXT)/text.h

$(TEXT)/%/text.o: $(TEXT)/%/text.c
	$(CC) $(CFLAGS) $(SAN) -c -o $@ $<

# The tool's own tests, which also compile what it makes.
$(BUILD)/test_make: tools/text/test_make.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(CC="%s" CFLAGS="%s" %s tools/text/test_make.py 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(CC)" "$(CFLAGS) $(SAN)" "$(PYTHON)" > $@
	@chmod +x $@

# The ROM allowlist and the tool that publishes apps, including sumios.json.
$(BUILD)/test_app_rom $(BUILD)/test_publish: $(BUILD)/%: tests/%.py
	@mkdir -p $(@D)
	printf '#!/bin/sh\nout=$$(%s -B $< 2>&1) || { echo "$$out"; exit 1; }\n' \
	  "$(PYTHON)" > $@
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

# The stage has the cities of the system, with every name of the shell's texts, finding and cities
# given a prefix, so that an app's own texts link next to them.
$(BUILD)/stage/names.h: $(SHELL_TEXT)/stamp $(SHELL_TEXT)/text.h components/shell/src/find.h components/shell/include/shell/cities.h
	@mkdir -p $(@D)
	grep -ho '\<\(text\|find\|city\)_[a-z0-9_]*\>' $^ | sort -u | sed 's/.*/#define & stage_&/' > $@

$(BUILD)/stage/cities.o: tools/stage/cities.c $(BUILD)/stage/names.h $(SHELL_TEXT)/text.c $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -I$(SHELL_TEXT) -include $(BUILD)/stage/names.h -c -o $@ $<

# Keep the objects, so that a change to one app builds only that app.
.SECONDARY: $(OBJECTS)

# vpn/encoder.c includes the QR encoder, so rebuild when either source changes.
$(BUILD)/app_vpn: INCLUDED := apps/qr/qr.c
$(BUILD)/app_vpn: apps/qr/qr.c apps/qr/qr.h

# An app and its test, in front of the stage that plays the system.
.SECONDEXPANSION:
$(BUILD)/app_%: $$(wildcard apps/$$*/*.[ch]) $$(call texts,apps/$$*) $(wildcard apps/common/*.h) $(STAGE) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) -I$(TEXT)/apps/$*/text $(SAN) -DAPP_FOLDER='"apps/$*"' -o $@ \
	  $(filter %.c $(BUILD)/stage/cities.o,$(filter-out $(INCLUDED),$^)) $(APP_OBJECTS) $(LDLIBS)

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
	node --test tools/portal/test_mock.mjs tools/portal/test_codec.mjs tools/portal/test_cross.mjs
	$(PYTHON) tools/portal/pack.py

# The portal's command line, tried against the mock. Needs Node 20 and python3.
.PHONY: test-sumi
test-sumi:
	$(PYTHON) tools/sumi/test_sumi.py

# The installer page's logic: languages, a browser without Web Serial, the checks of the image.
test-site:
	node --test site/test_site.mjs
