#!/bin/bash
# All tests for nspire-usbms:
#  1. the PC test (tests/usbms_test.c over tests/fake_drive.c) on FAT32 with
#     512- and 4096-byte sectors and on exFAT, built with AddressSanitizer and
#     UBSan; then the system's own fsck on the copies it wrote files to
#     (build/w/): a drive this driver wrote is one a PC finds in order;
#  2. the calculator build (make -f Makefile.nspire): every file compiles
#     against the Ndless headers, the demo .tns links, ARMv5 instructions only.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
tests/make_images.sh

SRC="msc.c usbms.c fatfs/ff.c fatfs/ffunicode.c tests/fake_drive.c tests/usbms_test.c"
# (--wrap=malloc: usbms_test.c makes a file handle's malloc fail on purpose; --wrap=time: it moves the clock)
gcc -std=c11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
	-Wl,--wrap=malloc -Wl,--wrap=time -I. $SRC -o build/usbms_test
imgs="build/fat16.img 512 build/fat32.img 512 build/fat32-4k.img 4096"
[ -f build/exfat.img ] && imgs="$imgs build/exfat.img 512"
[ -f build/exfat-empty.img ] && imgs="$imgs build/exfat-empty.img 512"
build/usbms_test build/files $imgs
for img in build/w/*.img; do
	case "$img" in
	*exfat*) tool=fsck.exfat ;;
	*) tool=fsck.vfat ;;
	esac
	if command -v $tool >/dev/null; then
		$tool -n "$img" > build/fsck.log 2>&1 || { cat build/fsck.log; echo "$img: $tool found errors after the write tests"; exit 1; }
		echo "$tool -n $img: $(tail -n 1 build/fsck.log)"
	else
		echo "SKIP $tool $img: not installed"
	fi
done

gcc -std=gnu99 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
  -DUSBMS_OS_TEST -I. -I../nspire-usbshim -Wl,--wrap=malloc usbms_nspire.c tests/os_test.c -o build/os_test
build/os_test

command -v nspire-gcc >/dev/null || . "${NSPIRE_ENV:?put the Ndless toolchain on PATH, or set NSPIRE_ENV to a script that does}"
arm-none-eabi-gcc -std=gnu99 -O1 -g -fno-builtin -march=armv5te -mtune=arm926ej-s -msoft-float \
  -DUSBMS_OS_TEST -I. -I../nspire-usbshim -specs=rdimon.specs -Wl,--wrap=malloc usbms_nspire.c tests/os_test.c \
  ../nspire-usbshim/tests/newlib_shim.c -o build/os_test_arm
"${QEMU:-qemu-arm}" -cpu arm926 build/os_test_arm
make -s -f Makefile.nspire
if arm-none-eabi-objdump -d build/nspire/usbms_demo.elf | grep -E -w \
	'(uxt|sxt|rev|ldrex|strex|pkh|usat|ssat|smlad|smlald|smlsd|smlsld|smuad|smusd|movw|movt|vld|vst|vmov)[a-z0-9.]*' ; then
	echo "usbms_demo.elf: instructions newer than ARMv5"; exit 1
fi
echo "calculator build: ARMv5 only, usbms_demo.tns $(stat -c %s usbms_demo.tns) bytes"
