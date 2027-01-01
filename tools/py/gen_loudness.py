"""Generuje src/music/LoudnessTable.h: o ile sciszyc kazdy instrument, zeby proporcje w sonach byly jak w Sound Canvas VA.
Uzycie: gen_loudness.py <scva.json> <nes.json> <src/music> <usage.json>   (pomiary z measure_loudness.py, usage z usage.py)
Zamiast <nes.json> mozna podac '-': korekty zostaja, odswieza sie tylko reszta. Pomiary z --drums zmieniaja tylko perkusje.
Pomiar `nes` moze pochodzic z konwertera z dowolna wczesniejsza tablica: korekta dodaje sie do niej, wiec 2-3 powtorzenia
usuwaja bledy z zaokraglen glosnosci do 15 stopni. Bez tablicy w src/music zaczyna od zera."""
import json, os, re, sys
import numpy as np
from measure_loudness import KITS, NOISE
KEYS = np.arange(24, 109, 12)
# Fony. Trojkata nie da sie sciszyc ani podglosnic. W utworach (compare_channels.py) sa cichsze niz w SCVA,
# wiec cala reszta jest dopasowana bez zapasu; wyzsza wartosc podnosi pulse, pile i szum wzgledem nich.
OFFSET = 0.0
# Uderzenie ma miec tyle fonow, ile w SCVA, ale najwyzej o tyle dB wyzszy poziom K: czysty niski dzwiek ma malo fonow, wiec bez tego
# ograniczenia zagluszalby utwor sama energia.
SPARE = 3.0
ref, nes, out, usage = json.load(open(sys.argv[1])), {} if sys.argv[2] == '-' else json.load(open(sys.argv[2])), sys.argv[3], json.load(open(sys.argv[4]))
table = re.findall(r'\{Wave::(\w+), (\d)', open(out + '/ProgramTable.h', encoding='utf-8').read()); path = out + '/LoudnessTable.h'
old = {}
if os.path.exists(path):
    for name, body in re.findall(r'(\w+) = \{\{(.*?)\n\}\};', open(path, encoding='utf-8').read(), re.S):
        old[name] = [[float(x) for x in re.findall(r'(-?[\d.]+)f', l)] for l in body.strip().split('\n')]
S = np.array([ref[str(p)] if str(p) in ref else old['PROGRAM_LOUDNESS'][p] for p in range(128)]); N = np.array([nes.get(str(p), S[p] + OFFSET) for p in range(128)]) # niezmierzone zostaja bez zmian
gain = np.array(old.get('PROGRAM_GAIN', np.zeros((128, 8))))
error, before = S + OFFSET - N, gain.copy()
for p in NOISE: # jak uderzenia nizej
    if 'K%d' % p in nes: error[p] = np.minimum(error[p], np.array(ref['K%d' % p]) - np.array(nes['K%d' % p]) + SPARE)
    sounding = np.nonzero(S[p] > 20)[0]; error[p] = np.interp(np.arange(8), sounding, error[p][sounding]) # np. kotly nie maja w SCVA gornych oktaw
for p in range(128):
    if str(p) in nes and (table[p][0] in ('Pulse', 'Saw') or p in NOISE): # te gra szum albo DPCM
        g = gain[p] + np.clip(error[p], -15, 15); mid = np.median(g[1:7][S[p][1:7] > 20]); g = np.clip(g, mid - 6, mid + 6) # poza zakresem instrumentu SCVA bywa cichy
        # Uwaga: korekty w tablicy sa dopasowane do 22 wysokosci (co 4 poltony), bo same dzwieki C myla: fortepian ma w SCVA na C4 dolek o 2-3 fony.
        gain[p] = np.clip(g, -20, 8) # bez wygladzania: ono samo dawalo do 5 fonow bledu na skrajnych oktawach
# Glosnosc samych fal: potrzebna, gdy instrument gra na innej niz swoja. Pierwszy raz wedlug brzmien podtrzymywanych. Krzywe w tablicy
# sa dokladniejsze (dopasowane do 36 instrumentow, z ktorych kazdy gral na kazdej szerokosci), wiec zostaja.
waves = old['WAVE_LOUDNESS'] if 'WAVE_LOUDNESS' in old else [N[p] - before[p] for p in (56, 16, 80, 81, 38)]
# Werbel i talerze graja na szumie i DPCM naraz: pomiar i korekta obejmuja calosc, a proporcje warstw ustala DrumMap.h.
drum = np.array(old['DRUM_GAIN'] if len(old.get('DRUM_GAIN', ())) == len(KITS) else np.zeros((len(KITS), 61)))
errors = {k: np.minimum(*(np.array(ref[a + str(128 + k)]) - np.array(nes[a + str(128 + k)]) + more for a, more in (('', 0), ('K', SPARE)))) for k in KITS} if nes else {}
if nes: drum += [errors[k] for k in KITS]
loud = np.clip(S, np.median(S[:, 1:7], 1)[:, None] - 12, None)
# Waznosc: o ile instrument jest glosniejszy od przecietnego na tej samej wysokosci, tam, gdzie zwykle gra. Dzieki temu
# niski bas, cichy w fonach tylko dlatego, ze jest niski, nie traci na waznosci.
typical = np.median(S[:120], 0)
weight = np.ravel(old['PROGRAM_IMPORTANCE']) if '0' not in ref else np.clip([np.mean([np.interp(k, KEYS, S[p] - typical) for k in usage[str(p)]['keys'][1:4]]) for p in range(128)], -5, 5)
row = lambda v: '    {' + ', '.join('%.1ff' % x for x in v) + '},'
with open(path, 'w', encoding='utf-8', newline='\n') as f:
    f.write('#pragma once\n// Plik generowany: tools/py/gen_loudness.py. Nie edytowac recznie.\n#include <array>\n\n'
            '// Kolumny: klawisze 24, 36 ... 108.\nusing LoudnessCurve = std::array<float, 8>;\n\n')
    for name, note, rows in (('PROGRAM_LOUDNESS', 'glosnosc instrumentu w Sound Canvas VA, fony (velocity i volume 100)', loud),
                             ('PROGRAM_GAIN', 'korekta dB na wlasnej fali instrumentu', gain)):
        f.write('// %s\ninline constexpr std::array<LoudnessCurve, 128> %s = {{\n%s\n}};\n\n' % (note, name, '\n'.join(row(r) + ' // %d' % i for i, r in enumerate(rows))))
    f.write('// waznosc instrumentu, dB: glosnosc wobec przecietnego na tych samych wysokosciach\ninline constexpr std::array<float, 128> PROGRAM_IMPORTANCE = {{\n%s\n}};\n\n' % '\n'.join('    ' + ' '.join('%.1ff,' % x for x in weight[i:i + 16]) for i in range(0, 128, 16)))
    f.write('// glosnosc fal ukladu bez korekty, fony: pulse 1/8, 1/4, 1/2, pila, trojkat\ninline constexpr std::array<LoudnessCurve, 5> WAVE_LOUDNESS = {{\n%s\n}};\n\n' % '\n'.join(map(row, waves)))
    f.write('// korekta dB uderzen; wiersze jak drums::Kit, klawisze 27..87\ninline constexpr std::array<std::array<float, 61>, %d> DRUM_GAIN = {{\n%s\n}};\n' % (len(KITS), '\n'.join(map(row, np.clip(drum, -22, 6)))))
use = [p for p in range(120) if table[p][0] in ('Pulse', 'Saw')]
e = np.median(-error[use][:, 2:6], 1)
if '56' in nes: print('blad wobec SCVA przed korekta: mediana %.1f, odch. %.1f, max |%.1f| fona' % (np.median(e), e.std(), abs(e).max()))
if nes: 
    for k in KITS:
        d = -errors[k]; print('zestaw %d przed korekta, dB wobec celu: mediana |%.1f|, najgorsze' % (k, np.median(abs(d))), {int(q) + 27: round(float(d[q]), 1) for q in np.argsort(-abs(d))[:8]})
