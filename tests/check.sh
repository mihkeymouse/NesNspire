#!/bin/bash
# Runs every scene of tests/scenes.txt on the PC (to 600 frames past its end, sound on) and compares the
# hash of all pictures and of all sound with tests/golden.txt (made from v1.1's core); every scanline also goes
# through each of NES_Video's ways into a frame buffer and is compared with the same made a pixel at a time (-V):
#   tests/check.sh            compare     tests/check.sh --update   rewrite golden.txt from this build
# A core change that is only faster leaves every hash as it was.
set -u
cd "$(dirname "$0")/.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
make -s -f tests/Makefile build/host/nes-host || exit 1
trim() { echo "$1" | sed 's/^ *//; s/ *$//'; }
tmp=$(mktemp)
while IFS='|' read -r name rom first last input; do
    name=$(trim "$name")
    case $name in ''|'#'*) continue ;; esac
    (
        out=$(build/host/nes-host "$ROMS/$(trim "$rom")" -f $(( $(trim "$last") + 600 )) -i "$(trim "$input")" -s -V 2>"$tmp.$name.err" | tail -1)
        [ -s "$tmp.$name.err" ] && out="$out $(tr '\n' ' ' < "$tmp.$name.err")"
        echo "$name $out"
    ) >> "$tmp" &
done < tests/scenes.txt
wait
sort "$tmp" > "$tmp.s"
if [ "${1:-}" = --update ]; then
    cp "$tmp.s" tests/golden.txt; echo "golden.txt updated ($(wc -l < tests/golden.txt) scenes)"
else
    if diff <(sort tests/golden.txt) "$tmp.s" > "$tmp.d"; then echo "check: all $(wc -l < "$tmp.s") scenes match"; else echo "check: DIFFERENT"; cat "$tmp.d"; rm -f "$tmp"*; exit 1; fi
fi
rm -f "$tmp"*
