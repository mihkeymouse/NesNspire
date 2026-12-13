#!/usr/bin/env python3
"""The ROM list's font (src/ndless/browser_font.h) from X11's misc-fixed 6x10 (font-misc-misc: "Public domain
font. Share and enjoy."): printable ASCII, 6 x 10 cells, a row a byte (bit 5 the leftmost pixel).

    python3 tools/gen_browser_font.py [6x10-ISO8859-1.pcf.gz] > src/ndless/browser_font.h
"""
import gzip, io, os, sys, tempfile
from PIL import PcfFontFile, ImageFont, Image, ImageDraw

src = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/fonts/X11/misc/6x10-ISO8859-1.pcf.gz'
data = gzip.open(src).read() if src.endswith('.gz') else open(src, 'rb').read()
with tempfile.TemporaryDirectory() as tmp:
    PcfFontFile.PcfFontFile(io.BytesIO(data)).save(os.path.join(tmp, 'f'))
    font = ImageFont.load(os.path.join(tmp, 'f.pil'))
    rows = []
    for c in range(32, 127):
        im = Image.new('1', (6, 10), 0)
        ImageDraw.Draw(im).text((0, 0), chr(c), font=font, fill=1)
        rows.append([sum(1 << (5 - x) for x in range(6) if im.getpixel((x, y))) for y in range(10)])

print('/* The ROM list\'s font: X11 misc-fixed 6x10 (public domain), made by tools/gen_browser_font.py. Printable')
print(' * ASCII from \' \'; 6 x 10 cells, a row a byte, bit 5 the leftmost pixel; capitals on rows 1-7, descenders 8-9. */')
print('#ifndef BROWSER_FONT_H')
print('#define BROWSER_FONT_H')
print('#define BROWSER_FONT_W 6')
print('#define BROWSER_FONT_H_ROWS 10')
print('static const unsigned char BrowserFont6x10[95][10] = {')
for i, r in enumerate(rows):
    c = chr(32 + i)
    note = {'\\': 'backslash', '*': 'star'}.get(c, c)
    print('  { %s },   /* %s */' % (', '.join('0x%02X' % b for b in r), note))
print('};')
print('#endif')
