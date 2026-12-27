"""Stroi RouterParams metoda CMA-ES na wyniku metryk (evaluate --serve).
Uzycie: tune.py <evaluate.exe> <lista> <wynik.txt> [--time s] [--start params.txt] [--seconds s] [--seed n]
Cel: srednia po utworach + polowa sredniej z najgorszych 20%, by nie poswiecac trudnych utworow."""
import argparse, subprocess, time
import numpy as np
a = argparse.ArgumentParser(); a.add_argument('exe'); a.add_argument('list'); a.add_argument('out')
a.add_argument('--time', type=float, default=55); a.add_argument('--start'); a.add_argument('--seconds', default='75'); a.add_argument('--seed', type=int, default=0)
a.add_argument('--sigma', type=float, default=0.15); a = a.parse_args()
p = subprocess.Popen([a.exe, a.list, '--serve', '--seconds', a.seconds] + (['--params', a.start] if a.start else []), stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
names, x0, lo, hi = [], [], [], []
while (l := p.stdout.readline().split())[0] != 'end': names.append(l[0]); x0.append(float(l[1])); lo.append(float(l[2])); hi.append(float(l[3]))
x0, lo, hi = map(np.array, (x0, lo, hi)); to = lambda u: lo + np.clip(u, 0, 1) * (hi - lo)
def f(u):
    p.stdin.write(' '.join('%g' % v for v in to(u)) + '\n'); p.stdin.flush()
    s = np.sort(np.array(p.stdout.readline().split(), float)); s = np.where(np.isfinite(s), s, 0)
    return -(s.mean() + .5 * s[:max(1, len(s) // 5)].mean()) / 1.5 + .02 * np.sum((u - np.clip(u, 0, 1)) ** 2)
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
open(a.out, 'w', newline='\n').write(''.join('%s %.4g\n' % (k, v) for k, v in zip(names, to(bx))))
print('start %.4f -> %.4f, %d ocen, sigma %.3f' % (-base, -best, ev, sig))
