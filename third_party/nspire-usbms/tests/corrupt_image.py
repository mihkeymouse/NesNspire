#!/usr/bin/env python3
"""Corrupt a disposable FAT32 fixture, never a device or user image."""
import shutil
import struct
import sys

source, dest, kind = sys.argv[1:]
shutil.copyfile(source, dest)
with open(dest, 'r+b') as f:
    b = f.read(512)
    u16 = lambda p: struct.unpack_from('<H', b, p)[0]
    u32 = lambda p: struct.unpack_from('<I', b, p)[0]
    ss, spc, reserved, fats, fatsz = u16(11), b[13], u16(14), b[16], u32(36)
    first_data = reserved + fats * fatsz
    f.seek((first_data + (u32(44) - 2) * spc) * ss)
    directory = f.read(spc * ss)
    entry = next(directory[p:p+32] for p in range(0, len(directory), 32)
                 if directory[p:p+11] == b'FRAG    BIN')
    head = struct.unpack_from('<H', entry, 26)[0] | struct.unpack_from('<H', entry, 20)[0] << 16
    f.seek(reserved * ss + head * 4)
    second = struct.unpack('<I', f.read(4))[0] & 0xfffffff
    # One cluster cycles to itself, or a tail runs into a two-cluster cycle.
    changes = {head: head} if kind == 'self' else {second: head}
    for fat in range(fats):
        for cluster, link in changes.items():
            f.seek((reserved + fat * fatsz) * ss + cluster * 4)
            f.write(struct.pack('<I', link))
