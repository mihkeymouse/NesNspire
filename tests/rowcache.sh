#!/bin/bash
# The background row cache against the renderer without it: every .nes file in $NES_ROMS (default
# ~/nspire/build/nes-testroms) with random input, the hash of every single picture compared.
#   tests/rowcache.sh [frames] [seeds]        default 9000 frames, seeds "1 2"
set -u
cd "$(dirname "$0")/.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
frames=${1:-9000}; seeds=${2:-1 2}
make -s -f tests/Makefile build/host/nes-host build/norow/nes-host || exit 1
out=$(mktemp -d)
n=0; pids=
for rom in "$ROMS"/*.nes; do
    base=$(basename "$rom" .nes)
    for seed in $seeds; do
        (
            build/host/nes-host "$rom" -f "$frames" -r "$seed" -E > "$out/$base-$seed.with" 2>&1
            build/norow/nes-host "$rom" -f "$frames" -r "$seed" -E > "$out/$base-$seed.without" 2>&1
            if ! cmp -s "$out/$base-$seed.with" "$out/$base-$seed.without"; then
                echo "$base seed $seed: differs first at: $(diff "$out/$base-$seed.with" "$out/$base-$seed.without" | sed -n 2p | cut -c1-80)"
                echo x >> "$out/failed"
            fi
            [ "$(wc -l < "$out/$base-$seed.with")" -ge "$((frames / 2))" ] || { echo "$base seed $seed: only $(wc -l < "$out/$base-$seed.with") lines of output"; echo x >> "$out/failed"; }
        ) &
        n=$((n + 1)); [ $((n % 8)) = 0 ] && wait
    done
done
wait
fails=0; [ -f "$out/failed" ] && fails=$(wc -l < "$out/failed")
echo "rowcache: $n runs of $frames frames, $fails differing"
rm -rf "$out"
[ "$fails" = 0 ]
