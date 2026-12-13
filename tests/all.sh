#!/bin/bash
# Every check there is, one after the other, with each one's last line and what failed at the end.
#   tests/all.sh          the PC checks (some minutes)
#   ARM=1 tests/all.sh    also the picture check on the calculator's CPU under qemu (tests/check_arm.sh: slow)
# Needs the test games under $NES_ROMS (default ~/nspire/build/nes-testroms), which are not in the repository;
# the unit tests alone (tests/unit/run.sh) need none, nor does the USB drive's check (tests/drive.sh: it makes
# its own images, and needs mkfs.vfat, mtools, the Ndless SDK and qemu-arm).
set -u
cd "$(dirname "$0")/.."
failed=""
run() {   # run NAME COMMAND...: the command's last line; failed when it exits with an error
    local name=$1; shift
    local out
    out=$("$@" 2>&1); local rc=$?
    echo "$name: $(echo "$out" | tail -1)"
    [ $rc -ne 0 ] && { failed="$failed $name"; echo "$out" | tail -15 | sed 's/^/    /'; }
}
apu() { make -s -f tests/Makefile build/host/apu-test && build/host/apu-test && echo "apu-test: ok"; }
run unit        tests/unit/run.sh
run check       tests/check.sh
run state       tests/state.sh
run apu         apu
run cpu_diff    tests/cpu_diff.sh
run rowcache    tests/rowcache.sh
run mapper_fuzz tests/mapper_fuzz.sh
run loader_fuzz tests/loader_fuzz.sh
run fds_check   tests/fds_check.sh
run fds_diff    tests/fds_diff.sh
run fds_fuzz    tests/fds_fuzz.sh
run zip         tests/zip.sh
run menu        tests/menu/run.sh
run frontend    tests/frontend/run.sh
run drive       tests/drive.sh
[ "${ARM:-0}" = 1 ] && run check_arm tests/check_arm.sh
if [ -n "$failed" ]; then echo "all: FAILED:$failed"; exit 1; fi
echo "all: every check passed"
