# tests/fds/asm.py: a small 6502 assembler for the Disk System test disks (tests/fds/mkdisk.py).
#
#   image, symbols = assemble(text, symbols={...})
# image is {address: byte}; a disk file is a range of it. The syntax is the usual one:
#   NAME = expr              a constant
#   label:   .local:         a label; one that starts with a dot belongs to the label before it
#   .org expr                where the next byte goes
#   .db expr, "text", ...    bytes        .dw expr, ...   words, low byte first
#   .ds count [, fill]       count bytes
#   LDA #expr   LDA expr   LDA expr,X   LDA (expr),Y   LDA (expr,X)   JMP (expr)   ASL A   ASL
# expr: $hex, %binary, decimal, 'c', names, + - * / & | ^ << >> ( ), and a leading < or > for the low or high
# byte. An address below $100 that is known when the line is first read is taken as zero page.
import re

_TABLE = """
ADC imm:69 zp:65 zpx:75 abs:6D abx:7D aby:79 izx:61 izy:71
AND imm:29 zp:25 zpx:35 abs:2D abx:3D aby:39 izx:21 izy:31
ASL acc:0A zp:06 zpx:16 abs:0E abx:1E
BCC rel:90
BCS rel:B0
BEQ rel:F0
BIT zp:24 abs:2C
BMI rel:30
BNE rel:D0
BPL rel:10
BRK imp:00
BVC rel:50
BVS rel:70
CLC imp:18
CLD imp:D8
CLI imp:58
CLV imp:B8
CMP imm:C9 zp:C5 zpx:D5 abs:CD abx:DD aby:D9 izx:C1 izy:D1
CPX imm:E0 zp:E4 abs:EC
CPY imm:C0 zp:C4 abs:CC
DEC zp:C6 zpx:D6 abs:CE abx:DE
DEX imp:CA
DEY imp:88
EOR imm:49 zp:45 zpx:55 abs:4D abx:5D aby:59 izx:41 izy:51
INC zp:E6 zpx:F6 abs:EE abx:FE
INX imp:E8
INY imp:C8
JMP abs:4C ind:6C
JSR abs:20
LDA imm:A9 zp:A5 zpx:B5 abs:AD abx:BD aby:B9 izx:A1 izy:B1
LDX imm:A2 zp:A6 zpy:B6 abs:AE aby:BE
LDY imm:A0 zp:A4 zpx:B4 abs:AC abx:BC
LSR acc:4A zp:46 zpx:56 abs:4E abx:5E
NOP imp:EA
ORA imm:09 zp:05 zpx:15 abs:0D abx:1D aby:19 izx:01 izy:11
PHA imp:48
PHP imp:08
PLA imp:68
PLP imp:28
ROL acc:2A zp:26 zpx:36 abs:2E abx:3E
ROR acc:6A zp:66 zpx:76 abs:6E abx:7E
RTI imp:40
RTS imp:60
SBC imm:E9 zp:E5 zpx:F5 abs:ED abx:FD aby:F9 izx:E1 izy:F1
SEC imp:38
SED imp:F8
SEI imp:78
STA zp:85 zpx:95 abs:8D abx:9D aby:99 izx:81 izy:91
STX zp:86 zpy:96 abs:8E
STY zp:84 zpx:94 abs:8C
TAX imp:AA
TAY imp:A8
TSX imp:BA
TXA imp:8A
TXS imp:9A
TYA imp:98
"""
OPS = {}
for _line in _TABLE.split("\n"):
    _w = _line.split()
    if _w:
        OPS[_w[0]] = {m.split(":")[0]: int(m.split(":")[1], 16) for m in _w[1:]}


class AsmError(Exception):
    pass


def _expr(text, symbols, scope, where, must=True):
    """The value of an expression, or None if a name in it is not known yet (and must is False)."""
    t = text.strip()
    if t[:1] in "<>":
        v = _expr(t[1:], symbols, scope, where, must)
        return None if v is None else ((v & 0xFF) if t[0] == "<" else ((v >> 8) & 0xFF))
    t = re.sub(r"'(.)'", lambda m: str(ord(m.group(1))), t)
    t = re.sub(r"\$([0-9A-Fa-f]+)", lambda m: str(int(m.group(1), 16)), t)
    t = re.sub(r"%([01]+)", lambda m: str(int(m.group(1), 2)), t)
    t = re.sub(r"(?<![\w.])\.(\w+)", lambda m: scope + "__" + m.group(1), t)
    if not re.fullmatch(r"[\w\s+\-*/&|^()<>]*", t):
        raise AsmError("%s: cannot read '%s'" % (where, text))
    try:
        return int(eval(t.replace("/", "//"), {"__builtins__": {}}, symbols))
    except NameError as e:
        if must:
            raise AsmError("%s: %s" % (where, e))
        return None
    except Exception as e:
        raise AsmError("%s: '%s': %s" % (where, text, e))


def _split(text):
    """The comma separated parts of an operand list, strings kept whole."""
    parts, cur, quote = [], "", None
    for ch in text:
        if quote:
            cur += ch
            if ch == quote:
                quote = None
        elif ch in "\"'":
            quote = ch
            cur += ch
        elif ch == ",":
            parts.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        parts.append(cur.strip())
    return parts


def assemble(text, symbols=None):
    symbols = dict(symbols or {})
    lines = []
    for no, raw in enumerate(text.split("\n"), 1):
        line, quote = "", None
        for ch in raw:                       # a comment starts at a ; that is not in a string
            if quote:
                quote = None if ch == quote else quote
            elif ch in "\"'":
                quote = ch
            elif ch == ";":
                break
            line += ch
        if line.strip():
            lines.append((no, line.strip()))

    sizes = {}                               # line number -> addressing mode decided in the first pass
    image = {}
    for final in (False, True):
        pc, scope = 0, "_"
        for no, line in lines:
            where = "line %d" % no
            m = re.match(r"^([A-Za-z_.]\w*):\s*(.*)$", line)
            if m:
                name = m.group(1)
                if name.startswith("."):
                    name = scope + "__" + name[1:]
                else:
                    scope = name
                if not final and name in symbols:
                    raise AsmError("%s: %s is there twice" % (where, name))
                symbols[name] = pc
                line = m.group(2)
                if not line:
                    continue
            m = re.match(r"^([A-Za-z_]\w*)\s*=\s*(.+)$", line)
            if m:
                symbols[m.group(1)] = _expr(m.group(2), symbols, scope, where, must=True)
                continue
            word, _, rest = line.partition(" ")
            word, rest = word.upper(), rest.strip()
            out = []
            if word == ".ORG":
                pc = _expr(rest, symbols, scope, where)
                continue
            elif word in (".DB", ".BYTE"):
                for part in _split(rest):
                    if part[:1] == '"':
                        out += [ord(c) for c in part[1:-1]]
                    else:
                        v = _expr(part, symbols, scope, where, must=final)
                        out.append((v or 0) & 0xFF)
            elif word in (".DW", ".WORD"):
                for part in _split(rest):
                    v = _expr(part, symbols, scope, where, must=final) or 0
                    out += [v & 0xFF, (v >> 8) & 0xFF]
            elif word == ".DS":
                parts = _split(rest)
                fill = _expr(parts[1], symbols, scope, where) if len(parts) > 1 else 0
                out = [fill & 0xFF] * _expr(parts[0], symbols, scope, where)
            elif word in OPS:
                modes = OPS[word]
                arg = rest
                if arg == "" or (arg.upper() == "A" and "acc" in modes):
                    mode, val = ("acc" if "acc" in modes else "imp"), None
                elif arg.startswith("#"):
                    mode, val = "imm", arg[1:]
                elif "rel" in modes:
                    mode, val = "rel", arg
                elif re.fullmatch(r"\(.*,\s*[Xx]\s*\)", arg):
                    mode, val = "izx", arg[1:arg.rindex(",")]
                elif re.fullmatch(r"\(.*\)\s*,\s*[Yy]", arg):
                    mode, val = "izy", arg[1:arg.rindex(")")]
                elif arg.startswith("(") and arg.endswith(")") and "ind" in modes:
                    mode, val = "ind", arg[1:-1]
                else:
                    m2 = re.fullmatch(r"(.*),\s*([XxYy])", arg)
                    index = m2.group(2).lower() if m2 else ""
                    val = m2.group(1) if m2 else arg
                    if final:
                        mode = sizes[no]
                    else:
                        v = _expr(val, symbols, scope, where, must=False)
                        zp = {"": "zp", "x": "zpx", "y": "zpy"}[index]
                        mode = zp if (v is not None and 0 <= v < 0x100 and zp in modes) else {"": "abs", "x": "abx", "y": "aby"}[index]
                        sizes[no] = mode
                if mode not in modes:
                    raise AsmError("%s: %s has no such operand: %s" % (where, word, rest))
                out = [modes[mode]]
                if val is not None:
                    v = _expr(val, symbols, scope, where, must=final) or 0
                    if mode == "rel":
                        d = v - (pc + 2)
                        if final and not -128 <= d <= 127:
                            raise AsmError("%s: branch too far" % where)
                        out.append(d & 0xFF)
                    elif mode in ("abs", "abx", "aby", "ind"):
                        out += [v & 0xFF, (v >> 8) & 0xFF]
                    else:
                        if final and not -128 <= v <= 255:
                            raise AsmError("%s: %s does not fit a byte" % (where, rest))
                        out.append(v & 0xFF)
            else:
                raise AsmError("%s: what is '%s'?" % (where, line))
            if final:
                for i, b in enumerate(out):
                    if pc + i in image:
                        raise AsmError("%s: $%04X is written twice" % (where, pc + i))
                    image[pc + i] = b
            pc += len(out)
    return image, symbols


def chunk(image, first, last):
    """The bytes from first up to and without last; what the source left out is 0."""
    return bytes(image.get(a, 0) for a in range(first, last))


if __name__ == "__main__":
    # A check of the assembler itself: every instruction's bytes, with a branch back and a branch on
    src = """
    ZP = $10
    .org $8000
    start: LDA #<table
           STA ZP
           LDA #>table
           STA ZP+1
    .loop: LDA (ZP),Y
           STA $0200,X
           STA later
           ASL A
           ROR ZP,X
           LDX ZP,Y
           JMP (vec)
           BNE .loop
           BEQ later
    later: RTS
    table: .db 1, 'A', "hi", <start, >start
    vec:   .dw start, later
    """
    image, sym = assemble(src)
    got = chunk(image, 0x8000, sym["vec"] + 4)
    want = bytes.fromhex("a91d8510 a9808511 b110 9d0002 8d1c80 0a 7610 b610 6c2380 d0ee f000 60 014168690080 0080 1c80".replace(" ", ""))
    assert got == want, (got.hex(), want.hex())
    print("asm: ok")
