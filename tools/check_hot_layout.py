#!/usr/bin/env python3
"""Where the code of every scanline lies in an ARM program (InfoNES_Types.h, NES_HOT_PIECE).

  tools/check_hot_layout.py PROGRAM            each hot function's place in the instruction cache's 4K and its
                                               size, then how often each 256 bytes of the 4K are covered
  tools/check_hot_layout.py PROGRAM PROGRAM2   whether the hot code lies the same in the two (but for the
                                               frontend's own InfoNES_LineOut)
"""
import re, subprocess, sys

def hot(path):
    """[(name, place in the 4K, size)] of the functions in the sections .text.hot.nes.*"""
    syms = subprocess.run(['arm-none-eabi-objdump', '-t', path], capture_output=True, text=True, check=True).stdout
    out = []
    for line in syms.splitlines():
        m = re.match(r'([0-9a-f]{8}) .{7} (\S+)\s+([0-9a-f]{8}) (\S+)$', line)
        if m and ' F ' in line and m.group(2).startswith('.text'):
            out.append((int(m.group(1), 16), int(m.group(3), 16), m.group(4), m.group(2)))
    # the linker merges the pieces into .text: they are told by the functions' names
    names = re.compile(r'InfoNES_Cycle|InfoNES_HSync|InfoNES_DrawLine|InfoNES_DrawBg|SetupSprLines|UseChrSet|K6502_Asm'
                       r'|NesVideo_(Line|Turn)\d|InfoNES_LineOut|Map0_HSync|Map0_PPU|Map0_RenderScreen|Map4_HSync'
                       r'|Map5_HSync|Map5_RenderScreen|Map9_PPU|Map10_PPU|K6502_Stept')
    return [(n, a % 4096, s) for a, s, n, _ in sorted(out) if names.search(n)]

if len(sys.argv) == 3:
    a, b = (sorted(x for x in hot(p) if 'LineOut' not in x[0]) for p in sys.argv[1:3])
    if a == b:
        print('check_hot_layout: the hot code lies the same in the two programs (%d functions)' % len(a))
        sys.exit(0)
    print('check_hot_layout: DIFFERENT')
    for x in sorted(set(a) ^ set(b)):
        print('  %-44s at %4d, %5d bytes' % x)
    sys.exit(1)
cover = [0.0] * 16
for name, place, size in hot(sys.argv[1]):
    print('%-44s at %4d, %5d bytes' % (name, place, size))
    if 'K6502_Stept' in name:
        continue
    for b in range(place, place + size, 32):
        cover[(b % 4096) // 256] += 1 / 8
print('cover of each 256 bytes of the 4K (1 = once): ' + ' '.join('%.1f' % c for c in cover))
