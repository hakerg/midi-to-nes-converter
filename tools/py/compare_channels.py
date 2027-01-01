"""Czy proporcje glosnosci miedzy kanalami prawdziwych utworow sa jak w Sound Canvas VA? Kazdy kanal gra solo.
Uzycie: compare_channels.py <vsthost64.exe> <scva.dll> <lista utworow> <ile> <NesVrc6Export.exe>...
Wynik: odchylenie od SCVA w fonach (10 fonow = 2 razy glosniej w sonach) po odjeciu sredniej utworu."""
import collections, os, re, sys
os.environ.update(OPENBLAS_NUM_THREADS='1', OMP_NUM_THREADS='1')
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
import numpy as np
from mosqito.sq_metrics import loudness_zwst
from vst_host import synth, GS_RESET, events_of
SECONDS, SR = 20, 48000

def phon(x, spl):  # srednia sonow z odcinkow po 0.5 s
    x = np.asarray(x, float) * 2e-5 * 10 ** (spl / 20); parts = x[:len(x) // (SR // 2) * (SR // 2)].reshape(-1, SR // 2)
    n = float(np.mean([loudness_zwst(q, SR, field_type='diffuse')[0] if np.sqrt(np.mean(q ** 2)) > 2e-6 else 0. for q in parts])); return 40 + 10 * np.log2(max(n, .05))

def solo(events, ch):
    keep = [(t + .3, b) for t, b in events if b[0] < 0xF0 and b[0] & 15 == ch and not (b[0] >> 4 == 11 and b[1] in (91, 93))]
    return [(0, GS_RESET), (.2, [0xB0 | ch, 91, 0]), (.2, [0xB0 | ch, 93, 0])] + keep + [(SECONDS + .3, [0xB0 | ch, 120, 0])]

def record(host, dll, delay, jobs):
    with synth(host, dll, SR, timeout=900) as h:
        return [h.play(j, SECONDS + .6 + delay).mean(1)[int((.3 + delay) * SR):] for j in jobs]

if __name__ == '__main__':
    host, ref, lst, count, *dlls = sys.argv[1:]; songs = [l.split('\t')[0].strip() for l in open(lst, encoding='utf-8')]
    songs = songs[::max(1, len(songs) // int(count))][:int(count)]; jobs, info = [], []
    src = os.path.join(os.path.dirname(__file__), '../../src/music/ProgramTable.h'); waves = re.findall(r'\{Wave::(\w+)', open(src, encoding='utf-8').read())
    for s, f in enumerate(songs):
        ev = events_of(f, SECONDS)[0]; prog = [0] * 16; use = collections.defaultdict(collections.Counter)
        for t, b in ev:
            if b[0] >> 4 == 12: prog[b[0] & 15] = b[1]
            if b[0] >> 4 == 9 and b[2]: use[b[0] & 15][128 if b[0] & 15 == 9 else prog[b[0] & 15]] += 1
        for ch, c in use.items():
            if sum(c.values()) >= 12: jobs.append(solo(ev, ch)); info.append((s, c.most_common(1)[0][0]))
    with ThreadPoolExecutor(1 + len(dlls)) as t, ProcessPoolExecutor(8) as pool:
        runs = [t.submit(record, host, ref, 0, jobs)] + [t.submit(record, host, os.path.abspath(d), 0, jobs) for d in dlls]
        L = [np.array(list(pool.map(phon, r.result(), [97.4 if i == 0 else 95.6] * len(jobs)))) for i, r in enumerate(runs)]
    song, kind = np.array([i[0] for i in info]), np.array(['perkusja' if p == 128 else waves[p] for _, p in info])
    for name, l in zip(dlls, L[1:]):
        d = l - L[0]; free = np.isin(kind, ('Pulse', 'Saw'))
        for s in set(song): d[song == s] -= np.median(d[(song == s) & free]) if (free & (song == s)).any() else np.median(d[song == s])
        print(os.path.basename(name), '| kanaly pulse/saw: sredni blad %.1f fona, 90%% ponizej %.1f' % (np.abs(d[free]).mean(), np.quantile(np.abs(d[free]), .9)),
              '|', ', '.join('%s %+.1f (%d)' % (k, np.median(d[kind == k]), (kind == k).sum()) for k in sorted(set(kind))))
        order = np.argsort(d); print('   skrajne (instrument, blad, fony SCVA):', [(info[i][1], round(float(d[i]), 1), round(float(L[0][i]))) for i in [*order[:5], *order[-8:]]])
        prog = np.array([p for _, p in info]); groups = (('smyczki', range(40, 52)), ('chory', range(52, 56)), ('pady', range(88, 96)), ('fortepiany', range(0, 8)), ('gitary', range(24, 32)), ('dete', range(56, 80)), ('lead', range(80, 88)))
        print('   mediana wg rodziny:', ', '.join('%s %+.1f (%d)' % (g, np.median(d[m]), m.sum()) for g, r in groups if (m := np.isin(prog, r) & free).any()))
