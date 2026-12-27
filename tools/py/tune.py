"""Stroi RouterParams metoda CMA-ES: jak najmniej slyszalnych usterek na minute (tools/common/Faults.h).
Uzycie: tune.py <faults.exe> <wynik.txt> <lista>... [--start plik] [--base-exe poprzednia wersja faults.exe] [--time s] [--seed n] [--sigma x] [--only nazwa,nazwa]
Kazda lista (np. inny rodzaj plikow) wazy tyle samo. Zaden rodzaj usterki nie moze wzrosnac wzgledem punktu startu
(albo poprzedniej wersji) w zadnej liscie: dzieki temu wynik nie zalezy od tego, jak waza wzgledem siebie rozne usterki."""
import argparse, os, subprocess, tempfile, time
import numpy as np
KINDS, CAP = 11, 150.0
SPOILERS = [1, 2, 3]       # migotanie, wtracenia, uciete: jedna zla nuta psuje wiecej niz brakujacy skladnik akordu
FIXED = ['drumSteal', 'otherWave', 'overload'] # miara nie slyszy perkusji ani tego, ze partia gra na nie swojej fali
a = argparse.ArgumentParser(); a.add_argument('exe'); a.add_argument('out'); a.add_argument('lists', nargs='+'); a.add_argument('--start')
a.add_argument('--time', type=float, default=55); a.add_argument('--seed', type=int, default=0); a.add_argument('--sigma', type=float, default=.12)
a.add_argument('--only'); a.add_argument('--seconds', default='120'); a.add_argument('--penalty', type=float, default=3); a.add_argument('--base-exe')

class Server:
    def __init__(s, exe, lists, seconds):
        rows = [[l for l in open(p, encoding='utf-8').read().split('\n') if l] for p in lists]
        s.group = np.repeat(np.arange(len(rows)), [len(r) for r in rows]); s.groups = len(rows)
        s.tmp = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False, encoding='utf-8', newline='\n'); s.tmp.write('\n'.join(sum(rows, [])) + '\n'); s.tmp.close()
        s.p = subprocess.Popen([exe, s.tmp.name, '--serve', '--seconds', seconds], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        s.table = []
        while not (l := s.p.stdout.readline()).startswith('end'):
            n, *v = l.split(); s.table.append((n, *map(float, v)))
    def __call__(s, x):   # [lista][rodzaj]: srednie usterki; utwory beznadziejne maja ograniczony wplyw
        s.p.stdin.write(' '.join('%.6g' % v for v in x) + '\n'); s.p.stdin.flush()
        r = np.array(s.p.stdout.readline().split(), float).reshape(-1, KINDS + 1)
        t = r[:, :KINDS].sum(1); f = np.minimum(1, CAP / np.maximum(t, 1e-9))[:, None] * r[:, :KINDS]
        return np.array([f[s.group == g].mean(0) for g in range(s.groups)])
    def close(s): s.p.stdin.close(); s.p.wait(); os.remove(s.tmp.name)

def main(a):
    srv = Server(os.path.abspath(a.exe), a.lists, a.seconds); names = [t[0] for t in srv.table]; x0, lo, hi = np.array([t[1:] for t in srv.table]).T
    base = srv(x0)
    if a.base_exe:
        old = Server(os.path.abspath(a.base_exe), a.lists, a.seconds); base = old([t[1] for t in old.table]); old.close()
    strict = np.full(KINDS, a.penalty); strict[SPOILERS] *= 3
    score = lambda m: m.sum(1).mean() + (np.maximum(0, m - base * .97 - .02) * strict).sum(1).mean()
    if a.start:
        d = dict(l.split() for l in open(a.start)); x0 = np.array([float(d.get(n, v)) for n, v in zip(names, x0)])
    use = np.array([n in a.only.split(',') if a.only else n not in FIXED for n in names])
    def full(u): x = x0.copy(); x[use] = (lo[use] + np.clip(u, 0, 1) * (hi - lo)[use]); return x
    f = lambda u: score(srv(full(u))) + .5 * np.sum((u - np.clip(u, 0, 1)) ** 2)
    rng = np.random.default_rng(a.seed); n = int(use.sum()); t0 = time.time()
    m = ((x0 - lo) / (hi - lo))[use]; sig = a.sigma; lam = 12; mu = lam // 2
    w = np.log(mu + .5) - np.log(np.arange(1, mu + 1)); w /= w.sum(); me = 1 / (w ** 2).sum()
    cc = (4 + me / n) / (n + 4 + 2 * me / n); cs = (me + 2) / (n + me + 5); c1 = 2 / ((n + 1.3) ** 2 + me); cmu = min(1 - c1, 2 * (me - 2 + 1 / me) / ((n + 2) ** 2 + me))
    d = 1 + 2 * max(0, ((me - 1) / (n + 1)) ** .5 - 1) + cs; chi = n ** .5 * (1 - 1 / (4 * n) + 1 / (21 * n * n)); C = np.eye(n); pc = ps = np.zeros(n)
    first = best = f(m); bx, ev = m.copy(), 1
    while time.time() - t0 < a.time:
        D, B = np.linalg.eigh(C); D = np.sqrt(np.maximum(D, 1e-12)); Y = (B * D @ rng.standard_normal((n, lam))).T
        v = np.array([f(m + sig * y) for y in Y]); ev += lam; o = np.argsort(v)
        if v[o[0]] < best: best, bx = v[o[0]], np.clip(m + sig * Y[o[0]], 0, 1)
        yw = w @ Y[o[:mu]]; m = np.clip(m + sig * yw, 0, 1)
        ps = (1 - cs) * ps + (cs * (2 - cs) * me) ** .5 * (B @ ((B.T @ yw) / D)); hs = np.linalg.norm(ps) < (1.4 + 2 / (n + 1)) * chi * 1.5
        pc = (1 - cc) * pc + hs * (cc * (2 - cc) * me) ** .5 * yw; C = (1 - c1 - cmu) * C + c1 * np.outer(pc, pc) + cmu * (Y[o[:mu]].T * w) @ Y[o[:mu]]
        sig = min(.25, sig * np.exp((cs / d) * (np.linalg.norm(ps) / chi - 1)))
    fm = f(m)
    if fm < best * 1.01: best, bx = fm, m   # srodek rozkladu jest pewniejszy niz jedna szczesliwa proba
    x = full(bx); open(a.out, 'w', newline='\n').write(''.join('%s %.4g\n' % p for p in zip(names, x)))
    print('start %.3f -> %.3f, %d ocen, sigma %.3f' % (first, best, ev, sig)); np.set_printoptions(precision=1, suppress=True, linewidth=150)
    print('przed\n%s\npo\n%s' % (base, srv(x))); print(' '.join('%s %.3g' % p for p in zip(names, x))); srv.close()

if __name__ == '__main__': main(a.parse_args())
