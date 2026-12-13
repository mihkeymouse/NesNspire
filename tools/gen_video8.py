#!/usr/bin/env python3
# Writes src/NES_Video8.inc: the scanline copies of an 8-bit frame buffer (src/NES_Video.h), one function for
# each width and each place of the line's first pixel in a word (0-3). Every stored word is put together from
# the source's whole words (read at multiples of 4) with shifts and masks that are constants, and the bank is
# added to the word put together: the bytes read beside the line's 256 may hold anything.
#   python3 tools/gen_video8.py > src/NES_Video8.inc
import sys

def stretch(first_twice_every, pixels, tail):
    """source pixel shown at each place: every `first_twice_every` pixels the first twice, for `pixels`
    source pixels, then `tail` pixels as they are"""
    out = []
    for n in range(pixels):
        if n % first_twice_every == 0:
            out.append(n)
        out.append(n)
    out += [pixels + n for n in range(tail)]
    return out

WIDTHS = {
    256: (list(range(16)), 16, 16, []),                       # a turn's places, its source pixels, turns, tail
    320: (stretch(4, 16, 0), 16, 16, []),
    292: (stretch(7, 28, 0), 28, 9, [0, 1, 2, 3]),
}

def word_expr(places, align):
    """C expression of one stored word: places = the 4 source pixels (relative to the turn's first)"""
    terms = {}
    for j, n in enumerate(places):
        b = n + align
        key = (b >> 2, (j - (b & 3)) * 8)
        terms[key] = terms.get(key, 0) | (0xff << (8 * j))
    parts = []
    for (w, shift), mask in sorted(terms.items()):
        if shift == 0:
            e, natural = 'w%d' % w, 0xffffffff
        elif shift > 0:
            e, natural = '( w%d << %d )' % (w, shift), (0xffffffff << shift) & 0xffffffff
        else:
            e, natural = '( w%d >> %d )' % (w, -shift), 0xffffffff >> -shift
        if mask != natural:
            e = '( %s & 0x%08x )' % (e, mask)
        parts.append(e)
    return ' | '.join(parts)

def function(width, align):
    places, src_pixels, turns, tail = WIDTHS[width]
    src_words = src_pixels // 4
    carry = align != 0
    name = 'NesVideo8_Line%d_%d' % (width, align)
    piece = 'video' if width == 320 else 'video2'
    o = []
    o.append('NES_HOT_IN( %s ) void %s( const PIXWORD *pSrc, uint32_t *pdwDst )' % (piece, name))
    o.append('{')
    o.append('  const uint32_t dwAdd = NesBankAdd;')
    if carry:
        o.append('  uint32_t w0 = pSrc[ 0 ];')
    o.append('')
    o.append('  for ( int nTurn = 0; nTurn < %d; ++nTurn )' % turns)
    o.append('  {')
    first = 1 if carry else 0
    last = src_words if carry else src_words - 1
    o.append('    uint32_t ' + ', '.join('w%d = pSrc[ %d ]' % (n, n) for n in range(first, last + 1)) + ';')
    dst_words = len(places) // 4
    for d in range(dst_words):
        o.append('    pdwDst[ %d ] = ( %s ) + dwAdd;' % (d, word_expr(places[4 * d:4 * d + 4], align)))
    if carry:
        o.append('    w0 = w%d;' % src_words)
    o.append('    pSrc += %d;' % src_words)
    o.append('    pdwDst += %d;' % dst_words)
    o.append('  }')
    if tail:
        if carry:
            o.append('  uint32_t w1 = pSrc[ 1 ];')
        else:
            o.append('  uint32_t w0 = pSrc[ 0 ];')
        o.append('  pdwDst[ 0 ] = ( %s ) + dwAdd;' % word_expr(tail, align))
    o.append('}')
    return '\n'.join(o)

print('/* Made by tools/gen_video8.py: not to be changed by hand. */')
print()
for width in (320, 256, 292):
    for align in range(4):
        print(function(width, align))
        print()
print('typedef void NESVIDEO8LINE( const PIXWORD *pSrc, uint32_t *pdwDst );')
print('static NESVIDEO8LINE * const apfnLine8[ NES_WIDTHS ][ 4 ] =')
print('{')
for width in (256, 292, 320):
    print('  { ' + ', '.join('NesVideo8_Line%d_%d' % (width, a) for a in range(4)) + ' },')
print('};')
