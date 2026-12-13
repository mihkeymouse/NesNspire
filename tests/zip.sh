#!/bin/bash
# Games in zip files, on real files: src/ndless/rom_source.c and rom_zip.c with tests/zip_fuzz.c's main, built
# with the sanitizers. (The zip reader's table of cases is the unit test tests/unit/zip_test.c.) Here:
#  - every downloaded zip under $NES_ROMS/zips gives the image `unzip -p` gives, and its first bytes alone;
#  - spoiled copies of three zips (a downloaded one; a stored game with a note at the zip's end; a folder, a
#    text and the game deflated as hard as zlib can), thousands of each: every one is refused with a message
#    or gives the game itself, with no sanitizer report, no piece of memory bigger than a game can be asked for
#    (the sanitizer refuses one over 9 MB, and the reader would then say so), and nothing left allocated.
#   tests/zip.sh               ROUNDS=300000 tests/zip.sh spoils that many of each (10000 without)
#   ARM=1 tests/zip.sh         then the same, a tenth of the rounds, with the calculator build's own objects of
#                              the reader and of zlib (the top Makefile's) on the calculator's CPU under qemu-arm:
#                              the code NesNspire.tns has, but for the files, which are the PC's here; and the
#                              unit test's table of cases (tests/unit/zip_test.c) with that zlib
# What a failing run was reading stays in build/zip/work.
set -u
cd "$(dirname "$0")/.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
ROUNDS=${ROUNDS:-10000}
B=build/zip
W=$B/work   # (short names: the ARM program's command line is)
mkdir -p $W
gcc -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -Wall \
    -Isrc/ndless -o $B/zip-fuzz tests/zip_fuzz.c src/ndless/rom_source.c src/ndless/rom_zip.c -lz || exit 1

# The three zips to spoil, and the game each holds
first=$(ls "$ROMS"/zips/*.zip 2>/dev/null | head -1)
[ -n "$first" ] && cp "$first" $W/downloaded.zip && unzip -p "$first" '*.nes' > $W/downloaded.nes
python3 - "$ROMS/smb.nes" $W <<'PY' || exit 1
import sys, zipfile
game = open(sys.argv[1], 'rb').read(); out = sys.argv[2]
open(out + '/game.nes', 'wb').write(game)
with zipfile.ZipFile(out + '/stored.zip', 'w', zipfile.ZIP_STORED) as z:
    z.writestr('Game (World).nes', game)
    z.comment = b'A note at the end of the zip, as some sites add.'
with zipfile.ZipFile(out + '/folder.zip', 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    z.writestr('Game (World)/', b'')
    z.writestr('Game (World)/Read me.txt', b'Downloaded.\r\n' * 20)
    z.writestr('Game (World)/Game (World).nes', game)
    z.writestr('Game (World)/zz.txt', b'The end.')
PY

bad=0; summary=""
# check LABEL ROUNDS PROGRAM...: the downloaded zips against unzip, then the spoiled ones
check() {
    local label=$1 rounds=$2; shift 2
    local zips=0 spoiled=0 seed=1 failing=0
    for z in "$ROMS"/zips/*.zip; do
        [ -e "$z" ] || continue
        zips=$((zips + 1))
        cp "$z" $W/z.zip
        unzip -p "$z" '*.nes' > $W/unzip.nes
        if ! "$@" unpack $W/z.zip $W/ours.nes > $W/out.txt 2>&1 || ! cmp -s $W/unzip.nes $W/ours.nes; then
            failing=$((failing + 1)); echo "$label: $(basename "$z"): not what unzip gives: $(head -1 $W/out.txt | cut -c1-200)"
        fi
    done
    [ $zips = 0 ] && { echo "$label: no zips under $ROMS/zips"; failing=$((failing + 1)); }
    for pair in downloaded:downloaded stored:game folder:game; do
        local zip=$W/${pair%%:*}.zip game=$W/${pair##*:}.nes
        [ -e $zip ] || continue
        timeout 1800 "$@" damage $zip $game $rounds $seed $W/w.zip.tns > $W/out.txt 2>&1
        local rc=$?; seed=$((seed + 1)); spoiled=$((spoiled + rounds))
        if [ $rc != 0 ] || grep -q -E 'runtime error|Sanitizer' $W/out.txt; then
            failing=$((failing + 1)); cp $W/w.zip.tns $W/$label-$(basename $zip)-stopped-at.zip.tns
            echo "$label: $(basename $zip): exit $rc:"; grep -m3 -E 'runtime error|ERROR: |round|wrong' $W/out.txt | cut -c1-200
        else
            echo "$label: $(basename $zip): $(tail -1 $W/out.txt)"
        fi
    done
    summary="$summary $label: $zips downloaded zips unpacked as unzip does, $spoiled spoiled zips read;"
    bad=$((bad + failing))
}
check pc $ROUNDS env ASAN_OPTIONS=max_allocation_size_mb=9:allocator_may_return_null=1 $B/zip-fuzz

if [ "${ARM:-0}" = 1 ]; then
    QEMU=${QEMU:-$HOME/nspire/build/tools/qemu-plugins/qemu-10.2.1/build/qemu-arm}
    command -v arm-none-eabi-gcc >/dev/null || . "$HOME/nspire/build/env.sh"
    # the objects the program is linked from: the top Makefile says which zlib ones there are and makes them
    zlib=$(make -s --eval='print-zlib-objs: ; @echo $(ZLIB_OBJS)' print-zlib-objs | grep -o 'build/zlib/[^ ]*' | tr '\n' ' ')
    make -s src/ndless/rom_source.o src/ndless/rom_zip.o $zlib || exit 1
    arm-none-eabi-gcc -marm -march=armv5te -O2 -fno-builtin -c tests/newlib_shim.c -o $B/newlib_shim.o || exit 1
    # (the SDK's libz.a last: what is linked when the SDK has no zlib sources, nothing of it otherwise)
    arm-none-eabi-gcc -marm -march=armv5te -O2 -Wall -Isrc/ndless -specs=rdimon.specs -Wl,--gc-sections -o $B/zip-arm \
        tests/zip_fuzz.c src/ndless/rom_source.o src/ndless/rom_zip.o $zlib $B/newlib_shim.o \
        -L"$(nspire-tools path)lib" -lz || exit 1
    check arm $((ROUNDS / 10)) "$QEMU" -cpu arm926 $B/zip-arm
    # the unit test's cases against the same zlib (the SDK's libz.a gives the test the deflate it makes its
    # zips with)
    arm-none-eabi-gcc -marm -march=armv5te -Os -std=gnu99 -Wall -Isrc/ndless -Itests/unit -I"$(nspire-tools path)include" \
        -specs=rdimon.specs -Wl,--gc-sections -o $B/zip-test-arm tests/unit/zip_test.c $zlib $B/newlib_shim.o \
        -L"$(nspire-tools path)lib" -lz || exit 1
    if out=$(timeout 600 "$QEMU" -cpu arm926 $B/zip-test-arm 2>&1); then
        summary="$summary arm: the unit test's $out;"
    else
        bad=$((bad + 1)); echo "arm: tests/unit/zip_test.c:"; echo "$out" | head -8
    fi
fi
echo "zip:$summary $bad failing"
[ $bad = 0 ]
