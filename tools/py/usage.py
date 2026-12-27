# Jakich wysokosci i dlugosci nut uzywa kazdy instrument w kolekcji MIDI. Wynik czyta gen_loudness.py.
# Uzycie: usage.py <lista utworow> <usage.json>
import sys, json, mido, numpy as np
from concurrent.futures import ProcessPoolExecutor


def notes(path):
    program, volume, expression, on, out, t = [0] * 16, [100] * 16, [127] * 16, {}, [], 0
    try:
        for e in mido.MidiFile(path, clip=True):
            t += e.time
            if t > 400: break
            if e.type == 'program_change': program[e.channel] = e.program
            elif e.type == 'control_change' and e.control == 7: volume[e.channel] = e.value
            elif e.type == 'control_change' and e.control == 11: expression[e.channel] = e.value
            elif e.type in ('note_on', 'note_off') and e.channel != 9:
                key = e.channel, e.note
                if key in on:
                    p, v, start = on.pop(key)
                    out.append((p, e.note, v, min(t - start, 9)))
                if e.type == 'note_on' and e.velocity: on[key] = program[e.channel], volume[e.channel] * expression[e.channel] / 127, t
    except Exception: pass  # uszkodzony plik: zostaje to, co udalo sie przeczytac
    return out


if __name__ == '__main__':
    songs = [l.split('\t')[0].strip() for l in open(sys.argv[1], encoding='utf-8') if l.strip()]
    with ProcessPoolExecutor(8) as pool: r = np.array(sum(pool.map(notes, songs, chunksize=8), []), dtype=np.float32)
    usage = {}
    for p in range(128):
        q = r[r[:, 0] == p]
        usage[p] = dict(n=len(q), keys=[48, 55, 60, 67, 72], dur=.5, vol=100) if len(q) < 200 else dict(
            n=len(q), keys=[int(round(x)) for x in np.quantile(q[:, 1], (.1, .3, .5, .7, .9))],
            dur=float(np.clip(np.median(q[:, 3]), .12, 2)), vol=float(np.median(q[:, 2])))
    json.dump(usage, open(sys.argv[2], 'w'))
    print(len(r), 'nut')
