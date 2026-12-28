# SMFPLAY.X - SMF player for X68000 MIDI board
# Prerequisite: elf2x68k toolchain on PATH (source ../env.sh)

HOSTCC  ?= gcc
TEST_MID ?= $(wildcard $(HOME)/workspace/proactivity/sc88-xmas/XMAS88.MID)
CC      = m68k-xelf-gcc
CFLAGS  = -O2 -Wall -Wextra -specs=nano.specs
# newlib (nano.specs) + elf2x68k libdos/libiocs headers; no XC library.
TARGET  = SMFPLAY.X

all: $(TARGET)

$(TARGET): main.c smf.c ym3802.c panel.c smf.h ym3802.h panel.h
	$(CC) $(CFLAGS) -o $@ main.c smf.c ym3802.c panel.c

test: test_smf test_panel
	./test_smf $(if $(TEST_MID),"$(TEST_MID)")
	./test_panel

test_panel: test_panel.c panel.c panel.h
	$(HOSTCC) -std=c99 -Wall -Wextra -O2 -o $@ test_panel.c

test_smf: test_smf.c smf.c smf.h
	$(HOSTCC) -std=c99 -Wall -Wextra -O2 -o $@ test_smf.c smf.c

clean:
	rm -f $(TARGET) $(TARGET).elf test_smf test_panel

.PHONY: all test clean
