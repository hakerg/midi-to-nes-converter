"""Stroi RouterParams metoda CMA-ES: jak najmniej slyszalnych usterek na minute (faults.py).
Uzycie: tune.py <trace.exe> <lista> <start.txt> <wynik.txt> [--time s] [--seed n] [--workers n]
Cel: srednia po utworach + polowa sredniej z najgorszych 20%, by nie poswiecac trudnych utworow."""
import argparse, os, re, time
from concurrent.futures import ProcessPoolExecutor
import numpy as np
import faults
a = argparse.ArgumentParser(); a.add_argument('exe'); a.add_argument('list'); a.add_argument('start'); a.add_argument('out')
a.add_argument('--time', type=float, default=55); a.add_argument('--seed', type=int, default=0); a.add_argument('--workers', type=int, default=12)
a.add_argument('--sigma', type=float, default=0.15)
RANGES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../src/router/RouterParams.h')

def main(a):
    start = dict(l.split() for l in open(a.start)); table = re.findall(r'\{"(\w+)", &P::\w+, ([\d.]+)f, ([\d.]+)f\}', open(RANGES, encoding='utf-8').read())
    names = [t[0] for t in table]; lo, hi = (np.array([float(t[k]) for t in table]) for k in (1, 2)); x0 = np.array([float(start[n]) for n in names])
    files = [l.split('\t')[0].strip() for l in open(a.list, encoding='utf-8') if l.strip()]; to = lambda u: lo + np.clip(u, 0, 1) * (hi - lo)
    def save(path, u): open(path, 'w', newline='\n').write(''.join('%s %.4g\n' % (k, v) for k, v in zip(names, to(u))))
    pool = ProcessPoolExecutor(a.workers); exe = os.path.abspath(a.exe); tmp = os.path.abspath(a.out) + '.tmp'
    def f(u):
        save(tmp, u); s = np.sort([min(r[faults.NAMES.index('RAZEM')], 100) for r in pool.map(faults.one, [(exe, x, tmp) for x in files]) if r])
        return (s.mean() + .5 * s[-max(1, len(s) // 5):].mean()) / 1.5 + .5 * np.sum((u - np.clip(u, 0, 1)) ** 2)
    rng = np.random.default_rng(a.seed); n = len(names); t0 = time.time()
    m = (x0 - lo) / (hi - lo); sig = a.sigma; lam = 14; mu = lam // 2
    w = np.log(mu + .5) - np.log(np.arange(1, mu + 1)); w /= w.sum(); me = 1 / (w ** 2).sum()
    cc = (4 + me / n) / (n + 4 + 2 * me / n); cs = (me + 2) / (n + me + 5); c1 = 2 / ((n + 1.3) ** 2 + me); cmu = min(1 - c1, 2 * (me - 2 + 1 / me) / ((n + 2) ** 2 + me))
    d = 1 + 2 * max(0, ((me - 1) / (n + 1)) ** .5 - 1) + cs; chi = n ** .5 * (1 - 1 / (4 * n) + 1 / (21 * n * n)); C = np.eye(n); pc = ps = np.zeros(n)
    base = f(m); best, bx, ev = base, m.copy(), 1
    while time.time() - t0 < a.time:
        D, B = np.linalg.eigh(C); D = np.sqrt(np.maximum(D, 1e-12)); Y = (B * D @ rng.standard_normal((n, lam))).T
        v = np.array([f(m + sig * y) for y in Y]); ev += lam; o = np.argsort(v)
        if v[o[0]] < best: best, bx = v[o[0]], np.clip(m + sig * Y[o[0]], 0, 1)
        yw = w @ Y[o[:mu]]; m = np.clip(m + sig * yw, 0, 1)
        ps = (1 - cs) * ps + (cs * (2 - cs) * me) ** .5 * (B @ ((B.T @ yw) / D)); hs = np.linalg.norm(ps) < (1.4 + 2 / (n + 1)) * chi * 1.5
        pc = (1 - cc) * pc + hs * (cc * (2 - cc) * me) ** .5 * yw; C = (1 - c1 - cmu) * C + c1 * np.outer(pc, pc) + cmu * (Y[o[:mu]].T * w) @ Y[o[:mu]]
        sig *= np.exp((cs / d) * (np.linalg.norm(ps) / chi - 1))
    fm = f(m)
    if fm < best: best, bx = fm, m
    save(a.out, bx); os.remove(tmp)
    print('start %.4f -> %.4f, %d ocen, sigma %.3f' % (base, best, ev, sig))

if __name__ == '__main__': main(a.parse_args())
