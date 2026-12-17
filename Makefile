# Everything that runs on a computer: tests and desktop tools. The firmware is built with ESP-IDF.

CC      ?= cc
BUILD   ?= build/host
WARN    := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wpointer-arith -Werror
CFLAGS  := -std=c17 -O2 -g $(WARN) -Icomponents/gfx/include -Icomponents/ui/include -Icomponents/board/include -Itests -Itools
SAN     := -fsanitize=address,undefined -fno-sanitize-recover=undefined
LDLIBS  := -lm

LIB     := $(wildcard components/gfx/src/*.c components/gfx/assets/*.c components/ui/src/*.c) \
           components/board/src/sweep.c
COMMON  := $(wildcard tools/common/*.c)
TESTS   := $(patsubst tests/test_%.c,$(BUILD)/test_%,$(wildcard tests/test_*.c))
HEADERS := $(wildcard components/*/include/*/*.h components/*/src/*.h tests/*.h tools/common/*.h)

.PHONY: test clean
test: $(TESTS)
	@fail=0; for t in $(TESTS); do \
	  if $$t; then echo "ok    $$(basename $$t)"; else echo "FAIL  $$(basename $$t)"; fail=1; fi; \
	done; exit $$fail

$(BUILD)/test_%: tests/test_%.c $(LIB) $(COMMON) $(HEADERS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(LIB) $(COMMON) $(LDLIBS)

clean:
	rm -rf $(BUILD)
