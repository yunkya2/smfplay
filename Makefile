# SMFPLAY.X - SMF player for X68000 MIDI board
# Prerequisite: elf2x68k toolchain on PATH (source ../env.sh)

HOSTCC  ?= gcc
XMAS_MID := $(wildcard $(HOME)/workspace/proactivity/sc88-xmas/XMAS88.MID)
TEST_MID ?= $(XMAS_MID)
CC      = m68k-xelf-gcc
CFLAGS  = -O2 -Wall -Wextra -specs=nano.specs
# newlib (nano.specs) + elf2x68k libdos/libiocs headers; no XC library.
TARGET  = SMFPLAY.X

all: $(TARGET) ITOR.X

diagnostic: diagnostic/ITOR.X

diagnostic/ITOR.X: CFLAGS += -DITOR_TRACE
diagnostic/ITOR.X: | diagnostic-dir

diagnostic-dir:
	mkdir -p diagnostic

ITOR.X diagnostic/ITOR.X: itor.c smf.c smf.h Makefile trace_entry.S
	$(CC) $(CFLAGS) -Os -flto -Wl,--gc-sections,-e,trace_entry -o $@ itor.c smf.c $(filter %.S,$^)

itor: itor.c smf.c smf.h
	$(HOSTCC) -std=c99 -Wall -Wextra -O2 -o $@ itor.c smf.c

$(TARGET): main.c smf.c ym3802.c panel.c smf.h ym3802.h panel.h
	$(CC) $(CFLAGS) -o $@ main.c smf.c ym3802.c panel.c

test: test_smf test_panel itor
	./test_smf $(if $(TEST_MID),"$(TEST_MID)")
	./test_panel
	python3 test_itor.py $(if $(XMAS_MID),"$(XMAS_MID)")

test_panel: test_panel.c panel.c panel.h smf.h
	$(HOSTCC) -std=c99 -Wall -Wextra -O2 -o $@ test_panel.c

test_smf: test_smf.c smf.c smf.h
	$(HOSTCC) -std=c99 -Wall -Wextra -O2 -o $@ test_smf.c smf.c

clean:
	rm -f $(TARGET) $(TARGET).elf ITOR.X ITOR.X.elf diagnostic/ITOR.X diagnostic/ITOR.X.elf itor test_smf test_panel

.PHONY: all test clean diagnostic diagnostic-dir
