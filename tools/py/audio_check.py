"""Niezalezna kontrola na dzwieku: porownuje wyjscie NES z tym samym MIDI zagranym soundfontem.
Cechy nie pochodza z modelu routera, wiec sprawdzaja, czy metryki symboliczne nie sa oszukiwane.
  chroma  - podobienstwo harmonii (cos), ramki 0.19 s
  rhythm  - korelacja obwiedni atakow (spectral flux)
  bass    - chroma pasma 40-200 Hz
  lead    - zgodnosc najwyrazniejszej wysokosci w 250-2000 Hz (klasa wysokosci, tylko ramki pewne)
Uzycie: audio_check.py <render.exe> <dll_dir> <sf2> <lista> [ile utworow] [sekundy] [warianty...]
Wariant: perceptual | converter | oldest | sciezka pliku parametrow; pierwszy jest porownywany z reszta."""
import os, subprocess, sys, tempfile
from multiprocessing import Pool
import numpy as np
from scipy.io import wavfile
import bass_render as br
SR, N, H = 44100, 8192, 2048
LATENCY = round(5 / 240 * SR)  # podglad akordu (Arranger::LOOKAHEAD_TICKS)
f = np.fft.rfftfreq(N, 1 / SR); note = 69 + 12 * np.log2(np.maximum(f, 1) / 440); pc = np.round(note).astype(int) % 12

def feats(x):
    x = x - x.mean(); n = (len(x) - N) // H
    S = np.abs(np.fft.rfft(np.lib.stride_tricks.sliding_window_view(x, N)[::H][:n] * np.hanning(N), axis=1))
    C = np.log1p(S / (np.median(S.max(1)) + 1e-9) * 100)
    def chroma(lo, hi):
        m = (f >= lo) & (f < hi); r = np.zeros((n, 12))
        for k in range(12): r[:, k] = C[:, m & (pc == k)].sum(1)
        return r - r.min(1, keepdims=True)
    w = 1024; E = np.abs(np.fft.rfft(np.lib.stride_tricks.sliding_window_view(x, w)[::441] * np.hanning(w), axis=1))
    E = np.log1p(E / (np.quantile(E.max(1), .9) + 1e-9) * 100); fl = np.maximum(0, np.diff(E, axis=0)).mean(1)
    fl = np.convolve(fl, np.ones(3) / 3, 'same')
    lead = chroma(250, 2000)
    return chroma(100, 4000), fl, chroma(40, 200), lead

def cos(a, b, w): return float((w * (a * b).sum(1) / (np.linalg.norm(a, axis=1) * np.linalg.norm(b, axis=1) + 1e-9)).sum() / w.sum())

def one(a):
    exe, dll, sf2, path, sec, ROUTERS = a
    try:
        ref = br.render(dll, sf2, path.replace('/', '\\'), sec); ra = feats(ref); w = ra[0].sum(1) + 1e-6; out = []
        for r in ROUTERS:
            t = os.path.join(tempfile.gettempdir(), 'ac_%d.wav' % os.getpid())
            subprocess.run([exe, path, t, str(sec), str(SR)] + ([r] if r in ('perceptual', 'converter', 'oldest') else ['perceptual', r]), check=True, stdout=subprocess.DEVNULL); x = wavfile.read(t)[1][LATENCY:]; os.remove(t)
            b = feats(x); n = min(len(ra[0]), len(b[0])); k = min(len(ra[1]), len(b[1]))
            best = max(np.corrcoef(ra[1][5:k - 5], b[1][5 + s:k - 5 + s])[0, 1] for s in range(-3, 4))
            sure = np.sort(ra[3][:n], 1)[:, -1] > 1.15 * np.sort(ra[3][:n], 1)[:, -2]
            lead = float((ra[3][:n][sure].argmax(1) == b[3][:n][sure].argmax(1)).mean()) if sure.any() else np.nan
            out.append((cos(ra[0][:n], b[0][:n], w[:n]), best, cos(ra[2][:n], b[2][:n], w[:n]), lead))
        return out
    except Exception as e: return str(e)

if __name__ == '__main__':
    exe, dll, sf2, lst = sys.argv[1:5]; k = int(sys.argv[5]) if len(sys.argv) > 5 else 40; sec = float(sys.argv[6]) if len(sys.argv) > 6 else 60
    ROUTERS = sys.argv[7:] or ['perceptual', 'converter', 'oldest']
    fs = [l.split('\t')[0].strip() for l in open(lst, encoding='utf-8')][:k]
    with Pool(10) as p: r = p.map(one, [(os.path.abspath(exe), dll, sf2, x, sec, ROUTERS) for x in fs], chunksize=1)
    bad = [x for x in r if isinstance(x, str)]; R = np.array([x for x in r if not isinstance(x, str)])
    print('utworow %d, bledow %d %s' % (len(R), len(bad), bad[:1])); print('%-11s chroma  rhythm  bass    lead' % '')
    for i, n in enumerate(ROUTERS): print('%-11s' % os.path.basename(n)[:11], '  '.join('%.4f' % v for v in np.nanmean(R[:, i], 0)))
    for j in range(1, len(ROUTERS)): print('%s lepszy od %s w: ' % (os.path.basename(ROUTERS[0]), os.path.basename(ROUTERS[j])), '  '.join('%.0f%%' % (100 * v) for v in np.nanmean(R[:, 0] > R[:, j], 0)))
