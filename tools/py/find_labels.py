"""Szuka w kolekcji MIDI utworow, w ktorych nazwa sciezki wskazuje melodie (etykiety do weryfikacji
wykrywania melodii). Wynik: JSON [{file, channels}]."""
import glob, json, os, re, sys
from multiprocessing import Pool
import mido

PAT = re.compile(r'\b(melod(y|ie|ia)|vocals?|voice|lead vocal|main melody|singer|vox)\b', re.I)
NEG = re.compile(r'back|harm|choir|chorus|echo|2nd|second|counter|credit', re.I)

def scan(f):
    try:
        if os.path.getsize(f) > 400_000: return None
        m = mido.MidiFile(f, clip=True)
        lab, chans = set(), {}
        for tr in m.tracks:
            name, cnt = None, {}
            for x in tr:
                if x.type == 'track_name' and name is None: name = x.name
                elif x.type == 'note_on' and x.velocity: cnt[x.channel] = cnt.get(x.channel, 0) + 1
            for c, n in cnt.items(): chans[c] = chans.get(c, 0) + n
            if name and PAT.search(name) and not NEG.search(name) and len(cnt) == 1:
                c, n = next(iter(cnt.items()))
                if c != 9 and n >= 60: lab.add(c)
        if len(lab) == 1 and len([c for c in chans if c != 9]) >= 4:
            return {'file': f, 'channels': sorted(lab)}
    except Exception:
        return None

if __name__ == '__main__':
    fs = [f for f in glob.glob(os.path.join(sys.argv[1], '**', '*'), recursive=True) if f.lower().endswith(('.mid', '.midi'))]
    with Pool(12) as p:
        r = [x for x in p.imap_unordered(scan, fs, chunksize=20) if x]
    r.sort(key=lambda x: x['file'])
    json.dump(r, open(sys.argv[2], 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
    print(len(fs), 'plikow,', len(r), 'z etykieta melodii')
