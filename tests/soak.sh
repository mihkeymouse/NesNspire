#!/bin/bash
# Long unattended runs under the sanitizers: every .nes file in $NES_ROMS (default ~/nspire/build/nes-testroms)
# with random input, several seeds, sound chip on and off, plus every scene of tests/scenes.txt. Prints one line
# per run that ended in a sanitizer report or a signal, and a total.
#   tests/soak.sh [frames] [seeds]        default 15000 frames (about 4 minutes of game time), seeds "1 2 3"
set -u
cd "$(dirname "$0")/.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
frames=${1:-15000}; seeds=${2:-1 2 3}
make -s -f tests/Makefile build/asan/nes-host || exit 1
out=$(mktemp -d)
n=0
run() {     # name, then nes-host's arguments
    name=$1; shift
    build/asan/nes-host "$@" > "$out/$name.txt" 2>&1
    rc=$?
    if [ $rc -gt 1 ] || grep -q -E 'runtime error|Sanitizer' "$out/$name.txt"; then
        echo "$name: exit $rc: $(grep -m1 -E 'runtime error|ERROR: AddressSanitizer' "$out/$name.txt" | cut -c1-200)"
        grep -m3 -E '^ +#[0-9]+ ' "$out/$name.txt" | cut -c1-160
        echo "$name" >> "$out/failed"
    fi
}
throttle() { n=$((n + 1)); [ $((n % 6)) = 0 ] && wait; }
for rom in "$ROMS"/*.nes; do
    base=$(basename "$rom" .nes)
    for seed in $seeds; do
        run "$base-r$seed-sound" "$rom" -f "$frames" -r "$seed" -s & throttle
        run "$base-r$seed-mute" "$rom" -f "$frames" -r "$((seed + 100))" & throttle
    done
done
trim() { echo "$1" | sed 's/^ *//; s/ *$//'; }
while IFS='|' read -r name rom first last input; do
    name=$(trim "$name")
    case $name in ''|'#'*) continue ;; esac
    run "scene-$name" "$ROMS/$(trim "$rom")" -f $(( $(trim "$last") + 600 )) -i "$(trim "$input")" -s & throttle
    run "scene-$name-then-random" "$ROMS/$(trim "$rom")" -f $(( $(trim "$last") + 6000 )) -i "$(trim "$input")" -r 9 & throttle
done < tests/scenes.txt
wait
fails=0; [ -f "$out/failed" ] && fails=$(wc -l < "$out/failed")
echo "soak: $n runs of up to $frames frames, $fails failing"
rm -rf "$out"
[ "$fails" = 0 ]
