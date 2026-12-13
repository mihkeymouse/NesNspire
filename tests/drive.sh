#!/bin/bash
# The USB flash drive's code on the PC, below the frontend's list (tests/frontend/run.sh plays the list on a
# pretend drive; tests/unit/drive_*_test.c has NesNspire's own rules over a drive made of memory). Three parts:
#  1. gpSP's test of its wrapper around the library's OS layer (tests/drive/drive_os_tests.c: gpSP's
#     tests/host/drive_os_tests.c, a plain copy) on the vendored src/ndless/dev/nspire_drive_os.c: the OS never
#     gets an error from an attach after its match said yes.
#  2. A game's way from the drive into memory with everything real below the frontend (tests/drive/stack_test.c:
#     rom_source.c, drive_list.c, dev/dev_drive.c, gpSP's nspire_drive.c, the library and its FatFs) on FAT16,
#     FAT32 and exFAT images made here: every folder listed and every game read and compared with the PC's files,
#     the drive pulled out in a read and in a folder, plugged in again, nothing written (the image's sum).
#     Then the calculator build's own objects of that code (the top Makefile's: what is in NesNspire.tns) linked
#     with the pretend drive and run under qemu's ARM926 on the same images (tests/drive/arm_test.c): the
#     calculator's C library is where the drive's stream is a newlib fopencookie stream.
#  3. The library's own tests (third_party/nspire-usbms/tests/run.sh, as it is) on a copy of the vendored tree
#     in build/drive/lib: FAT16, FAT32 with 512- and 4096-byte sectors and exFAT, written drives through fsck, its
#     OS layer on the PC and under qemu's ARM926, its calculator demo's build.
#   tests/drive.sh            all three (about two minutes)
#   tests/drive.sh quick      parts 1 and 2 (20 seconds)
#   EXFAT_MOUNT=1 tests/drive.sh   part 3 may use sudo: the library's tests/make_images.sh fills one of its exFAT
#                             images through a loop mount when `sudo -n` works; without this it is kept from sudo
#                             and skips that image (its other exFAT image, which the driver itself fills, stays)
# Needs mkfs.vfat and mtools; mkfs.exfat for the exFAT image of part 2 (without it: said, and left out); the
# Ndless SDK and qemu-arm as tests/check_arm.sh. The games here are made-up bytes.
# The last line is "drive: all passed ..." or says which part failed (exit 1).
set -u
cd "$(dirname "$0")/.."
B=build/drive
U=third_party/nspire-usbms
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
mkdir -p $B
failed=""

# ---- 1. gpSP's attach test (its tests/host/Makefile's line) ----
if gcc -O1 -g -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare $SAN -DUSBMS_OS_TEST \
       -I$U -Ithird_party/nspire-usbshim tests/drive/drive_os_tests.c src/ndless/dev/nspire_drive_os.c \
       -o $B/drive_os_tests && $B/drive_os_tests > $B/os.out 2>&1; then
    echo "drive: $(tail -1 $B/os.out)"
else
    echo "drive: gpSP's attach test FAILED"; tail -15 $B/os.out 2>/dev/null; failed="$failed attach"
fi

# ---- 2. the stack on images ----
F=$B/files
rm -rf $F $B/*.img
mkdir -p $F
python3 -I - "$F" <<'PY'
import os, random, sys
root = sys.argv[1]
def put(rel, n, seed):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write((b"NES\x1a" + random.Random(seed).randbytes(max(n - 4, 0)))[:n])
put("top.nes", 24592, 1)
put("README.txt", 100, 2)
put("NES/Zelda (USA).nes", 131088, 3)
put("NES/Mario.nes.tns", 40976, 4)                       # named as on the calculator
put("NES/Crème brûlée.nes", 24592, 5)                    # letters outside ASCII
put("NES/ゼルダの伝説.nes", 65552, 6)
put("NES/" + "L" * 200 + ".nes", 16400, 7)               # a long name
put("NES/UPPER.NES", 16400, 8)
put("NES/notes.txt", 10, 9)                              # not games
put("NES/Mario.nes.srm", 8192, 10)
put("NES/Mario.nes.st1.tns", 3000, 11)
put("NES/empty.nes", 0, 12)
put("NES/A-M/Deep/Deeper/Kirby.nes", 786448, 13)
put("NES/A-M/Deep/Deeper/" + "P" * 240 + ".nes", 100, 14)   # its path is longer than a path of the frontend's
# a game in a zip, as downloaded (no .tns): read as the game inside it; the game's own bytes lie beside the zip
# for the comparison (X.zip.content, which is no game and is not listed)
import zipfile
def put_zip(rel, inner, n, seed):
    body = random.Random(seed).randbytes(n // 8) * 8
    image = (b"NES\x1a" + body)[:n]
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with zipfile.ZipFile(p, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("Read me.txt", "downloaded")
        z.writestr(inner, image)
    with open(p + ".content", "wb") as f:
        f.write(image)
put_zip("NES/Zipped (USA).zip", "Zipped (USA).nes", 262160, 19)
put_zip("NES/A-M/Deep/Stored.zip.tns", "folder/STORED.NES", 40976, 20)
put("Big/biggest.nes", 8 * 1024 * 1024 + 1024, 15)       # the most a game's file can be
put("Big/toobig.nes", 8 * 1024 * 1024 + 1025, 16)
for i in range(300):
    put("Many/game%03d.nes" % (299 - i), 16 + i * 7, 100 + i)
os.makedirs(os.path.join(root, "Empty"), exist_ok=True)
put(".hidden/secret.nes", 100, 17)                       # not listed
put("System Volume Information/IndexerVolumeGuid", 76, 18)
PY
stack_ok=1
gcc -std=gnu99 -O1 -g -Wall $SAN -DNSPIRE_HOST -Isrc/ndless -Isrc/ndless/dev -I$U \
    tests/drive/stack_test.c src/ndless/rom_source.c src/ndless/rom_zip.c src/ndless/drive_list.c src/ndless/dev/dev_drive.c \
    src/ndless/dev/nspire_drive.c $U/msc.c $U/usbms.c $U/fatfs/ff.c $U/fatfs/ffunicode.c $U/tests/fake_drive.c \
    -lz -o $B/stack_test > $B/stack-build.out 2>&1 || { stack_ok=0; tail -20 $B/stack-build.out; }
images=""
fat() {   # fat BITS SIZE SECTORS-PER-CLUSTER: the files put on it by mtools
    local img=$B/fat$1.img
    truncate -s "$2" "$img" && mkfs.vfat -F "$1" -s "$3" -n NESTEST "$img" > /dev/null &&
        LC_ALL=C.UTF-8 MTOOLS_SKIP_CHECK=1 mcopy -s -i "$img" "$F"/* "$F"/.hidden ::/ && images="$images $img" ||
        { echo "drive: $img could not be made"; stack_ok=0; }
}
fat 16 64M 4
fat 32 96M 1
if command -v mkfs.exfat > /dev/null && [ $stack_ok = 1 ]; then
    # (no tool here writes an exFAT image without mounting it: the library's own writing calls fill it)
    truncate -s 64M $B/exfat.img && mkfs.exfat -L NESTEST $B/exfat.img > /dev/null 2>&1 &&
        $B/stack_test --fill $B/exfat.img "$F" > $B/fill.out 2>&1 && images="$images $B/exfat.img" ||
        { echo "drive: $B/exfat.img could not be made"; tail -5 $B/fill.out 2>/dev/null; stack_ok=0; }
    if command -v fsck.exfat > /dev/null && ! fsck.exfat -n $B/exfat.img > $B/fsck.out 2>&1; then
        echo "drive: fsck.exfat finds the filled image wrong"; tail -5 $B/fsck.out; stack_ok=0
    fi
else
    echo "drive: no exFAT image for the stack test (mkfs.exfat is not installed)"
fi
for img in $images; do
    [ $stack_ok = 1 ] || break
    before=$(sha256sum < "$img")
    if $B/stack_test "$img" "$F" > $B/stack.out 2>&1; then
        echo "$(tail -1 $B/stack.out)"
    else
        echo "drive: the stack test on $img FAILED"; tail -15 $B/stack.out; stack_ok=0
    fi
    [ "$before" = "$(sha256sum < "$img")" ] || { echo "drive: $img was written to"; stack_ok=0; }
done
[ $stack_ok = 1 ] || failed="$failed stack"

# ---- 2, on the calculator's CPU and C library: the calculator build's objects under qemu ----
arm_ok=1
QEMU=${QEMU:-$HOME/nspire/build/tools/qemu-plugins/qemu-10.2.1/build/qemu-arm}
command -v arm-none-eabi-gcc > /dev/null || . "$HOME/nspire/build/env.sh"
D=src/ndless/dev
# (the zip reader and the zlib objects the program is linked from, as tests/zip.sh takes them: a zip on the drive
# is read through the same stream; the SDK's libz.a last, for an SDK without zlib sources)
zlib=$(make -s --eval='print-zlib-objs: ; @echo $(ZLIB_OBJS)' print-zlib-objs | grep -o 'build/zlib/[^ ]*' | tr '\n' ' ')
CALC_OBJS="$D/nspire_drive.o $D/dev_drive.o $D/drive_msc.o $D/drive_usbms.o $D/drive_fs.o $D/drive_unicode.o src/ndless/drive_list.o src/ndless/rom_zip.o $zlib"
{ make -s $CALC_OBJS && arm-none-eabi-gcc -std=gnu99 -O1 -g -fno-builtin -march=armv5te -mtune=arm926ej-s -msoft-float \
    -funsigned-char -Wall -Isrc/ndless -I$D -I$U -specs=rdimon.specs tests/drive/arm_test.c $U/tests/fake_drive.c \
    tests/newlib_shim.c $CALC_OBJS -L"$(nspire-tools path)lib" -lz -o $B/arm_test; } > $B/arm-build.out 2>&1 || { arm_ok=0; tail -20 $B/arm-build.out; }
# (the two zips first, each against the game inside it; the last one listed is the one whose stream is tried)
{ printf 'usb:/%s\t%s/%s.content\n' "NES/Zipped (USA).zip" "$F" "NES/Zipped (USA).zip"
  printf 'usb:/%s\t%s/%s.content\n' "NES/A-M/Deep/Stored.zip.tns" "$F" "NES/A-M/Deep/Stored.zip.tns"
  for g in "top.nes" "NES/Zelda (USA).nes" "NES/Mario.nes.tns" "NES/Crème brûlée.nes" "NES/ゼルダの伝説.nes" \
           "NES/A-M/Deep/Deeper/Kirby.nes"; do printf 'usb:/%s\t%s/%s\n' "$g" "$F" "$g"; done; } > $B/arm.list
for img in $images; do
    [ $arm_ok = 1 ] || break
    before=$(sha256sum < "$img")
    if "$QEMU" -cpu arm926 $B/arm_test "$img" $B/arm.list > $B/arm.out 2>&1; then
        echo "$(tail -1 $B/arm.out)"
    else
        echo "drive: the stack test on ARM926 on $img FAILED"; tail -15 $B/arm.out; arm_ok=0
    fi
    [ "$before" = "$(sha256sum < "$img")" ] || { echo "drive: $img was written to"; arm_ok=0; }
done
[ $arm_ok = 1 ] || failed="$failed stack-arm"

# ---- 3. the library's own tests, on a copy of the vendored tree ----
library="left out (quick)"
if [ "${1:-}" != quick ]; then
    L=$B/lib
    rm -rf $L
    mkdir -p $L/nspire-usbshim/tests $L/bin
    cp -r $U $L/nspire-usbms
    cp third_party/nspire-usbshim/*.[ch] $L/nspire-usbshim/
    cp tests/newlib_shim.c $L/nspire-usbshim/tests/   # (this tree's copy of the shim's tests/newlib_shim.c)
    printf '#!/bin/sh\nexit 1\n' > $L/bin/sudo; chmod +x $L/bin/sudo
    [ "${EXFAT_MOUNT:-0}" = 1 ] && rm $L/bin/sudo
    # (since nspire-usbms 8d64994 its run.sh no longer knows the owner's paths: the qemu of part 2, the toolchain's script)
    if ( cd $L/nspire-usbms && QEMU="$QEMU" NSPIRE_ENV="${NSPIRE_ENV:-$HOME/nspire/build/env.sh}" PATH="$PWD/../bin:$PATH" tests/run.sh ) > $B/library.out 2>&1; then
        library="$(grep -h 'usbms_test: all\|usbms OS:' $B/library.out | sort -u | tr '\n' ';' | sed 's/;$//; s/;/; /g'); $(tail -1 $B/library.out)"
        grep -h "^SKIP" $B/library.out
        echo "drive: the library's own tests: $library"
    else
        echo "drive: the library's own tests FAILED"; tail -15 $B/library.out; failed="$failed library"
    fi
fi

if [ -n "$failed" ]; then echo "drive: FAILED:$failed"; exit 1; fi
echo "drive: all passed (gpSP's attach test; the stack on$(for i in $images; do printf ' %s' "$(basename $i .img)"; done), on the PC and on ARM926; the library's own: $library)"
