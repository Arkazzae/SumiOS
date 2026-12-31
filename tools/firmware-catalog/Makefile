# Run from tools/firmware-catalog or build/katalog-firmware.
SUMIOS_ROOT ?= $(abspath ../..)
export SUMIOS_ROOT
PYTHON ?= python3
CC ?= cc
FLAGS := -std=c17 -Wall -Wextra -Werror -pedantic
.PHONY: all page probe inspect test browser ram bundle
all: page

page:
	sh src/screen.sh
	$(PYTHON) -B src/page.py

probe:
	sh src/probe.sh

inspect: probe
	$(PYTHON) -B src/catalog.py
	$(MAKE) page

test: page probe
	$(PYTHON) -B tests/test_catalog.py
	$(CC) $(FLAGS) -Isrc tests/quick.c src/quick.c -o private/test_quick
	private/test_quick
	mkdir -p private/board
	node board/labels.cjs private/screen.wasm > private/board/labels.h
	$(CC) $(FLAGS) -Iprivate/board -Isrc -Iboard -I"$(SUMIOS_ROOT)/targets/s3" board/quick_draw.c tests/quick_draw.c -o private/test_draw
	private/test_draw
	node tests/flow.cjs
	$(PYTHON) -B board/drive.py

browser: page
	$(PYTHON) -B tests/browser.py

ram: page
	sh board/build.sh
	sh board/standalone.sh

bundle: page
	$(PYTHON) -B src/bundle.py
