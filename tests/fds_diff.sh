#!/bin/bash
# The emulator's own Disk System BIOS against a real one, where there is one to compare with:
#   - build/host/fds-diff: every routine from the same random machine states on both (tests/fds_diff.cpp says
#     what is compared, tests/fds/cases.h has the calls), SEEDS states a case (default 200)
#   - the test disk (tests/fds/demo.s) run on both to its standing screen: the same picture, pixel for pixel
# The real BIOS is no part of this repository and is never built into anything: $FDS_BIOS names its file (the
# 8192 bytes at $E000). Without the file this check is skipped; tests/unit/fds_bios_test.cpp then still holds
# the emulator's routines to results that were written down from it.
#   tests/fds_diff.sh            FDS_BIOS=/path/to/disksys.rom tests/fds_diff.sh
set -u
cd "$(dirname "$0")/.."
BIOS=${FDS_BIOS:-}
if [ -z "$BIOS" ]; then
    echo "fds_diff: skipped (FDS_BIOS is not set: it names the real BIOS file to compare with)"
    exit 0
fi
if [ ! -f "$BIOS" ]; then
    echo "fds_diff: skipped (FDS_BIOS=$BIOS: no such file)"
    exit 0
fi
if [ "$(stat -c %s "$BIOS")" != 8192 ]; then echo "fds_diff: $BIOS is not a BIOS' 8K"; exit 1; fi
make -s -f tests/Makefile build/host/fds-diff build/host/nes-host || exit 1
D=build/fds
out=$(build/host/fds-diff "$BIOS" -n "${SEEDS:-200}"); rc=$?
if [ $rc -ne 0 ]; then echo "$out" | tail -60; echo "fds_diff: FAILED"; exit 1; fi
# The test disk on both: for the real BIOS with the text it wants in the disk's first file (taken from the
# BIOS file itself, into build/ only), and the side changed by hand, as its user would
python3 tests/fds/mkdisk.py $D > /dev/null && python3 tests/fds/mkdisk.py $D/ref --bios "$BIOS" > /dev/null || exit 1
build/host/nes-host $D/ref/demo.fds -B "$BIOS" -f 3000 -A -D 1500:1 -p $D/ref/demo.ppm > $D/ref/demo.txt 2>&1 || { echo "fds_diff: the test disk did not run on the real BIOS"; cat $D/ref/demo.txt; exit 1; }
build/host/nes-host $D/demo.fds -f 1500 -A -D 300:1 -p $D/demo-hand.ppm > /dev/null || exit 1
build/host/nes-host $D/demo.fds -f 1500 -p $D/demo-auto.ppm > /dev/null || exit 1
if ! cmp -s $D/ref/demo.ppm $D/demo-hand.ppm || ! cmp -s $D/ref/demo.ppm $D/demo-auto.ppm; then
    echo "fds_diff: the test disk's screen is not the same with the real BIOS ($D/ref/demo.ppm, $D/demo-hand.ppm, $D/demo-auto.ppm)"
    exit 1
fi
echo "$(echo "$out" | tail -1); the test disk's screen is the same with both"
