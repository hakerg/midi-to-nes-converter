"""Mierzy, czy kanaly NES graja spojne linie (na wynikach `trace`), a nie ile nut udalo sie zmiescic.
  wtracenia - nuta jednej partii wcisnieta miedzy bliskie nuty innej na tym samym kanale NES
  barwa     - kolejne nuty jednoglosowej partii na kanalach o innej fali
  dziury    - nuta pominieta, choc sasiednie nuty tej samej partii graja
  uciete    - nuta przerwana przed polowa dlugosci
  spoznione - nuta wchodzaca po ataku
Uzycie: lines.py <trace.exe> <lista> [ile utworow] [params.txt...]; bez parametrow: domyslne"""
import os, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from collections import defaultdict
import numpy as np
NAMES = ['wtracenia', 'barwa', 'dziury', 'uciete', 'spoznione', 'zagrane']

def measure(path):
    N, V = {}, defaultdict(list)
    for l in open(path):
        x = l.split(',')
        if x[0] == 'note': N[int(x[1])] = (int(x[2]), int(x[3]), float(x[4]), float(x[5]))
        else: V[int(x[1])].append((float(x[3]), float(x[4]), int(x[2])))
    first, dur, late, mix, seen = {}, defaultdict(float), 0, 0, 0
    for v, s in V.items():
        s = [(a, b, i) for a, b, i in s if i in N]
        for a, b, i in s:
            first.setdefault(i, (a, v)); dur[i] += b - a
        for p, q, r in zip(s, s[1:], s[2:]):
            seen += 1; c = [N[k[2]][0] for k in (p, q, r)]
            mix += c[0] == c[2] != c[1] and r[0] - p[1] < 1.0
    late = sum(a - N[i][2] > .03 for i, (a, v) in first.items())
    cut = sum(dur[i] < .5 * (N[i][3] - N[i][2]) for i in first)
    kind = lambda v: 0 if v < 4 else v
    parts = defaultdict(list); hop = pairs = holes = trip = 0
    for i, n in N.items(): parts[n[0]].append((n[2], i))
    for c, l in parts.items():
        l.sort(); g = []
        for t, i in l:
            if g and t - g[-1][0] < .03: g[-1][1].append(i)
            else: g.append([t, [i]])
        for (t, a), (u, b) in zip(g, g[1:]):
            if len(a) == len(b) == 1 and u - t < 1 and a[0] in first and b[0] in first: pairs += 1; hop += kind(first[a[0]][1]) != kind(first[b[0]][1])
        on = [any(i in first for i in x[1]) for x in g]
        for k in range(1, len(g) - 1):
            if g[k + 1][0] - g[k - 1][0] < 1.5 and on[k - 1] and on[k + 1]: trip += 1; holes += not on[k]
    k = max(1, len(first)); return [mix / max(1, seen), hop / max(1, pairs), holes / max(1, trip), cut / k, late / k, len(first) / max(1, len(N))]

def one(a):
    exe, f, par = a; fd, t = tempfile.mkstemp('.csv'); os.close(fd)
    try: subprocess.run([exe, f, t] + ([par] if par else []), check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); return measure(t)
    except Exception: return None
    finally: os.remove(t)

if __name__ == '__main__':
    exe, lst = os.path.abspath(sys.argv[1]), sys.argv[2]; k = int(sys.argv[3]) if len(sys.argv) > 3 else 60
    fs = [l.split('\t')[0].strip() for l in open(lst, encoding='utf-8') if l.strip()][:k]
    print(' ' * 14 + '  '.join('%9s' % n for n in NAMES))
    for par in sys.argv[4:] or [None]:
        with ThreadPoolExecutor(12) as p: r = [x for x in p.map(one, [(exe, f, par) for f in fs]) if x]
        print('%-14s' % (os.path.basename(par) if par else 'domyslne')[:14] + '  '.join('%8.1f%%' % (100 * v) for v in np.mean(r, 0)), len(r))
