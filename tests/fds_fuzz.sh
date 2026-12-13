#!/bin/bash
# Nothing a Disk System game or a .fds file does may crash the emulator. With the address and undefined
# behaviour sanitizers:
#   - build/asan/fds-fuzz: RUNS (default 3000) random calls into the BIOS' 8K from random machine states, on
#     whole and damaged disks (tests/fds_fuzz.cpp)
#   - broken .fds files made from the test disk (cut short at every interesting length, a header that
#     promises more sides than there are, too many sides, blocks of the wrong kind, sizes that lie, random
#     bytes) fed to build/asan/nes-host: each one runs or is refused with a message
#   tests/fds_fuzz.sh
set -u
cd "$(dirname "$0")/.."
make -s -f tests/Makefile build/asan/fds-fuzz build/asan/nes-host || exit 1
D=build/fds
python3 tests/fds/mkdisk.py $D > /dev/null || exit 1
dir=$(mktemp -d)
out=$(timeout 900 build/asan/fds-fuzz "${RUNS:-3000}" 2>&1); rc=$?
if [ $rc -ne 0 ] || echo "$out" | grep -q -E 'runtime error|Sanitizer'; then
    echo "$out" | grep -m3 -E 'runtime error|ERROR: AddressSanitizer|SUMMARY' | cut -c1-300
    echo "fds-fuzz: FAILED (exit $rc)"; rm -rf "$dir"; exit 1
fi
python3 - $D/demo.fds "$dir" <<'PY'
import sys, random
src = open(sys.argv[1], 'rb').read(); out = sys.argv[2]
hdr, body = bytearray(src[:16]), bytearray(src[16:])
SIDE = 65500
def put(name, data): open(f"{out}/{name}.fds", 'wb').write(bytes(data))
for n in (0, 1, 3, 4, 5, 15, 16, 17, 16 + 14, 16 + 15, 16 + 56, 16 + 58, 16 + 74, 16 + 1000, 16 + SIDE - 1, 16 + SIDE, 16 + SIDE + 1, 16 + 2 * SIDE - 1):
    put(f"cut-{n}", src[:n])
for n in (15, 56, SIDE - 1, SIDE, SIDE + 7, 2 * SIDE - 1):
    put(f"bare-cut-{n}", body[:n])                      # the same without the 16 byte header
put("bare", body)
for sides in (0, 1, 3, 8, 9, 255):
    h = bytearray(hdr); h[4] = sides
    put(f"says-{sides}-sides", h + body)
put("nine-sides", bytes(hdr[:4]) + b"\x09" + bytes(11) + bytes(body[:SIDE]) * 9)
put("eight-sides", bytes(hdr[:4]) + b"\x08" + bytes(11) + bytes(body[:SIDE]) * 8)
put("four-bare", bytes(body[:SIDE]) * 4)
for at, name in ((0, "first-block"), (56, "count-block"), (58, "file-block"), (74, "data-block")):
    for v in (0, 1, 2, 3, 4, 5, 0x80, 0xff):
        b = bytearray(body); b[at] = v
        put(f"{name}-is-{v}", hdr + b)
b = bytearray(body); b[57] = 255; put("255-files", hdr + b)
b = bytearray(body); b[57] = 0; put("no-files", hdr + b)
b = bytearray(body); b[58 + 13] = 0xff; b[58 + 14] = 0xff; put("first-file-64k", hdr + b)
b = bytearray(body); b[58 + 13] = 0; b[58 + 14] = 0; put("first-file-empty", hdr + b)
b = bytearray(body); b[1:15] = b"*NINTENDO-HVD*"; put("other-text", hdr + b)
b = bytearray(body); b[25] = 0xff; put("boots-everything", hdr + b)
b = bytearray(body); b[25] = 0x00; put("boots-one-file", hdr + b)
put("side-b-first", hdr + body[SIDE:] + body[:SIDE])
random.seed(1)
for i in range(12):
    b = bytearray(body)
    for _ in range(random.randrange(1, 200)): b[random.randrange(8000)] = random.randrange(256)
    put(f"random-start-{i}", hdr + b)
    put(f"random-{i}", b"FDS\x1a" + bytes(random.randrange(256) for _ in range(12 + random.randrange(140000))))
    b = bytearray(random.randrange(256) for _ in range(len(body))); b[0:15] = b"\x01*NINTENDO-HVC*"
    put(f"random-body-{i}", hdr + b)
PY
bad=0; n=0; refused=0
for f in "$dir"/*.fds; do
    build/asan/nes-host "$f" -f 200 -s -r 1 > "$dir/out.txt" 2>&1
    rc=$?; n=$((n + 1))
    [ $rc = 1 ] && refused=$((refused + 1))
    if [ $rc -gt 1 ] || grep -q -E 'runtime error|Sanitizer' "$dir/out.txt"; then
        bad=$((bad + 1)); echo "$(basename "$f"): exit $rc: $(grep -m1 -E 'runtime error|ERROR: AddressSanitizer' "$dir/out.txt" | cut -c1-200)"
    fi
done
rm -rf "$dir"
echo "$(echo "$out" | tail -1 | sed 's/, 0 crashing//'); $n broken .fds files ($refused refused), $bad crashing"
[ $bad = 0 ]
