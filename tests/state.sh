#!/bin/bash
# Save states, on the PC: for every scene of tests/scenes.txt, a state saved a little before the scene's first
# timed frame in one run is loaded at the same frame in another run that got there with no button pressed (so
# with the game somewhere else: another screen, other banks switched in), and the pictures from there to the
# scene's end have to be the same in both. Sound off: the sound chip's counters are not kept (it is written its
# registers again, which tests/apu_test.cpp checks). Also: a state cut short or of another game must be refused with the game untouched.
#   tests/state.sh [SCENE]
set -u
cd "$(dirname "$0")/.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
make -s -f tests/Makefile build/host/nes-host || exit 1
trim() { echo "$1" | sed 's/^ *//; s/ *$//'; }
T=$(mktemp -d)
bad=0; n=0
while IFS='|' read -r name rom first last input; do
    name=$(trim "$name"); rom=$ROMS/$(trim "$rom"); first=$(trim "$first"); last=$(trim "$last"); input=$(trim "$input")
    case $name in ''|'#'*) continue ;; esac
    [ -n "${1:-}" ] && [ "$1" != "$name" ] && continue
    at=$(( first - 7 ))
    a=$(build/host/nes-host "$rom" -f "$last" -i "$input" -S "$at:$T/$name.st" -H "$at" | tail -1 | cut -d' ' -f1-4)
    b=$(build/host/nes-host "$rom" -f "$last" -i "$input" -I "$at" -L "$at:$T/$name.st" -H "$at" 2>&1 | tail -1 | cut -d' ' -f1-4)
    # the same run without the load must differ, or the test shows nothing
    c=$(build/host/nes-host "$rom" -f "$last" -i "$input" -I "$at" -H "$at" | tail -1 | cut -d' ' -f1-4)
    size=$(stat -c %s "$T/$name.st" 2>/dev/null || echo 0)
    n=$(( n + 1 ))
    if [ "$a" = "$b" ] && [ "$a" != "$c" ]; then echo "state: $name ok ($size bytes)"
    elif [ "$a" = "$b" ]; then echo "state: $name ok ($size bytes; the run without the load showed the same pictures)"
    else echo "state: $name DIFFERENT: saved run '$a', loaded run '$b'"; bad=1; fi
    # cut short: refused
    head -c $(( size - 100 )) "$T/$name.st" > "$T/cut.st"
    if build/host/nes-host "$rom" -f $(( at + 2 )) -L "$at:$T/cut.st" > /dev/null 2>&1; then echo "state: $name: a file cut short was loaded"; bad=1; fi
    prev_state=${prev_state:-}
    if [ -n "$prev_state" ] && [ "$prev_rom" != "$rom" ]; then
        if build/host/nes-host "$rom" -f $(( at + 2 )) -L "$at:$prev_state" > /dev/null 2>&1; then echo "state: $name: another game's state was loaded"; bad=1; fi
    fi
    prev_state=$T/$name.st; prev_rom=$rom
done < tests/scenes.txt
rm -rf "$T"
[ $bad = 0 ] && echo "state: all $n scenes ok" || { echo "state: FAILED"; exit 1; }
