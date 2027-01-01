"""Mierzy glosnosc instrumentow GM i perkusji w pluginie VST albo w konwerterze: model Zwickera (ISO 532-1, mosqito), wynik w fonach.
Uzycie: measure_loudness.py <vsthost64.exe> <plugin.dll | NesVrc6Export.exe> <usage.json> <wynik.json> [opoznienie pluginu w s] [--spl dB dla pelnej skali] [--drums]
Wpisy 128 + n to zestaw perkusyjny o programie n. --drums mierzy tylko perkusje i programy grane szumem albo DPCM, gen_loudness.py nie zmieni wtedy pozostalych korekt.
Klucz "K..." to poziom K w dB (BS.1770, najglosniejsze 100 ms). Fony mierza dzwiek sam, w ciszy, a w utworze niska
stopa o tych samych fonach co stopa z trzaskiem zaglusza bas i melodie: poziom K to widzi.
Fony i sony to ta sama glosnosc: +10 fonow = 2 razy glosniej w sonach."""
import json, os, sys
os.environ.update(OPENBLAS_NUM_THREADS='1', OMP_NUM_THREADS='1')
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from scipy.signal import lfilter
from mosqito.sq_metrics import loudness_zwtv
from vst_host import synth, GS_RESET
KEYS = (24, 36, 48, 60, 72, 84, 96, 108); DRUMS = range(27, 88); STEP, SR = 1.6, 48000
KITS = (0, 8, 9, 26, 16, 24, 25, 30, 32, 40, 48) # programy GS w kolejnosci drums::Kit
NOISE = (47, 55, 113, 115, 116, 117, 118, 119, 122, 123, 124, 125, 126, 127) # programy, ktore graja szum albo DPCM

def phon(x, spl):  # x: mono; spl = poziom SPL sygnalu o RMS 1
    x = np.asarray(x, float) * 2e-5 * 10 ** (spl / 20)
    if np.sqrt(np.mean(x ** 2)) < 2e-6: return 0.0
    n = float(np.quantile(loudness_zwtv(x, SR, field_type='diffuse')[0], .95))
    return 40 + 10 * np.log2(n) if n >= 1 else 40 * (n + .0005) ** .35

def level(x):
    x = lfilter([1.53512485958697, -2.69169618940638, 1.19839281085285], [1, -1.69065929318241, .73248077421585], np.r_[np.zeros(4800), x, np.zeros(4800)])
    x = lfilter([1, -2, 1], [1, -1.99004745483398, .99007225036621], x); s = np.cumsum(x ** 2)
    return float(10 * np.log10((s[4800:] - s[:-4800]).max() / 4800 + 1e-9))

def record(h, p, usage, delay):
    drum = p >= 128; keys = list(DRUMS) if drum else KEYS; ch = 9 if drum else 0
    hold = .3 if drum else 1. if p in (119, 122, 123, 124, 125, 126) else float(np.clip(usage[str(p)]['dur'], .25, 1.0)) # te dlugo narastaja
    ev = [(0, GS_RESET)] + [(.2, [0xB0 | ch, c, v]) for c, v in ((91, 0), (93, 0), (7, 100), (11, 127))] + [(.22, [0xC0 | ch, p % 128])]
    for i, k in enumerate(keys): ev += [(.4 + i * STEP, [0x90 | ch, k, 100]), (.4 + i * STEP + hold, [0x80 | ch, k, 0])]
    x = h.play(sorted(ev, key=lambda e: e[0]), .4 + len(keys) * STEP + delay).mean(1)
    return [x[(s := int((.4 + i * STEP + delay) * SR)):s + int((hold + .15) * SR)] for i in range(len(keys))]

if __name__ == '__main__':
    a = sys.argv[1:]; spl = float(a[a.index('--spl') + 1]) if '--spl' in a else 95.
    host, dll, usage, out = a[:4]; delay = float(a[4]) if len(a) > 4 and a[4][0] != '-' else 0.
    U = json.load(open(usage)); jobs, heard, levels = {}, {}, {} # zestawy maja wiele wspolnych dzwiekow: kazdy mierzymy raz
    with ProcessPoolExecutor(12) as pool, synth(host, os.path.abspath(dll), SR, timeout=400) as h:
        todo = [*(NOISE if '--drums' in a else range(128)), *(128 + k for k in KITS)]
        for i, p in enumerate(todo):
            if i >= 4: [f.result() for f in jobs[todo[i - 4]]] # nagranie jest szybsze niz analiza, a czekajacy dzwiek zajmuje pamiec
            jobs[p] = []
            for x in record(h, p, U, delay):
                same = np.round(x * 2000).astype(int).tobytes()
                if same not in heard: heard[same] = pool.submit(phon, x.copy(), spl)
                jobs[p].append(heard[same])
                levels.setdefault('K%d' % p, []).append(round(level(x), 2))
        json.dump({str(p): [round(float(v), 2) for v in (f.result() for f in j)] for p, j in jobs.items()} | levels, open(out, 'w'))
