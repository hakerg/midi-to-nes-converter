"""Atak, wybrzmiewanie i zanik po puszczeniu klawisza jak w Sound Canvas VA, w fonach (Zwicker, ISO 532-1).
Uzycie: fit_envelopes.py measure <vsthost64.exe> <plugin.dll | NesVrc6Export.exe> <wynik.npz>      glosnosc co 20 ms, 3 wysokosci na program
        fit_envelopes.py fit <scva.npz> <nes.npz> <src/music/ProgramTable.h>    poprawia obwiednie pulse i pily; 2-3 powtorzenia"""
import os, re, sys
os.environ.update(OPENBLAS_NUM_THREADS='1', OMP_NUM_THREADS='1')
from concurrent.futures import ProcessPoolExecutor
import numpy as np
SR, KEYS, STEP, HOLD, N = 48000, (48, 60, 72), 4.2, 3.0, 205 # krotsza nuta nie mowi, jak wybrzmiewa dluga
T = np.arange(N) * .02 + .01; ON = T < HOLD

def curve(x):
    from mosqito.sq_metrics import loudness_zwtv
    x = np.asarray(x, float) * 2e-5 * 10 ** (95 / 20)
    if np.sqrt(np.mean(x ** 2)) < 2e-6: return np.zeros(N)
    n = loudness_zwtv(x, SR, field_type='diffuse')[0]; k = len(n) // N; n = n[:k * N].reshape(N, k).mean(1)
    return np.where(n >= 1, 40 + 10 * np.log2(np.maximum(n, 1e-9)), 40 * (n + .0005) ** .35)

def measure(host, dll, out):
    from vst_host import synth, GS_RESET
    with ProcessPoolExecutor(10) as pool, synth(host, os.path.abspath(dll), SR, timeout=500) as h:
        jobs = []
        for p in range(120):
            ev = [(0, GS_RESET)] + [(.2, [0xB0, c, v]) for c, v in ((91, 0), (93, 0), (7, 100), (11, 127))] + [(.22, [0xC0, p])]
            for i, k in enumerate(KEYS): ev += [(.4 + i * STEP, [0x90, k, 100]), (.4 + i * STEP + HOLD, [0x80, k, 0])]
            x = h.play(ev, .4 + 3 * STEP).mean(1)
            jobs.append([pool.submit(curve, x[int((.4 + i * STEP) * SR):int((.4 + i * STEP + N * .02) * SR)].copy()) for i in range(3)])
            if p >= 5: [f.result() for f in jobs[p - 5]] # nagranie jest szybsze niz analiza
        np.savez(out, L=np.array([[f.result() for f in j] for j in jobs]))

def level(x, key):  # dB w czasie, jak Program::attack i envelopeDb
    a, d1, knee, d2 = np.abs(x) * (100, 10, -10, 10); k = 2 ** ((key - 60) / 24); s = np.maximum(0, T[ON] - a * .002)
    first = -d1 * k * s; kt = -knee / (d1 * k) if d1 > 0 else 0
    return np.maximum(20 * np.log10(np.clip(T[ON] / max(a * .002, 1e-3), .03, 1)) + np.where((first > knee) if d1 > 0 else (d2 <= 0), first, knee - d2 * k * (s - kt)), -60)

def fall(c, base):  # ms do -15 fonow po puszczeniu
    k = np.nonzero(c[~ON] < base - 15)[0]; return (k[0] + .5) * 20 if len(k) else 1100

def fit(scva, nes, path):
    from scipy.optimize import minimize
    ref, cur, text = np.load(scva)['L'], np.load(nes)['L'], open(path, encoding='utf-8', newline='').read(); before, after = [], []
    def change(m):
        p = int(m[8])
        if p >= 120 or m[1] not in ('Pulse', 'Saw'): return m[0]
        a, d1, kn, d2, rel = (float(m[i]) for i in range(3, 8)); x0 = np.array((a / 100, d1 / 10, -kn / 10, d2 / 10)); goal = []; r = []; rise = []
        for i, key in enumerate(KEYS):
            s, n = ref[p, i], cur[p, i]
            if s[ON].max() < 15 or n[ON].max() < 15: continue
            # Najnizszy z 15 stopni glosnosci NES lezy tylko 11-18 fonow pod atakiem; nizej liczy sie juz tylko, kiedy nuta milknie.
            on = n[ON]; floor = on[on > 20].min(); w = np.where(on > floor + 1.5, np.where(T[ON] < .3, 1.5, 1.), 0.); fades = floor < on.max() - 6
            if not fades: w = np.where(T[ON] < .3, 1.5, 1.)
            quiet = np.nonzero(s[ON] < s[ON].max() - 33)[0]
            goal.append((key, level(x0, key) - (n - s)[ON], w, quiet[0] if len(quiet) else None))
            reach = lambda c: np.argmax(c[ON] > c[ON].max() - 6) + .5
            rise.append(reach(s) / reach(n)); r.append(fall(s, s[ON][-4:].mean()) / fall(n, n[ON][-4:].mean()) if s[ON][-4:].mean() > 45 and n[ON][-4:].mean() > 45 else np.nan)
        if not goal: return m[0]
        # Atak osobno, z czasu do -6 fonow. Ostry zostaje: akcent (Arranger) celowo go wzmacnia.
        attack = a if a < 30 else min(max(a, 600.), a * np.clip(np.median(rise), .5, 3)); plucked = d2 > 5
        def error(x):
            x = np.array((a / 100, *x[1:]))
            if plucked and abs(x[3]) < .4: x[3] = .4
            e = []
            for key, g, w, end in goal:
                v = level(x, key); d = v - g; e.append(np.sqrt(np.average((d - np.average(d, weights=w)) ** 2, weights=w)))
                if end is not None: e.append(abs(v[end] + 28) / 5)
            return float(np.mean(e)) + .02 * float(np.abs(np.abs(x) - x0).sum())
        steady = d1 == 0 and d2 == 0 # brzmienie podtrzymywane nie moze zgasnac w dlugiej nucie
        best = min((minimize(error, s, method='Nelder-Mead', options=dict(maxiter=1500, xatol=1e-3, fatol=1e-3)) for s in (x0 + .01, x0 * 1.5 + .05, np.array((a / 100 + .02, .8, .5, .2)))), key=lambda z: z.fun)
        if steady and np.abs(best.x[3]) < .4: best.x[3] = 0
        if steady and np.abs(best.x[2]) < .15: best.x[1:3] = 0
        before.append(error(x0)); after.append(error(best.x)); a, d1, kn, d2 = np.minimum(np.abs(best.x), (6, 60, 5, 12)) * (100, 10, -10, 10); a = attack; d2 = max(d2, 4.) if plucked else d2
        knee_ = kn if d1 > 0 and kn < 0 else 0.; d1 = d1 if knee_ else 0.; kn = knee_
        rel = np.clip(rel / np.clip(np.nanmedian(r) if np.isfinite(r).any() else 1., .4, 2.5), 10, 1200)
        return '{Wave::%s, %s, %.1ff, %.1ff, %.1ff, %.1ff, %.1ff}, // %d' % (m[1], m[2], a, d1, kn, d2, rel, p)
    text = re.sub(r'\{Wave::(\w+), (\d), (-?[\d.]+)f, (-?[\d.]+)f, (-?[\d.]+)f, (-?[\d.]+)f, (-?[\d.]+)f\}, // (\d+)', change, text)
    open(path, 'w', encoding='utf-8', newline='').write(text); print('blad ksztaltu, fony: srednio %.2f, po poprawce spodziewane %.2f' % (np.mean(before), np.mean(after)))

if __name__ == '__main__': dict(measure=measure, fit=fit)[sys.argv[1]](*sys.argv[2:])
