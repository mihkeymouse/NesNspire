#!/bin/bash
# How many ARM instructions (and modelled ARM926 cycles) a frame takes, per scene:
#   tests/speed.sh LABEL [BASELINE.txt]      all of tests/scenes.txt at once, table kept in build/speed/LABEL.txt
#                                            (fps: with no speed limit; speedup: against BASELINE.txt at 132 MHz)
#   SCENE=name FUNCS=25 tests/speed.sh LABEL  one scene, with its busiest functions
#   SOUND=1 ...                                with the sound chip on
# The harness is tests/host_main.cpp + the core built for the calculator's CPU with the calculator
# build's flags, run under qemu-arm with tools/calc_speed/arm926.c (instruction counts are exact;
# the cycles are a cache model's: ms at 396 MHz is a CX II, at 132 MHz an older CX, both estimates;
# worst@132: the ms of the slowest frame at 132 MHz).
set -u
cd "$(dirname "$0")/.."
LABEL=${1:-run}
BASE=${2:-}
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
QEMU=${QEMU:-$HOME/nspire/build/tools/qemu-plugins/qemu-10.2.1/build/qemu-arm}
QEMU_INCLUDE=${QEMU_INCLUDE:-$(dirname "$(dirname "$QEMU")")/include/qemu}
B=build/speed
FUNCS=${FUNCS:-0}
SOUND=${SOUND:-0}
# SCENES=file: another list of scenes (tests/scenes-long.txt: 3000 frames of each game, random buttons after
# the scene's own); RANDOM_SEED=n: random buttons once a scene's input is over
SCENES=${SCENES:-tests/scenes.txt}
RANDOM_SEED=${RANDOM_SEED:-}
command -v arm-none-eabi-g++ >/dev/null || . "$HOME/nspire/build/env.sh"
mkdir -p "$B"
make -s -f tests/Makefile "$B/nes-arm" || exit 1
PLUGIN=$B/arm926.so
if [ ! -e "$PLUGIN" ] || [ tools/calc_speed/arm926.c -nt "$PLUGIN" ]; then
    gcc -O2 -shared -fPIC -I"$QEMU_INCLUDE" $(pkg-config --cflags glib-2.0) tools/calc_speed/arm926.c \
        -o "$PLUGIN" $(pkg-config --libs glib-2.0) || exit 1
fi
MARK=$(arm-none-eabi-nm "$B/nes-arm" | awk '/ timing_frame_mark$/ {print $1}')
arm-none-eabi-nm -n -C "$B/nes-arm" > "$B/symbols.txt"
trim() { echo "$1" | sed 's/^ *//; s/ *$//'; }
start_scene() {
    local name=$1 rom=$2 first=$3 last=$4 input=$5
    ln -sfn "$(realpath "$ROMS/$rom")" "$B/rom-$name"
    local snd=""; [ "$SOUND" = 1 ] && snd="-s"
    echo "$input" > "$B/in-$name"   # as a file: the harness's command line is short
    for mhz in 396 132; do
        # memory timings fitted on the calculators (PocketSNES tools/calc_speed/calibrate.py; gpSP's CX preset)
        local fill=118 write=6 word=6 wb=60
        [ $mhz = 132 ] && { fill=60; write=3; word=3; wb=24; }
        "$QEMU" -cpu arm926 -plugin "$PLUGIN,mark=$MARK,out=$B/$name.$mhz.out,fill=$fill,write=$write,word=$word,writeback=$wb" \
            "$B/nes-arm" "$B/rom-$name" -f "$last" -m "$first" -i "@$B/in-$name" -n -P ${PRESENT:-3} -k ${SKIP:-0} $snd ${RANDOM_SEED:+-r $RANDOM_SEED} > "$B/$name.$mhz.log" 2>&1 &
    done
}
report_scene() {
    local name=$1
    python3 - "$B/$name" "$B/symbols.txt" "$name" "$FUNCS" "$BASE" <<'PY'
import sys, bisect, collections
stem, symfile, name, funcs, base = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5]
def load(mhz):
    lines = open('%s.%d.out' % (stem, mhz)).read().split('\n')
    row = {l.split()[0]: l.split()[1:] for l in lines[:lines.index('pcs')] if l.strip()}
    return lines, [int(x) for x in row['frames']], [int(x) for x in row['frame_insns']]
try:
    lines, cyc396, insns = load(396)
    _, cyc132, _ = load(132)
except Exception as e:
    print('%-12s FAILED (%s; see %s.*.log)' % (name, e, stem)); sys.exit(0)
n = len(insns)
avg = sum(insns) / n
worst = max(insns)
ms396 = sum(cyc396) / n / 396e3
ms132 = sum(cyc132) / n / 132e3
delta = ''
if base:
    try:
        for l in open(base):
            p = l.split()
            if p and p[0] == name:
                delta = '%.2fx' % (float(p[4]) / ms132)
    except (OSError, ValueError):
        pass
worst132 = max(cyc132) / 132e3
print('%-12s %9.0f %9d %8.2f %8.2f %7.1f %7.1f %9.2f  %s' % (name, avg, worst, ms396, ms132, 1000 / ms396, 1000 / ms132, worst132, delta))
if funcs:
    syms = []
    for l in open(symfile):
        p = l.rstrip('\n').split(' ', 2)
        if len(p) == 3 and p[1] in 'tTwW':
            syms.append((int(p[0], 16), p[2]))
    syms.sort(); addrs = [a for a, _ in syms]
    by = collections.Counter(); cy = collections.Counter()
    for l in lines[lines.index('pcs') + 1:]:
        if l.strip():
            pc, c, k = l.split()
            i = bisect.bisect_right(addrs, int(pc, 16)) - 1
            nm = syms[i][1] if i >= 0 else '?'
            by[nm] += int(c); cy[nm] += int(k)
    for nm, c in by.most_common(funcs):
        print('    %9.0f insns %7.3f ms@396  %s' % (c / n, cy[nm] / n / 396e3, nm[:70]))
PY
}
names=()
while IFS='|' read -r name rom first last input; do
    name=$(trim "$name")
    case $name in ''|'#'*) continue ;; esac
    [ -n "${SCENE:-}" ] && [ "$SCENE" != "$name" ] && continue
    names+=("$name")
    start_scene "$name" "$(trim "$rom")" "$(trim "$first")" "$(trim "$last")" "$(trim "$input")"
done < "$SCENES"
wait
{
    printf '%-12s %9s %9s %8s %8s %7s %7s %9s  %s\n' scene insns/fr worst ms@396 ms@132 fps@396 fps@132 worst@132 speedup@132
    for name in "${names[@]}"; do report_scene "$name"; done
} | tee "$B/$LABEL.txt"
