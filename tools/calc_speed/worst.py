#!/usr/bin/env python3
"""Worst frames of the last tests/speed.sh run: for every scene of build/speed/*.396.out and *.132.out, the
average, the slowest 1% and the single slowest frame in ms, and what is left of a 120 fps frame (8.33 ms) at the
slowest one. 288 MHz (a CX II at its lower clock) is the 396 MHz model's cycles at 288 MHz: memory is no slower
there, so the real figure is a little better.
  tools/calc_speed/worst.py [build/speed]"""
import sys, glob, os
d = sys.argv[1] if len(sys.argv) > 1 else 'build/speed'
# GROUP=n: the run drew one frame in n (SKIP=n-1 tests/speed.sh): a "frame" is then n game frames, one of them
# drawn, and the limit n frames of 120 fps
GROUP = int(os.environ.get('GROUP', '1'))
LIMIT = 8.333 * GROUP
def frames(path):
    for l in open(path):
        if l.startswith('frames '):
            f = [int(x) for x in l.split()[1:]]
            # every window of GROUP frames in a row
            return [sum(f[i:i + GROUP]) for i in range(len(f) - GROUP + 1)]
    return []
print('%-12s %6s | %27s | %27s | %27s' % ('scene', 'frames', '396: avg  1%  0.1%  worst', '288: avg  1%  0.1%  worst', '132: avg  1%  0.1%  worst'))
worst = {396: 0, 288: 0, 132: 0}
order = [l.split('|')[0].strip() for l in open(os.environ.get('SCENES', 'tests/scenes.txt')) if l.strip() and not l.startswith('#')]
for name in order:
    a, b = os.path.join(d, name + '.396.out'), os.path.join(d, name + '.132.out')
    if not (os.path.exists(a) and os.path.exists(b)): continue
    f396, f132 = frames(a), frames(b)
    if not f396 or not f132: continue
    def stats(f, khz):
        s = sorted(f)
        return sum(f) / len(f) / khz, s[int(len(s) * 0.99)] / khz, s[min(len(s) - 1, int(len(s) * 0.999))] / khz, s[-1] / khz
    cols = []
    for mhz, f in ((396, f396), (288, f396), (132, f132)):
        avg, p99, p999, mx = stats(f, mhz * 1e3)
        worst[mhz] = max(worst[mhz], mx)
        cols.append('%5.2f %6.2f %6.2f %6.2f%s' % (avg, p99, p999, mx, ' ' if mx <= LIMIT else '!'))
    print('%-12s %6d | %s | %s | %s' % (name, len(f396), cols[0], cols[1], cols[2]))
print('slowest frame anywhere: %.2f ms at 396 MHz (%.0f fps), %.2f ms at 288 MHz (%.0f fps), %.2f ms at 132 MHz (%.0f fps); the limit for 120 fps is %.2f ms' %
      (worst[396], GROUP * 1000 / worst[396], worst[288], GROUP * 1000 / worst[288], worst[132], GROUP * 1000 / worst[132], LIMIT))
