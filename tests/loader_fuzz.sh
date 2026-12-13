#!/bin/bash
# Feeds build/asan/nes-host broken .nes files made from smb.nes (cut short at every interesting length, headers
# that promise more PRG/CHR than the file holds, no PRG at all, a trainer flag without a trainer, unsupported and
# NES 2.0 mapper numbers, junk in header bytes 7-15, random bytes) and checks that each one either runs or is
# refused cleanly: exit status 0 or 1 and no sanitizer report.
#   tests/loader_fuzz.sh
set -u
cd "$(dirname "$0")/.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
make -s -f tests/Makefile build/asan/nes-host || exit 1
dir=$(mktemp -d)
python3 - "$ROMS/smb.nes" "$dir" <<'PY'
import sys, random
src = open(sys.argv[1], 'rb').read(); out = sys.argv[2]
hdr, body = bytearray(src[:16]), src[16:]
def put(name, data): open(f"{out}/{name}.nes", 'wb').write(bytes(data))
def with_hdr(**kw):
    h = bytearray(hdr)
    for k, v in kw.items(): h[int(k[1:])] = v
    return h
for n in (0, 3, 4, 15, 16, 17, 16 + 512, 16 + 0x2000, 16 + 0x4000, 16 + 0x8000 - 1, 16 + 0x8000, 16 + 0x8000 + 1, len(src) - 1):
    put(f"cut-{n}", src[:n])
put("prg-more", with_hdr(b4=64) + body)
put("prg-255", with_hdr(b4=255) + body)
put("chr-more", with_hdr(b5=64) + body)
put("chr-255", with_hdr(b5=255) + body)
put("prg-zero", with_hdr(b4=0) + body)
put("prg-zero-chr-zero", with_hdr(b4=0, b5=0) + body)
put("chr-zero", with_hdr(b5=0) + body[:0x8000])
put("prg-one", with_hdr(b4=1) + body[:0x4000] + body[0x8000:])
put("trainer-flag", with_hdr(b6=hdr[6] | 4) + body)
put("trainer", with_hdr(b6=hdr[6] | 4) + bytes(512) + body)
put("fourscreen-sram", with_hdr(b6=hdr[6] | 0x0a) + body)
put("diskdude", bytes(hdr[:7]) + b"DiskDude!" + body)
put("nes20-mapper-256", with_hdr(b7=0x08, b8=0x01) + body)
put("nes20-big", with_hdr(b7=0x08, b9=0x01) + body)
put("nes20-ok", with_hdr(b7=0x08, b15=0x01) + body)
for m in (12, 14, 20, 31, 100, 163, 250, 254):      # 20 = disk system; the others mostly unsupported
    put(f"mapper-{m}", with_hdr(b6=(hdr[6] & 15) | ((m & 15) << 4), b7=m & 0xf0) + body)
for m in (1, 4, 5, 7, 9, 19, 69, 85, 90):           # SMB's ROM under another mapper: wrong game, valid cartridge
    put(f"as-mapper-{m}", with_hdr(b6=(hdr[6] & 15) | ((m & 15) << 4), b7=m & 0xf0) + body)
random.seed(1)
for i in range(8):
    put(f"random-{i}", b"NES\x1a" + bytes(random.randrange(256) for _ in range(12 + random.randrange(70000))))
    put(f"random-body-{i}", bytes(hdr) + bytes(random.randrange(256) for _ in range(len(body))))
PY
bad=0; n=0
for f in "$dir"/*.nes; do
    build/asan/nes-host "$f" -f 300 -s -r 1 > "$dir/out.txt" 2>&1
    rc=$?; n=$((n + 1))
    # (a sanitizer report also exits with status 1)
    if [ $rc -gt 1 ] || grep -q -E 'runtime error|Sanitizer' "$dir/out.txt"; then
        bad=$((bad + 1)); echo "$(basename "$f"): exit $rc: $(grep -m1 -E 'runtime error|ERROR: AddressSanitizer' "$dir/out.txt" | cut -c1-200)"
    fi
done
rm -rf "$dir"
echo "loader-fuzz: $n files, $bad crashing"
[ $bad = 0 ]
