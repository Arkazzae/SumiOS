# Everything that runs on a computer: tests and desktop tools. The firmware is built with ESP-IDF.

CC      ?= cc
BUILD   ?= build/host
WARN    := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wpointer-arith -Werror
CFLAGS  := -std=c17 -O2 -g $(WARN) \
           -Icomponents/gfx/include -Icomponents/ui/include -Icomponents/shell/include \
           -Icomponents/board/include -Icomponents/system/include -Isdk/include -Itests -Itools
SAN     := -fsanitize=address,undefined -fno-sanitize-recover=undefined
LDLIBS  := -lm

LIB     := $(wildcard components/gfx/src/*.c components/gfx/assets/*.c components/ui/src/*.c) \
           $(wildcard components/shell/src/*.c) components/board/src/sweep.c \
           components/system/src/keymap.c $(wildcard tools/common/*.c)
OBJECTS := $(LIB:%.c=$(BUILD)/%.o)
STAGE   := $(wildcard tools/stage/*.c)
TESTS   := $(patsubst tests/test_%.c,$(BUILD)/test_%,$(wildcard tests/test_*.c)) \
           $(patsubst apps/%/test.c,$(BUILD)/app_%,$(wildcard apps/*/test.c))
HEADERS := $(wildcard components/*/include/*/*.h components/*/src/*.h tests/*.h tools/*/*.h \
           sdk/include/*.h sdk/include/*/*.h)

.PHONY: test clean
test: $(TESTS)
	@fail=0; for t in $(TESTS); do \
	  if $$t; then echo "ok    $$(basename $$t)"; else echo "FAIL  $$(basename $$t)"; fail=1; fi; \
	done; exit $$fail

$(BUILD)/%.o: %.c $(HEADERS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(SAN) -c -o $@ $<

$(BUILD)/test_%: tests/test_%.c $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -o $@ $< $(OBJECTS) $(LDLIBS)

$(BUILD)/test_stage: tests/test_stage.c $(STAGE) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -DAPP_FOLDER='"tests"' -o $@ $(filter %.c,$^) $(OBJECTS) $(LDLIBS)

# Keep the objects, so that a change to one app builds only that app.
.SECONDARY: $(OBJECTS)

# An app and its test, in front of the stage that plays the system.
.SECONDEXPANSION:
$(BUILD)/app_%: $$(wildcard apps/$$*/*.[ch]) $(STAGE) $(OBJECTS) $(HEADERS)
	$(CC) $(CFLAGS) $(SAN) -DAPP_FOLDER='"apps/$*"' -o $@ $(filter %.c,$^) $(OBJECTS) $(LDLIBS)

clean:
	rm -rf $(BUILD)
