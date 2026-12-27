"""Mierzy w pluginie VST (Sound Canvas VA) atak, wybrzmiewanie i zanik 128 instrumentow GM; wynik JSON dla gen_tables.py.
Uzycie: calibrate_programs.py <vsthost64.exe> <plugin.dll> <wynik.json>"""
import json, sys
import numpy as np
from scipy.signal import lfilter
from vst_host import VstHost, GS_RESET

SR, KEYS, LONG, SHORT, STEP = 48000, (48, 60, 72), 2.5, .5, 5.2 # dluga nuta na obwiednie, krotka na zanik

def kweight(x):  # ITU-R BS.1770
    x = lfilter([1.53512485958697, -2.69169618940638, 1.19839281085285], [1, -1.69065929318241, 0.73248077421585], x)
    return lfilter([1, -2, 1], [1, -1.99004745483398, 0.99007225036621], x)

def level(x, ms=10):  # dB co 5 ms, okno `ms`
    h, w = SR // 200, SR * ms // 1000; c = np.cumsum(np.pad(kweight(x) ** 2, (w // 2 + 1, w)))
    i = np.arange(0, len(x), h); return 10 * np.log10(np.maximum(c[i + w] - c[i], 0) / w + 1e-12)

def measure(x, y):
    e, r = level(x, 20), level(y, 20); held = e[:int(LONG * 200)]; peak = held.max(); steady = np.convolve(held, np.ones(20) / 20, 'valid')
    top = steady.max(); attack = int(np.argmax(e > top - 6)) * 5       # polowa amplitudy
    off = int(SHORT * 200); start = r[off - 8:off].mean(); drop = np.nonzero(r[off:] < start - 15)[0]
    return dict(env=[round(float(v), 1) for v in e[:700:10]], peak=float(peak), attack=attack,
                release=15 / max(.005, (drop[0] if len(drop) else len(r) - off) / 200))

if __name__ == '__main__':
    host, dll, out = sys.argv[1:4]; res = {}
    with VstHost(host, dll, SR, timeout=300) as h:
        for p in range(128):
            ev = [(0, GS_RESET)] + [(.2, [0xB0, c, v]) for c, v in ((91, 0), (93, 0), (7, 100))] + [(.22, [0xC0, p])]
            for i, k in enumerate(KEYS):
                for at, hold in ((.4, LONG), (.4 + LONG + .9, SHORT)):
                    ev += [(i * STEP + at, [0x90, k, 100]), (i * STEP + at + hold, [0x80, k, 0])]
                ev += [(i * STEP + .4 + LONG + .85, [0xB0, 120, 0])]
            x = h.play(sorted(ev, key=lambda q: q[0]), .4 + len(KEYS) * STEP).mean(1); cut = lambda a, n: x[int(a * SR):int((a + n) * SR)]
            res[p] = {k: measure(cut(i * STEP + .4, LONG + .8), cut(i * STEP + .4 + LONG + .9, SHORT + .85)) for i, k in enumerate(KEYS)}
    json.dump(res, open(out, 'w'))
