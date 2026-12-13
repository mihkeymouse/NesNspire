#!/bin/bash
# The CPU core of the ARM builds (src/K6502_arm.S) against the C++ one (src/K6502.cpp), in lockstep on random
# programs: see tests/cpu_diff.cpp. Under qemu-arm, one run per seed, all at once.
#   tests/cpu_diff.sh [STEPS a seed (default 1000000)] [SEEDS (default 12)]
set -u
cd "$(dirname "$0")/.."
QEMU=${QEMU:-$HOME/nspire/build/tools/qemu-plugins/qemu-10.2.1/build/qemu-arm}
STEPS=${1:-1000000}
SEEDS=${2:-12}
command -v arm-none-eabi-g++ >/dev/null || . "$HOME/nspire/build/env.sh"
make -s -f tests/Makefile build/cpudiff/cpu-diff || exit 1
T=$(mktemp -d)
for s in $(seq 1 "$SEEDS"); do
    "$QEMU" -cpu arm926 build/cpudiff/cpu-diff -n "$STEPS" -s "$s" > "$T/$s" 2>&1 &
done
wait
bad=0; steps=0; clocks=0; far=0; ops=256
for s in $(seq 1 "$SEEDS"); do
    if grep -q 'no difference$' "$T/$s"; then
        set -- $(sed 's/[^0-9 ]//g' "$T/$s")     # seed, steps, clocks, far calls, opcodes, 256
        steps=$(( steps + $2 )); clocks=$(( clocks + $3 )); far=$(( far + $4 )); [ "$5" -lt $ops ] && ops=$5
    else
        bad=1; echo "seed $s:"; cat "$T/$s"
    fi
done
rm -rf "$T"
[ $bad = 0 ] || { echo "cpu_diff: FAILED"; exit 1; }
echo "cpu_diff: $SEEDS seeds, $steps steps, $clocks clocks, $far far reads and writes, $ops of 256 opcodes also run alone in every seed: no difference"
