"""Mierzy glosnosc instrumentow GM i perkusji w pluginie VST: model Zwickera (ISO 532-1, mosqito), wynik w fonach.
Uzycie: measure_loudness.py <vsthost64.exe> <plugin.dll> <usage.json> <wynik.json> [opoznienie pluginu w s] [--spl dB dla pelnej skali]
Fony i sony to ta sama glosnosc: +10 fonow = 2 razy glosniej w sonach."""
import json, os, sys
os.environ.update(OPENBLAS_NUM_THREADS='1', OMP_NUM_THREADS='1')
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from mosqito.sq_metrics import loudness_zwtv
from vst_host import VstHost, GS_RESET
KEYS = (24, 36, 48, 60, 72, 84, 96, 108); DRUMS = range(27, 88); STEP, SR = 1.6, 48000

def phon(x, spl):  # x: mono; spl = poziom SPL sygnalu o RMS 1
    x = np.asarray(x, float) * 2e-5 * 10 ** (spl / 20)
    if np.sqrt(np.mean(x ** 2)) < 2e-6: return 0.0
    n = float(np.quantile(loudness_zwtv(x, SR, field_type='diffuse')[0], .95))
    return 40 + 10 * np.log2(n) if n >= 1 else 40 * (n + .0005) ** .35

def record(h, p, usage, delay):
    drum = p == 128; keys = list(DRUMS) if drum else KEYS; ch = 9 if drum else 0
    hold = .3 if drum else float(np.clip(usage[str(p)]['dur'], .25, 1.0))
    ev = [(0, GS_RESET)] + [(.2, [0xB0 | ch, c, v]) for c, v in ((91, 0), (93, 0), (7, 100), (11, 127))] + [(.22, [0xC0 | ch, 0 if drum else p])]
    for i, k in enumerate(keys): ev += [(.4 + i * STEP, [0x90 | ch, k, 100]), (.4 + i * STEP + hold, [0x80 | ch, k, 0])]
    x = h.play(ev, .4 + len(keys) * STEP + delay).mean(1)
    return [x[(s := int((.4 + i * STEP + delay) * SR)):s + int((hold + .15) * SR)] for i in range(len(keys))]

if __name__ == '__main__':
    a = sys.argv[1:]; spl = float(a[a.index('--spl') + 1]) if '--spl' in a else 95.
    host, dll, usage, out = a[:4]; delay = float(a[4]) if len(a) > 4 and a[4][0] != '-' else 0.
    U = json.load(open(usage)); jobs = {}
    with ProcessPoolExecutor(8) as pool, VstHost(host, dll, SR, timeout=400) as h:
        for p in range(129):
            if p >= 12: [f.result() for f in jobs[p - 12]] # nagranie jest szybsze niz analiza, a czekajacy dzwiek zajmuje pamiec
            jobs[p] = [pool.submit(phon, x.copy(), spl) for x in record(h, p, U, delay)]
        json.dump({str(p): [round(float(f.result()), 2) for f in j] for p, j in jobs.items()}, open(out, 'w'))
