#!/bin/bash
# Disk System games on the emulator's own BIOS (no BIOS file is used), with the test disks tests/fds/mkdisk.py
# makes from the programs in tests/fds/:
#   - every scene of tests/fds/scenes.txt: the hash of all its pictures and sound against tests/fds/golden.txt,
#     on the PC (with -V: every scanline also through each of NES_Video's ways into a frame buffer) and on the
#     calculator's CPU with the calculator build's CPU core under qemu-arm (the BIOS routines are called
#     through 6502 code and the stack: both CPU cores have to agree on it)
#   - the disk's save file: the test disk counts its runs in a file it writes; a second run with the first
#     one's save file has to show one more, and the .fds file itself must not change
#   - a state saved in the moving part of the test disk and loaded into a run that is somewhere else, with
#     another side in the drive and another disk content: pictures, side and disk have to be the saved run's
#   tests/fds_check.sh            compare        tests/fds_check.sh --update   rewrite golden.txt from this build
set -u
cd "$(dirname "$0")/.."
QEMU=${QEMU:-$HOME/nspire/build/tools/qemu-plugins/qemu-10.2.1/build/qemu-arm}
D=build/fds
make -s -f tests/Makefile build/host/nes-host || exit 1
python3 tests/fds/asm.py > /dev/null || { echo "fds_check: the assembler's own check failed"; exit 1; }
python3 tests/fds/mkdisk.py $D > /dev/null || exit 1
arm=1
command -v arm-none-eabi-g++ >/dev/null || . "$HOME/nspire/build/env.sh" 2>/dev/null
if command -v arm-none-eabi-g++ >/dev/null && [ -x "$QEMU" ]; then
    make -s -f tests/Makefile build/speed/nes-arm || exit 1
else
    arm=0
fi
trim() { echo "$1" | sed 's/^ *//; s/ *$//'; }
tmp=$(mktemp -d)
bad=0
while IFS='|' read -r name disk first last input opts; do
    name=$(trim "$name")
    case $name in ''|'#'*) continue ;; esac
    disk=$(trim "$disk"); last=$(trim "$last"); input=$(trim "$input"); opts=$(trim "$opts")
    (
        out=$(build/host/nes-host "$D/$disk" -f "$last" -i "$input" -s -V $opts 2>"$tmp/$name.err" | tail -2 | tr '\n' ' ')
        [ -s "$tmp/$name.err" ] && out="$out $(tr '\n' ' ' < "$tmp/$name.err")"
        echo "$name $out" > "$tmp/$name.pc"
    ) &
    if [ $arm = 1 ]; then
        (
            echo "$input" > "$tmp/$name.in"
            out=$("$QEMU" -cpu arm926 build/speed/nes-arm "$D/$disk" -f "$last" -i "@$tmp/$name.in" -s -V $opts 2>"$tmp/$name.aerr" | tail -2 | tr '\n' ' ')
            [ -s "$tmp/$name.aerr" ] && out="$out $(tr '\n' ' ' < "$tmp/$name.aerr")"
            echo "$name $out" > "$tmp/$name.arm"
        ) &
    fi
done < tests/fds/scenes.txt
wait
cat "$tmp"/*.pc | sed 's/ *$//' | sort > "$tmp/pc.txt"
if [ "${1:-}" = --update ]; then
    cp "$tmp/pc.txt" tests/fds/golden.txt
    echo "fds/golden.txt updated ($(wc -l < tests/fds/golden.txt) scenes)"
elif ! diff tests/fds/golden.txt "$tmp/pc.txt" > "$tmp/d.txt"; then
    echo "fds_check: the scenes are DIFFERENT"; cat "$tmp/d.txt"; bad=1
fi
if [ $arm = 1 ]; then
    cat "$tmp"/*.arm | sed 's/ *$//' | sort > "$tmp/arm.txt"
    if ! diff "$tmp/pc.txt" "$tmp/arm.txt" > "$tmp/d.txt"; then
        echo "fds_check: the calculator's CPU core gives other pictures"; cat "$tmp/d.txt"; bad=1
    fi
fi

# The save file: the first run writes it, the second shows one run more; the .fds file stays as it was
sum_before=$(sha1sum < $D/demo.fds)
rm -f "$tmp/demo.sav"
r1=$(build/host/nes-host $D/demo.fds -f 240 -C "$tmp/demo.sav" -p "$tmp/run1.ppm" | tail -2 | tr '\n' ' ')
[ -s "$tmp/demo.sav" ] || { echo "fds_check: the first run left no save file"; bad=1; }
r2=$(build/host/nes-host $D/demo.fds -f 240 -C "$tmp/demo.sav" -p "$tmp/run2.ppm" | tail -2 | tr '\n' ' ')
r3=$(build/host/nes-host $D/demo.fds -f 240 -C "$tmp/demo.sav" -p "$tmp/run3.ppm" | tail -2 | tr '\n' ' ')
[ "$(sha1sum < $D/demo.fds)" = "$sum_before" ] || { echo "fds_check: the .fds file was changed"; bad=1; }
if cmp -s "$tmp/run1.ppm" "$tmp/run2.ppm" || cmp -s "$tmp/run2.ppm" "$tmp/run3.ppm"; then
    echo "fds_check: a run with the save file of the run before shows the same count of runs"; bad=1
fi
# ( a save file of another disk, or a damaged one, is not taken: the run is a first run again )
cp "$tmp/demo.sav" "$tmp/cut.sav"; truncate -s -3 "$tmp/cut.sav"
build/host/nes-host $D/demo.fds -f 240 -C "$tmp/cut.sav" -p "$tmp/run4.ppm" > /dev/null
cmp -s "$tmp/run1.ppm" "$tmp/run4.ppm" || { echo "fds_check: a save file cut short was used"; bad=1; }
save_size=$(stat -c %s "$tmp/demo.sav" 2>/dev/null || echo 0)

# A state: saved at frame 400 of the moving part ( side B in the drive, the save file written once ), loaded
# at frame 400 of a run that never left side A and whose disk has the save of three runs
st="$tmp/demo.st"
a=$(build/host/nes-host $D/demo.fds -f 600 -i "60:T,70:-" -S "400:$st" -H 400 | tail -2 | tr '\n' ' ')
b=$(build/host/nes-host $D/demo.fds -f 600 -A -C "$tmp/demo.sav" -L "400:$st" -H 400 2>&1 | tail -2 | tr '\n' ' ')
c=$(build/host/nes-host $D/demo.fds -f 600 -A -C "$tmp/demo.sav" -H 400 | tail -2 | tr '\n' ' ')
a=$(echo "$a" | sed 's/changed [01]//'); b=$(echo "$b" | sed 's/changed [01]//'); c=$(echo "$c" | sed 's/changed [01]//')
if [ "$a" != "$b" ]; then echo "fds_check: state DIFFERENT: saved run '$a', loaded run '$b'"; bad=1; fi
if [ "$a" = "$c" ]; then echo "fds_check: the state test shows nothing: the run without the load is the same"; bad=1; fi
state_size=$(stat -c %s "$st" 2>/dev/null || echo 0)
head -c $(( state_size - 60 )) "$st" > "$tmp/cut.st"
if build/host/nes-host $D/demo.fds -f 402 -L "400:$tmp/cut.st" > /dev/null 2>&1; then echo "fds_check: a state cut short was loaded"; bad=1; fi
if build/host/nes-host $D/boot.fds -f 402 -L "400:$st" > /dev/null 2>&1; then echo "fds_check: another disk's state was loaded"; bad=1; fi

n=$(wc -l < "$tmp/pc.txt")
rm -rf "$tmp"
[ "${1:-}" = --update ] && exit 0
cores="PC"; [ $arm = 1 ] && cores="PC and ARM"
[ $bad = 0 ] && echo "fds_check: all $n scenes match ($cores), save file ($save_size bytes) and state ($state_size bytes) ok" || { echo "fds_check: FAILED"; exit 1; }
