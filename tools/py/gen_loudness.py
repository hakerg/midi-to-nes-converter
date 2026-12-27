"""Generuje src/music/LoudnessTable.h: o ile sciszyc kazdy instrument, zeby proporcje w sonach byly jak w Sound Canvas VA.
Uzycie: gen_loudness.py <scva.json> <nes.json> <src/music>   (pomiary z measure_loudness.py)
Pomiar `nes` moze pochodzic z pluginu z dowolna wczesniejsza tablica: korekta dodaje sie do niej, wiec 2-3 powtorzenia
usuwaja bledy z zaokraglen glosnosci do 15 stopni. Bez tablicy w src/music zaczyna od zera."""
import json, os, re, sys
import numpy as np
KEYS = np.arange(24, 109, 12)
# Fony. Trojkata i DPCM nie da sie sciszyc ani podglosnic. W utworach (compare_channels.py) sa cichsze niz w SCVA,
# wiec cala reszta jest dopasowana bez zapasu; wyzsza wartosc podnosi pulse, pile i szum wzgledem nich.
OFFSET = 0.0
ref, nes, out = json.load(open(sys.argv[1])), json.load(open(sys.argv[2])), sys.argv[3]
table = re.findall(r'\{Wave::(\w+), (\d)', open(out + '/ProgramTable.h', encoding='utf-8').read()); path = out + '/LoudnessTable.h'
old = {}
if os.path.exists(path):
    for name, body in re.findall(r'(\w+) = \{\{(.*?)\n\}\};', open(path, encoding='utf-8').read(), re.S):
        old[name] = [[float(x) for x in re.findall(r'(-?[\d.]+)f', l)] for l in body.strip().split('\n')]
S = np.array([ref[str(p)] for p in range(128)]); N = np.array([nes[str(p)] for p in range(128)])
gain = np.array(old.get('PROGRAM_GAIN', np.zeros((128, 8))))
error, before = S + OFFSET - N, gain.copy()
for p in range(128):
    if table[p][0] in ('Pulse', 'Saw'):
        g = gain[p] + np.clip(error[p], -15, 15); mid = np.median(g[1:7]); g = np.clip(g, mid - 6, mid + 6) # poza zakresem instrumentu SCVA bywa cichy
        q = np.pad(g, 1, 'edge'); gain[p] = np.clip((q[:-2] + 2 * q[1:-1] + q[2:]) / 4, -20, 8)
# Glosnosc samych fal: potrzebna, gdy instrument gra na innej niz swoja. Wzorce to brzmienia podtrzymywane.
waves = [N[p] - before[p] for p in (56, 16, 80, 81, 38)]
drum = np.array(old['DRUM_GAIN'][0] if 'DRUM_GAIN' in old else np.zeros(61)) + np.array(ref['128']) + OFFSET - np.array(nes['128'])
loud = np.clip(S, np.median(S[:, 1:7], 1)[:, None] - 12, None)
row = lambda v: '    {' + ', '.join('%.1ff' % x for x in v) + '},'
with open(path, 'w', encoding='utf-8', newline='\n') as f:
    f.write('#pragma once\n// Plik generowany: tools/py/gen_loudness.py. Nie edytowac recznie.\n#include <array>\n\n'
            '// Kolumny: klawisze 24, 36 ... 108.\nusing LoudnessCurve = std::array<float, 8>;\n\n')
    for name, note, rows in (('PROGRAM_LOUDNESS', 'glosnosc instrumentu w Sound Canvas VA, fony (velocity i volume 100)', loud),
                             ('PROGRAM_GAIN', 'korekta dB na wlasnej fali instrumentu', gain)):
        f.write('// %s\ninline constexpr std::array<LoudnessCurve, 128> %s = {{\n%s\n}};\n\n' % (note, name, '\n'.join(row(r) + ' // %d' % i for i, r in enumerate(rows))))
    f.write('// glosnosc fal ukladu bez korekty, fony: pulse 1/8, 1/4, 1/2, pila, trojkat\ninline constexpr std::array<LoudnessCurve, 5> WAVE_LOUDNESS = {{\n%s\n}};\n\n' % '\n'.join(map(row, waves)))
    f.write('// korekta dB uderzen na kanale szumu, klawisze 27..87\ninline constexpr std::array<std::array<float, 61>, 1> DRUM_GAIN = {{\n%s\n}};\n' % row(np.clip(drum, -20, 6)))
use = [p for p in range(120) if table[p][0] in ('Pulse', 'Saw')]
e = np.median(-error[use][:, 2:6], 1); print('blad wobec SCVA przed korekta: mediana %.1f, odch. %.1f, max |%.1f| fona' % (np.median(e), e.std(), abs(e).max()))
