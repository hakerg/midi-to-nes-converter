"""Mierzy na soundfoncie obwiednie, glosnosc i jasnosc 128 instrumentow GM; wynik JSON.
Uzycie: calibrate_programs.py <katalog bass.dll> <plik.sf2> <wynik.json>"""
import io, json, sys
from multiprocessing import Pool
import numpy as np, mido
from scipy.signal import lfilter
import bass_render as br

HOLD, REL, KEYS = 2.5, 1.0, (36, 48, 60, 72, 84)

def kweight(x):  # ITU-R BS.1770, wspolczynniki dla 48k; dla 44.1k blad pomijalny w tym zastosowaniu
    x = lfilter([1.53512485958697, -2.69169618940638, 1.19839281085285], [1, -1.69065929318241, 0.73248077421585], x)
    return lfilter([1, -2, 1], [1, -1.99004745483398, 0.99007225036621], x)

def one(a):
    dll, sf2, prog = a; res = {}
    for key in KEYS:
        mid = mido.MidiFile(ticks_per_beat=480); t = mido.MidiTrack(); mid.tracks.append(t)
        t.append(mido.Message('program_change', program=prog, channel=0))
        t.append(mido.Message('note_on', note=key, velocity=100, channel=0, time=96))
        t.append(mido.Message('note_off', note=key, velocity=64, channel=0, time=int(HOLD * 960)))
        t.append(mido.MetaMessage('end_of_track', time=int((REL + .5) * 960)))
        b = io.BytesIO(); mid.save(file=b)
        x = br.render(dll, sf2, b.getvalue(), 0.1 + HOLD + REL)[int(.1 * br.SR):]
        n = int((HOLD + REL) * br.SR); x = np.pad(x, (0, max(0, n - len(x))))[:n]
        y = kweight(x); h = br.SR // 100
        e = 10 * np.log10(np.mean(y[:len(y) // h * h].reshape(-1, h) ** 2, 1) + 1e-12)
        e = np.convolve(np.pad(e, 2, 'edge'), np.ones(5) / 5, 'valid')
        seg = x[int(.03 * br.SR):int(.33 * br.SR)]; sp = np.abs(np.fft.rfft(seg * np.hanning(len(seg)))) ** 2
        f = np.fft.rfftfreq(len(seg), 1 / br.SR); f0 = 440 * 2 ** ((key - 69) / 12)
        tilt = float(np.sum(sp * f) / (np.sum(sp) + 1e-12) / f0)
        res[key] = {'env': [round(float(v), 1) for v in e[::5]], 'peak': float(e[:int(HOLD * 100)].max()),
                    'loud': float(10 * np.log10(np.mean(y[:int(.4 * br.SR)] ** 2) + 1e-12)),
                    'attack': int(np.argmax(e[:int(HOLD * 100)] > e[:int(HOLD * 100)].max() - 6)) * 10, 'cent': tilt}
    return prog, res

if __name__ == '__main__':
    with Pool(12) as p: r = dict(p.imap_unordered(one, [(sys.argv[1], sys.argv[2], i) for i in range(128)], chunksize=4))
    json.dump(r, open(sys.argv[3], 'w'))
    for i in (0, 24, 29, 30, 33, 38, 45, 48, 56, 73, 80, 81, 11):
        q = r[i][60]; print(i, 'peak %.1f loud %.1f att %d cent %.1f' % (q['peak'], q['loud'], q['attack'], q['cent']), q['env'][::5])
