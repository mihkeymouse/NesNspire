#!/bin/bash
# Builds the test drives in build/: the same files on FAT32 (512-byte and
# 4096-byte sectors, written by mtools) and exFAT (written by the Linux
# kernel through a loop mount; skipped with a note when sudo isn't
# available). The files themselves are kept in build/files for comparison.
set -eu
cd "$(dirname "$0")/.."
B=build
rm -rf $B/files $B/*.img $B/w
mkdir -p $B/files/GAMES $B/files/MANY $B/files/deep/a/b/c/d/e

python3 -I - "$B/files" <<'EOF'
import os, random, sys
root = sys.argv[1]
def put(rel, n, seed):
    r = random.Random(seed)
    with open(os.path.join(root, rel), "wb") as f:
        f.write(r.randbytes(n))
put("GAMES/Final Fantasy VII (USA) (Disc 1).chd", 24 * 1024 * 1024 + 4321, 1)
put("GAMES/Crème brûlée.exe", 3000, 2)
for i in range(300):
    put("MANY/f%03d.bin" % i, 100 + i, 100 + i)
put("deep/a/b/c/d/e/file.txt", 123, 3)
put("FRAG_A", 1024 * 1024, 4)
put("FRAG_B", 1024 * 1024, 5)
put("FRAG.bin", 3 * 1024 * 1024 + 17, 6)
EOF

# A fragmented FRAG.bin: FRAG_A and FRAG_B, then a filler that leaves only
# 2.5 MB free at the end, then FRAG_A deleted. Writers allocate from where
# they last stopped, so FRAG.bin (3 MB) takes the free space at the end and
# then wraps into FRAG_A's hole. The filler is deleted afterwards.
filler() {   # bytes
	case "$1" in ''|*[!0-9]*) echo "filler: bad size '$1'"; exit 1;; esac
	[ "$1" -gt 0 ] && [ "$1" -lt $((1024 * 1024 * 1024)) ] || { echo "filler: size $1 out of range"; exit 1; }
	head -c "$1" /dev/zero > $B/FILLER
}
fat32() {   # image sector_size size [FAT bits]
	local img=$1 ss=$2 size=$3 bits=${4:-32} spc=1
	[ "$bits" = 16 ] && spc=4
	truncate -s "$size" "$img"
	# one sector per cluster: enough clusters for real FAT32 on a small image
	mkfs.vfat -F "$bits" -S "$ss" -s "$spc" -n TESTDRIVE "$img" >/dev/null
	export MTOOLS_SKIP_CHECK=1
	mcopy -i "$img" $B/files/FRAG_A ::/FRAG_A
	mcopy -i "$img" $B/files/FRAG_B ::/FRAG_B
	local free
	free=$(mdir -i "$img" ::/ | grep 'bytes free' | tr -cd '0-9')   # "96 999 936 bytes free"
	filler $((free - 2621440))
	mcopy -i "$img" $B/FILLER ::/FILLER
	mdel -i "$img" ::/FRAG_A
	mcopy -i "$img" $B/files/FRAG.bin ::/FRAG.bin
	mdel -i "$img" ::/FILLER
	mcopy -s -i "$img" $B/files/GAMES $B/files/MANY $B/files/deep ::/
	local runs
	runs=$(mshowfat -i "$img" ::/FRAG.bin | grep -o '<[0-9-]*>' | wc -l)
	[ "$runs" -ge 2 ] || { echo "$img: FRAG.bin is not fragmented"; exit 1; }
}
fat32 $B/fat32.img 512 96M
fat32 $B/fat32-4k.img 4096 300M   # FAT32 needs 65525+ clusters
fat32 $B/fat16.img 512 96M 16
python3 tests/corrupt_image.py $B/fat32.img $B/cycle-self.img self
python3 tests/corrupt_image.py $B/fat32.img $B/cycle-tail.img tail
rm -f $B/FILLER
echo "made $B/fat32.img and $B/fat32-4k.img"
# An exFAT drive with nothing on it, for the write tests: mkfs alone needs no
# mount, so no sudo (the driver itself puts the files on it).
if command -v mkfs.exfat >/dev/null; then
	truncate -s 48M $B/exfat-empty.img
	mkfs.exfat -L WRITETEST $B/exfat-empty.img >/dev/null
	echo "made $B/exfat-empty.img"
fi

if sudo -n true 2>/dev/null; then
	truncate -s 96M $B/exfat.img
	mkfs.exfat -L TESTDRIVE $B/exfat.img >/dev/null
	mnt=$(mktemp -d)
	sudo -n mount -o loop,uid=$(id -u),gid=$(id -g) $B/exfat.img "$mnt"
	cp $B/files/FRAG_A $B/files/FRAG_B "$mnt"/ && sync
	filler $(( $(stat -f -c '%a * %S' "$mnt") - 2621440 ))
	cp $B/FILLER "$mnt"/ && sync
	rm "$mnt"/FRAG_A && sync
	cp $B/files/FRAG.bin "$mnt"/ && sync
	rm "$mnt"/FILLER $B/FILLER
	cp -r $B/files/GAMES $B/files/MANY $B/files/deep "$mnt"/
	sudo -n umount "$mnt"
	rmdir "$mnt"
	echo "made $B/exfat.img"
else
	echo "SKIP exfat.img: needs sudo for a loop mount"
fi
