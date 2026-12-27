"""Generuje src/music/ProgramTable.h i src/music/SampleData.h.
Fala i wypelnienie pochodza z InstrumentBase.h (MidiToFamiTrackerConverter), obwiednie z calibrate_programs.py.
Uzycie: gen_tables.py <katalog konwertera> <programs.json> <katalog src/music>"""
import json, re, sys
import numpy as np

conv, cal, out = sys.argv[1:4]
src = open(conv + '/InstrumentBase.h', encoding='utf-8').read()
P = json.load(open(cal))
wave = {}
for m in re.finditer(r'gm\[(\d+)\] = \{ Preset\((\w+), ([\w.]+), \w+(?:, (\w+))?', src):
    wave[int(m[1])] = (m[2], m[3], m[4] or '')
med = np.median([P[str(i)]['60']['loud'] for i in range(112)])
rows = []
for i in range(128):
    ks = [k for k in ('48', '60', '72') if P[str(i)][k]['peak'] > -70]
    if not ks: rows.append((i, 0, 5, 0, 0, 0, 200, 2)); continue
    q = []
    for k in ks:
        c = P[str(i)][k]; e = np.array(c['env'][:49]); t = np.arange(len(e)) * .05
        pk = int(np.argmax(e[:20])); lv = lambda a, b: float(np.mean(e[a:b])) - e[pk]
        a1 = pk + 6; a2 = min(48, pk + 36)
        knee = min(0., lv(a1 - 1, a1 + 2)); r1 = -knee / .3
        end = lv(a2 - 2, a2 + 1); r2 = max(0., (knee - end) / ((a2 - a1) * .05))
        rel = max(60., min(400., (c['env'][48] - c['env'][53]) / .25 if c['env'][48] > -80 else 200.))
        q.append((c['loud'] - med, c['attack'], r1, knee, r2, rel, c['cent']))
    g, at, r1, kn, r2, rel, ce = np.median(q, 0)
    if r2 < 4: r2 = 0
    if r2 == 0 and kn > -7: r1 = kn = 0       # brzmienie podtrzymywane; dudnienia chorusa pomijamy
    rows.append((i, max(-5, min(5, g)), min(120, at), r1, kn, min(60, r2), rel, ce))
W = {'PULSE': 'Pulse', 'TRIANGLE': 'Triangle', 'SAWTOOTH': 'Saw', 'NOISE': 'Noise', 'DPCM': 'Dpcm'}
D = {'PULSE_12': 1, 'PULSE_25': 3, 'PULSE_50': 7, '': 3}
with open(out + '/ProgramTable.h', 'w', encoding='utf-8', newline='\n') as f:
    f.write('#pragma once\n// Plik generowany: tools/py/gen_tables.py. Nie edytowac recznie.\n#include "Program.h"\n#include <array>\n\n'
            '// fala, wypelnienie (skala VRC6: n+1/16), glosnosc dB, atak ms, spadek1 dB/s, kolano dB, spadek2 dB/s, zanik dB/s, jasnosc\n'
            'inline constexpr std::array<Program, 128> PROGRAM_TABLE = {{\n')
    for i, g, at, r1, kn, r2, rel, ce in rows:
        w = wave.get(i); wv, du = (W[w[0]], D.get(w[2], 3)) if w else ('None', 3)
        f.write('    {Wave::%s, %d, %.1ff, %.1ff, %.1ff, %.1ff, %.1ff, %.1ff, %.1ff}, // %d\n' % (wv, du, g, at, r1, kn, r2, rel, ce, i))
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
