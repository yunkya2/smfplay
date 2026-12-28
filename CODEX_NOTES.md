# Portable SMF parser

The caller can free the input after smf_parse returns. Keep the returned
array in place because channel data points to inline_data. SysEx bytes
follow the array in the same allocation. Release it once with smf_free.

The parser expects consecutive MTrk chunks with a final End of Track
in each. Duration includes trailing silence. F0 prefixes the stored
payload and F7 emits only its payload, preserving split packet timing.
The first track name is copied as up to 63 raw bytes without transcoding.

Temporary records retain file order for ties and include meta events to
bound each time step. Sorting by tick puts tempo changes on a shared
timeline. PPQ starts at 500000 us per quarter. Integer conversion carries
the fractional remainder across tempo changes. SMPTE uses a fixed rate
with 30000/1001 fps for -29. A second sort runs only when rounding to
microseconds would otherwise violate file order.

## Verification

Run from this directory with binaries outside the source tree.

```sh
gcc -std=c99 -Wall -Wextra -O2 -o /tmp/test_smf test_smf.c smf.c
/tmp/test_smf ~/workspace/proactivity/sc88-xmas/XMAS88.MID
../elf2x68k/m68k-xelf/bin/m68k-xelf-gcc -std=c99 -Wall -Wextra -fsyntax-only smf.c test_smf.c
```

Synthetic assertions passed and both compilers reported no warnings.
XMAS88.MID produced format 0, one track, 480 PPQ, 1674 events and
52896800 us. The initial tempo payload 0A E6 60 encodes 714336 us per
quarter (83.994 BPM). The first event at zero was GS Reset
`F0 41 10 42 12 40 00 7F 00 41 F7`.

Host AddressSanitizer and UndefinedBehaviorSanitizer checks passed with
leak detection disabled because LeakSanitizer could not inspect /proc.
The cross-check covers syntax only. No hardware playback was tested.
