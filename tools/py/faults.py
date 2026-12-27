"""Liczy slyszalne usterki na minute w tym, co graja kanaly NES (z `trace`). 0 = brzmi czysto.
Nie nagradza liczby zagranych nut ani podobienstwa do oryginalu: partia pominieta w calosci to nie usterka.
  barwa     - linia zmienia fale albo wypelnienie miedzy kolejnymi nutami
  migotanie - linia raz gra, raz milknie, choc w MIDI trwa bez przerwy
  wtracenia - obca nuta w srodku linii na tym samym kanale NES
  uciete    - nuta przerwana przed polowa, choc jej linia w MIDI jeszcze trwa
  spoznione - nuta wchodzi po ataku
  melodia   - brak nuty, ktora jest najwyzsza i jedna z najglosniejszych w calym utworze w tej chwili
  bas       - brak najnizszej
  akord     - z dwoch kolejnych akordow partii, w MIDI rownie licznych, jeden gra mniej glosow niz drugi
Linia = najwyzszy albo najnizszy glos kanalu MIDI. Usterka wazy tyle, ile glosnosc nuty wzgledem najglosniejszej w poblizu.
Uzycie: faults.py <trace.exe> <lista> [ile] [params.txt...] [--each]"""
import bisect, os, subprocess, sys, tempfile
from concurrent.futures import ProcessPoolExecutor
from collections import defaultdict
import numpy as np
NAMES = ['barwa', 'migotanie', 'wtracenia', 'uciete', 'spoznione', 'melodia', 'bas', 'akord', 'RAZEM', 'glosow']

def distance(a, b):
    if a == b: return 0.0
    if a > 7 or b > 7: return 1.0
    return min(1.0, abs(a - b) / 4)

def read(path):
    N, V = {}, []
    for l in open(path):
        x = l.strip().split(',')
        if x[0] == 'note': N[int(x[1])] = (int(x[2]), int(x[3]), float(x[4]), float(x[5]), float(x[8]))
        else: V.append((int(x[1]), int(x[2]), float(x[3]), float(x[4]), int(x[5]), float(x[6])))
    return N, [v for v in V if v[1] in N]

def analyse(path, events=None):
    N, V = read(path)
    if not N: return None
    sec = defaultdict(lambda: -99.0)
    for c, k, s, e, l in N.values():
        for t in range(int(s), int(e) + 1): sec[t] = max(sec[t], l)
    w = {i: 2 ** ((n[4] - max(sec[int(n[2]) + d] for d in (-1, 0, 1))) / 10) for i, n in N.items()}
    out = np.zeros(8)
    def fault(k, i, x=1.0):
        out[k] += w[i] * x
        if events is not None and x > 0: events.append((N[i][2], NAMES[k], N[i][0], N[i][1], round(w[i] * x, 2)))
    first, dur, tone = {}, defaultdict(float), {}
    for v, i, s, e, t, a in V:
        if a <= 0: continue
        first.setdefault(i, s); dur[i] += min(e, max(N[i][3], s)) - s
        if i in tone and tone[i] != t: fault(0, i, distance(tone[i], t))
        tone[i] = t
    # nuty slyszane dzieki unisonowi w innej partii nie sa ani zagrane, ani brakujace
    at = defaultdict(list)
    for i in first: at[N[i][1]].append(N[i][2])
    for l in at.values(): l.sort()
    def covered(i):
        l = at[N[i][1]]; j = bisect.bisect_left(l, N[i][2] - .2)
        return i not in first and j < len(l) and l[j] < N[i][2] + .2
    parts = defaultdict(list)
    for i, n in N.items():
        if n[3] - n[2] > .03: parts[n[0]].append(i)
    for ids in parts.values():
        ids.sort(key=lambda i: N[i][2]); lines = []
        for sign in (1, -1):
            line, held = [], []
            for i in ids:
                s = N[i][2]; held = [j for j in held if N[j][3] > s + .06] + [i]
                chord = [j for j in ids[bisect.bisect_left(ids, s - .03, key=lambda j: N[j][2]):bisect.bisect_right(ids, s + .03, key=lambda j: N[j][2])]]
                if all(sign * N[i][1] >= sign * N[j][1] for j in held + chord): line.append(i)
            lines.append(line)
        if lines[0] == lines[1]: lines.pop()
        chords = []
        for i in ids:
            if N[i][3] - N[i][2] <= .1: continue
            if chords and N[i][2] - N[chords[-1][0]][2] < .03: chords[-1].append(i)
            else: chords.append([i])
        for a, b in zip(chords, chords[1:]):
            if len(a) != len(b) or len(a) < 2 or N[b[0]][2] - max(N[i][3] for i in a) > 1.0: continue
            p, q = (sum(i in first or covered(i) for i in c) for c in (a, b))
            if p and q and p != q: # utrata calej harmonii razi bardziej niz jednego z kilku skladnikow
                fault(7, max((i for i in (a if p < q else b) if i not in first and not covered(i)), key=w.get), 1.0 if min(p, q) == 1 else .3)
        done = set(); flicker = [defaultdict(list) for _ in lines]
        for x, line in enumerate(lines):
            for i, j in zip(line, line[1:]):
                if N[j][2] - N[i][3] > 1.0: continue
                share = 1.0 / len(lines)
                if i in tone and j in tone:
                    if tone[i] != tone[j] and (i, j) not in done: fault(0, j, share * distance(tone[i], tone[j]))
                    done.add((i, j))
                elif (i in first) != (j in first) and not covered(i) and not covered(j):
                    m = i if j in first else j; flicker[x][N[m][2] // 4].append(m)
        # partia na jednym kanale prowadzi tylko jeden ze skrajnych glosow, wiec liczy sie ten spokojniejszy
        for t in set().union(*flicker):
            for m in min((f[t] if t in f else [] for f in flicker), key=lambda l: sum(w[m] for m in l)): fault(1, m)
    # skrajne glosy calego utworu: tylko te sluch na pewno sledzi
    order = sorted((i for i, n in N.items() if n[3] - n[2] > .06), key=lambda i: N[i][2]); starts = [N[i][2] for i in order]; held = []
    for x, i in enumerate(order):
        n = N[i]; held = [j for j in held if N[j][3] > n[2] + .06]
        near = held + order[x:bisect.bisect_right(starts, n[2] + .03)] + order[bisect.bisect_left(starts, n[2] - .03):x]; held.append(i)
        if w[i] < .6 or i in first or covered(i): continue
        loud = [N[j][1] for j in near if w[j] >= .6]
        if n[1] >= max(loud): fault(5, i)
        elif n[1] <= min(loud) and n[1] < 55: fault(6, i)
    by = defaultdict(list)
    for v in V: by[v[0]].append(v)
    for l in by.values():
        for p, q, r in zip(l, l[1:], l[2:]):
            c = [N[k[1]][0] for k in (p, q, r)]
            if c[0] == c[2] != c[1] and r[2] - p[3] < 1.0: fault(2, q[1])
    for i, s in first.items():
        n = N[i]
        if dur[i] < .5 * (n[3] - n[2]) and n[3] - n[2] > .15: fault(3, i)
        if s - n[2] > .03: fault(4, i)
    minutes = max(n[3] for n in N.values()) / 60
    out /= minutes
    return [*out, out.sum(), sum(dur.values()) / minutes / 60]

def one(a):
    exe, f, par = a; fd, t = tempfile.mkstemp('.csv'); os.close(fd)
    try:
        subprocess.run([exe, f, t] + ([par] if par else []), check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60)
        return analyse(t)
    except Exception: return None
    finally: os.remove(t)

if __name__ == '__main__':
    each = '--each' in sys.argv; argv = [a for a in sys.argv if a != '--each']
    exe, lst = os.path.abspath(argv[1]), argv[2]; k = int(argv[3]) if len(argv) > 3 else 60
    fs = [l.split('\t')[0].strip() for l in open(lst, encoding='utf-8') if l.strip()][:k]
    print(' ' * 14 + '  '.join('%9s' % n for n in NAMES))
    with ProcessPoolExecutor(12) as p:
        for par in argv[4:] or [None]:
            r = [(f, x) for f, x in zip(fs, p.map(one, [(exe, f, par) for f in fs])) if x]
            m = np.array([x for _, x in r]); name = os.path.basename(par)[:14] if par else 'domyslne'
            print('%-14s' % name + '  '.join('%9.1f' % v for v in m.mean(0)), ' mediana %.1f  p90 %.1f  n %d' % (np.median(m[:, 8]), np.quantile(m[:, 8], .9), len(r)))
            if each:
                for f, x in sorted(r, key=lambda q: -q[1][8]): print('  %7.1f  %s  %s' % (x[8], ' '.join('%6.1f' % v for v in x[:8]), os.path.basename(f)[:70]))
