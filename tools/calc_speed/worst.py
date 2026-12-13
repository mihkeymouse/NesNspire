#!/usr/bin/env python3
"""Worst frames of the last tests/speed.sh run: for every scene of build/speed/*.396.out and *.132.out, the
average, the slowest 1% and the single slowest frame in ms, and what is left of a 120 fps frame (8.33 ms) at the
slowest one. 288 MHz (a CX II at its lower clock) is the 396 MHz model's cycles at 288 MHz: memory is no slower
there, so the real figure is a little better.
  tools/calc_speed/worst.py [build/speed]"""
import sys, glob, os
d = sys.argv[1] if len(sys.argv) > 1 else 'build/speed'
def frames(path):
    for l in open(path):
        if l.startswith('frames '):
            return [int(x) for x in l.split()[1:]]
    return []
print('%-12s %6s | %21s | %21s | %21s' % ('scene', 'frames', '396 MHz avg/1%/worst', '288 MHz avg/1%/worst', '132 MHz avg/1%/worst'))
worst = {396: 0, 288: 0, 132: 0}
order = [l.split('|')[0].strip() for l in open('tests/scenes.txt') if l.strip() and not l.startswith('#')]
for name in order:
    a, b = os.path.join(d, name + '.396.out'), os.path.join(d, name + '.132.out')
    if not (os.path.exists(a) and os.path.exists(b)): continue
    f396, f132 = frames(a), frames(b)
    if not f396 or not f132: continue
    def stats(f, khz):
        s = sorted(f)
        return sum(f) / len(f) / khz, s[int(len(s) * 0.99)] / khz, s[-1] / khz
    cols = []
    for mhz, f in ((396, f396), (288, f396), (132, f132)):
        avg, p99, mx = stats(f, mhz * 1e3)
        worst[mhz] = max(worst[mhz], mx)
        cols.append('%5.2f %6.2f %6.2f%s' % (avg, p99, mx, ' ' if mx <= 8.33 else '!'))
    print('%-12s %6d | %s | %s | %s' % (name, len(f396), cols[0], cols[1], cols[2]))
print('slowest frame anywhere: %.2f ms at 396 MHz (%.0f fps), %.2f ms at 288 MHz (%.0f fps), %.2f ms at 132 MHz (%.0f fps); 120 fps is 8.33 ms' %
      (worst[396], 1000 / worst[396], worst[288], 1000 / worst[288], worst[132], 1000 / worst[132]))
