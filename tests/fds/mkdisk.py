#!/usr/bin/env python3
# tests/fds/mkdisk.py: the Disk System test disks, made from the programs in this folder (tests/fds/*.s) with
# tests/fds/asm.py. Nothing of them comes from a game or from the BIOS.
#   python3 tests/fds/mkdisk.py OUTDIR [--bios FILE]
# writes OUTDIR/NAME.fds for every disk below. A real BIOS shows a disk's first file on the screen and compares
# it with a text of its own before it starts the game; the emulator's BIOS does not. With --bios that text is
# taken from the BIOS file given (the reference the tests compare with, which is not in the repository), so that
# the same disks start under it; without, the file is there with zeros in it.
import os
import re
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import asm

SIDE = 65500
PRG, CHR, NT = 0, 1, 2          # a file's kind: to memory, to the pattern tables, to the name tables


def header(name, side=0, disk=0, boot=0x0F, maker=0x00):
    """The first block of a side: 56 bytes."""
    b = bytearray(56)
    b[0] = 1
    b[1:15] = b"*NINTENDO-HVC*"
    b[15] = maker
    b[16:19] = name.encode()[:3].ljust(3)
    b[19] = 0x20
    b[20] = 0                   # version
    b[21] = side
    b[22] = disk
    b[25] = boot                # the files with an ID up to this one are loaded at power on
    b[26:31] = b"\xff" * 5
    b[34] = 0x49
    b[35] = 0x61
    b[38] = 0x02
    b[48] = 0x80
    b[51] = 0x07
    return bytes(b)


def file_blocks(number, ident, name, addr, kind, data, size=None):
    """A file: its header block and its data block. size: what the header says, if not what is there."""
    n = len(data) if size is None else size
    head = bytes([3, number, ident]) + name.encode()[:8].ljust(8) + bytes([addr & 255, addr >> 8, n & 255, n >> 8, kind])
    return head + b"\x04" + bytes(data)


def side(head, files, count=None, fill=0):
    """A side of 65500 bytes. files: (ID, name, address, kind, data[, size the header says]).
    count: the number of files the side says it has, if not all of them."""
    b = bytearray(head) + bytes([2, len(files) if count is None else count])
    for number, f in enumerate(files):
        b += file_blocks(number, *f)
    if len(b) > SIDE:
        raise SystemExit("mkdisk: a side is too full")
    return bytes(b) + bytes([fill]) * (SIDE - len(b))


def fds(sides, with_header=True):
    return (b"FDS\x1a" + bytes([len(sides)]) + bytes(11) if with_header else b"") + b"".join(sides)


def font_tiles():
    """128 tiles, one for each ASCII code, from the public domain font the frontend has."""
    text = open(os.path.join(HERE, "..", "..", "src", "ndless", "font8x8.h")).read()
    rows = re.findall(r"\{\s*((?:0x[0-9A-Fa-f]{2},?\s*){8})\}", text)[:128]
    out = bytearray()
    for row in rows:
        glyph = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", row)]
        out += bytes(int("{:08b}".format(g)[::-1], 2) for g in glyph) + bytes(8)   # the leftmost pixel is bit 7
    assert len(out) == 128 * 16
    return bytes(out)


def licence(bios):
    """What a real BIOS wants in the name table at $2800 before it starts a game."""
    if not bios:
        return bytes(224)
    data = open(bios, "rb").read()
    return data[0x0D37:0x0D37 + 224]


def program(name, symbols=None):
    return asm.assemble(open(os.path.join(HERE, name)).read(), symbols)


def vectors(sym):
    v = [sym["nmi"], sym["nmi"], sym["nmi"], sym["reset"], sym["irq"]]
    return b"".join(bytes([a & 255, a >> 8]) for a in v)


# ---- the disks ----

def disk_boot(bios):
    """The least there is: three files loaded at power on, and a program that colours the screen."""
    image, sym = program("boot.s")
    files = [
        (0x00, "KYODAKU-", 0x2800, NT, licence(bios)),
        (0x01, "BOOT", 0x6000, PRG, asm.chunk(image, 0x6000, sym["end"])),
        (0x02, "VECTORS", 0xDFF6, PRG, vectors(sym)),
    ]
    return fds([side(header("BOT"), files)])


def text_struct(addr, text):
    """A picture memory structure with one line of text, as the BIOS' VRAMStructWrite takes it."""
    return bytes([addr >> 8, addr & 255, len(text)]) + text.encode() + b"\xff"


def disk_demo(bios):
    """Two sides; tests/fds/demo.s says what its program does."""
    image, sym = program("demo.s")
    side_a = [
        (0x00, "KYODAKU-", 0x2800, NT, licence(bios)),
        (0x01, "FONT", 0x0000, CHR, font_tiles()),
        (0x02, "PROGRAM", 0x6000, PRG, asm.chunk(image, 0x6000, sym["end"])),
        (0x03, "VECTORS", 0xDFF6, PRG, vectors(sym)),
        (0x10, "TEXT", 0x7000, PRG, text_struct(0x20A2, "A FILE LOADED BY ITS ID")),
        (0x11, "UNUSED", 0x7200, PRG, bytes(range(200))),
    ]
    side_b = [
        (0x20, "TEXTB", 0x7100, PRG, text_struct(0x2242, "A FILE FROM SIDE B")),
    ]
    assert len(side_a) == sym["SAVE_FILE"]
    return fds([side(header("NDT", side=0), side_a), side(header("NDT", side=1), side_b)])


DISKS = {
    "boot": disk_boot,
    "demo": disk_demo,
}

if __name__ == "__main__":
    args = sys.argv[1:]
    bios = None
    if "--bios" in args:
        i = args.index("--bios")
        bios = args[i + 1]
        del args[i:i + 2]
    if len(args) != 1:
        raise SystemExit("usage: mkdisk.py OUTDIR [--bios FILE]")
    os.makedirs(args[0], exist_ok=True)
    for name, make in DISKS.items():
        with open(os.path.join(args[0], name + ".fds"), "wb") as f:
            f.write(make(bios))
    print("mkdisk: %d disks in %s" % (len(DISKS), args[0]))
