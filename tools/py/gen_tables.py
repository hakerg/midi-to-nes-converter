"""Generuje src/music/ProgramTable.h i src/music/SampleData.h.
Fala pochodzi z InstrumentBase.h (MidiToFamiTrackerConverter), wypelnienie z tabeli DUTY, obwiednie z calibrate_programs.py.
Uzycie: gen_tables.py <katalog konwertera> <programs.json> <katalog src/music>"""
import json, re, sys
import numpy as np
from scipy.optimize import minimize

conv, cal, out = sys.argv[1:4]
src = open(conv + '/InstrumentBase.h', encoding='utf-8').read()
P = json.load(open(cal))
wave = {}
for m in re.finditer(r'gm\[(\d+)\] = \{ Preset\((\w+), ([\w.]+), \w+(?:, (\w+))?', src):
    wave[int(m[1])] = (m[2], m[3], m[4] or '')
SLOW = 100 # ms
def slow(curves):
    """Wolny atak: czas do polowy glosnosci nie mowi, kiedy dzwiek osiaga szczyt ani czy potem cichnie (pad 93 narastal dwa razy
    dluzej niz w SCVA i konczyl 12 dB za glosno). Dopasowuje wiec cala krzywa z Program.h do pierwszych 2,4 s nagrania."""
    t = np.arange(49) * .05 + .01; w = np.where(t < 1.2, 1., .4); w[0] = .3; ref = []
    for k, c in curves.items():
        pw = 10 ** (np.array(c['env'][:49]) / 10); q = np.convolve(np.pad(pw, 2, 'edge'), np.ones(5) / 5, 'valid') # 250 ms: bez dudnien chorusa
        q[0], q[1] = pw[0], pw[:3].mean(); ref.append((2 ** ((int(k) - 60) / 24), np.maximum(10 * np.log10(q / q.max()), -30)))
    def error(x):
        a, d1, kn, d2 = np.abs(x) * (100, 10, -10, 10); e = []; s = np.maximum(0, t - a * .002)
        for k, v in ref:
            first = -d1 * k * s; knee = -kn / (d1 * k) if d1 > 0 else 0
            m = 20 * np.log10(np.clip(t / (max(a, .5) * .002), .03, 1)) + np.where(first > kn, first, kn - d2 * k * (s - knee))
            d = np.maximum(m, -30) - v; d -= np.average(d, weights=w); e.append(np.sqrt(np.average(d ** 2, weights=w)))
        return np.mean(e)
    flat = min((error((a / 100, 0, 0, 0)), a) for a in range(20, 1205, 5))
    best = min((minimize(error, (a, 1, kn, .2), method='Nelder-Mead', options=dict(maxiter=1500, xatol=1e-3, fatol=1e-4)) for a in (.5, 1, 2, 3, 5) for kn in (.3, .9)), key=lambda z: z.fun)
    return (flat[1], 0, 0, 0) if flat[0] < best.fun + .35 else tuple(np.abs(best.x) * (100, 10, -10, 10))
rows = []
for i in range(128):
    ks = [k for k in ('48', '60', '72') if P[str(i)][k]['peak'] > -70]
    if not ks: rows.append((i, 5, 0, 0, 0, 200)); continue
    q = []
    for k in ks:
        c = P[str(i)][k]; e = np.array(c['env'][:49]); t = np.arange(len(e)) * .05
        pk = int(np.argmax(e[:20])); lv = lambda a, b: float(np.mean(e[a:b])) - e[pk]
        a1 = pk + 6; a2 = min(48, pk + 36)
        knee = min(0., lv(a1 - 1, a1 + 2)); r1 = -knee / .3
        end = lv(a2 - 2, a2 + 1); r2 = max(0., (knee - end) / ((a2 - a1) * .05))
        q.append((c['attack'], r1, knee, r2, min(600., max(15., c['release']))))
    at, r1, kn, r2, rel = np.median(q, 0)
    if r2 < 4: r2 = 0
    if r2 == 0 and kn > -7: r1 = kn = 0       # brzmienie podtrzymywane; dudnienia chorusa pomijamy
    r2 = min(60, r2)
    if at >= SLOW: at, r1, kn, r2 = slow({k: P[str(i)][k] for k in ks})
    rows.append((i, at, r1, kn, r2, rel))
W = {'PULSE': 'Pulse', 'TRIANGLE': 'Triangle', 'SAWTOOTH': 'Saw', 'NOISE': 'Noise', 'DPCM': 'Dpcm'}
# Wypelnienie pulse programow 0..127, po rodzinie GM w slowie: 1 = 12,5%, 3 = 25%, 7 = 50%.
# Dobrane na 455 utworach. GroovaScore woli waskie w wysokich rejestrach i 25% w oktawie 48-59, a miedzy instrumentami
# o podobnym rejestrze nie rozroznia. Warunki: kazda szerokosc gra co najmniej 15% czasu, w utworze jak najwiecej roznych,
# 50% tylko tam, gdzie daje je konwerter.
DUTY = ''.join('''11311331 37131171 13313111 13131313 11111111 71311371 11773111 13113333
          11313131 37117117 71113131 71371111 33313131 13333171 31311111 11111111'''.split())
with open(out + '/ProgramTable.h', 'w', encoding='utf-8', newline='\n') as f:
    f.write('#pragma once\n// Plik generowany: tools/py/gen_tables.py. Nie edytowac recznie.\n#include "Program.h"\n#include <array>\n\n'
            '// fala, wypelnienie (skala VRC6: n+1/16), atak ms, spadek1 dB/s, kolano dB, spadek2 dB/s, zanik dB/s\n'
            'inline constexpr std::array<Program, 128> PROGRAM_TABLE = {{\n')
    for i, at, r1, kn, r2, rel in rows:
        w = wave.get(i); wv, du = W[w[0]] if w else 'None', int(DUTY[i])
        if wv == 'Triangle' and at >= SLOW: wv = 'Pulse' # trojkat nie ma glosnosci, wiec nie narasta
        f.write('    {Wave::%s, %d, %.1ff, %.1ff, %.1ff, %.1ff, %.1ff}, // %d\n' % (wv, du, at, r1, kn, r2, rel, i))
    f.write('}};\n')
sb = open(conv + '/SampleBase.h', encoding='utf-8').read()
sb = '\n'.join(l for l in sb.splitlines() if not l.strip().startswith('//'))
arr = [(m[1], [int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{2})', m[2])]) for m in re.finditer(r'addDpcmSample\(L"([^"]+)",\s*\{([^}]*)\}', sb)]
name = lambda s: re.sub(r'\W', '_', s.replace('#', 's')).upper()
with open(out + '/SampleData.h', 'w', encoding='utf-8', newline='\n') as f:
    f.write('#pragma once\n// Plik generowany: tools/py/gen_tables.py. Probki DPCM z MidiToFamiTrackerConverter/SampleBase.h.\n#include <cstdint>\n#include <span>\n\nnamespace samples {\n')
    for n, d in arr:
        f.write('inline constexpr uint8_t %s[%d] = {\n' % (name(n), len(d)))
        for i in range(0, len(d), 32): f.write('    ' + ','.join(map(str, d[i:i + 32])) + ',\n')
        f.write('};\n')
    for pre, v in (('TIMPANI', [n for n, _ in arr if n.startswith('Timpani')]), ('HIT', [n for n, _ in arr if n.startswith('Hit')])):
        f.write('inline constexpr std::span<const uint8_t> %s_SET[] = {%s};\n' % (pre, ', '.join(map(name, v))))
    f.write('} // namespace samples\n')
print([(n, len(d)) for n, d in arr])
