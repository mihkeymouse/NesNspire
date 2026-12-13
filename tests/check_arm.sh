#!/bin/bash
# tests/check.sh's comparison with tests/golden.txt for the ARM harness (build/speed/nes-arm: the calculator's
# CPU and the calculator build's CPU core, src/K6502_arm.S) under plain qemu-arm: every scene of
# tests/scenes.txt to 600 frames past its end, sound on, the hash of all pictures and of all sound.
#   tests/check_arm.sh            the assembler core
#   tests/check_arm.sh c          the same harness with the C++ core (build/speed/nes-arm-c)
set -u
cd "$(dirname "$0")/.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
QEMU=${QEMU:-$HOME/nspire/build/tools/qemu-plugins/qemu-10.2.1/build/qemu-arm}
B=build/speed
BIN=$B/nes-arm
[ "${1:-}" = c ] && BIN=$B/nes-arm-c
command -v arm-none-eabi-g++ >/dev/null || . "$HOME/nspire/build/env.sh"
make -s -f tests/Makefile "$BIN" || exit 1
trim() { echo "$1" | sed 's/^ *//; s/ *$//'; }
tmp=$(mktemp)
while IFS='|' read -r name rom first last input; do
    name=$(trim "$name")
    case $name in ''|'#'*) continue ;; esac
    ln -sfn "$(realpath "$ROMS/$(trim "$rom")")" "$B/rom-$name"
    trim "$input" > "$B/in-$name"   # as a file: the harness's command line is short
    (
        out=$("$QEMU" -cpu arm926 "$BIN" "$B/rom-$name" -f $(( $(trim "$last") + 600 )) -i "@$B/in-$name" -s -V 2>"$tmp.$name.err" | tail -1)
        [ -s "$tmp.$name.err" ] && out="$out $(tr '\n' ' ' < "$tmp.$name.err")"
        echo "$name $out"
    ) >> "$tmp" &
done < tests/scenes.txt
wait
sort "$tmp" > "$tmp.s"
if diff <(sort tests/golden.txt) "$tmp.s" > "$tmp.d"; then echo "check_arm: all $(wc -l < "$tmp.s") scenes match ($BIN)"; else echo "check_arm: DIFFERENT ($BIN)"; cat "$tmp.d"; rm -f "$tmp"*; exit 1; fi
rm -f "$tmp"*
