"""Dzieli korpus na listy dla `evaluate`: train/test/all (.txt) oraz mel_train/mel_test z etykietami melodii.
Uzycie: make_lists.py <katalog midi do strojenia> <labels.json z find_labels.py> <katalog wynikowy>"""
import glob, hashlib, json, os, random, sys
src, labels, out = sys.argv[1:4]; random.seed(1)
unique = {}
for f in sorted(glob.glob(os.path.join(src, '*.mid'))):   # ten sam utwor pod dwiema nazwami nie moze trafic do obu zbiorow
    unique.setdefault(hashlib.md5(open(f, 'rb').read()).hexdigest(), f.replace('\\', '/'))
songs = list(unique.values()); random.shuffle(songs); k = len(songs) * 2 // 3
lab = [x['file'].replace('\\', '/') + '\t%d' % x['channels'][0] for x in json.load(open(labels, encoding='utf-8'))]; random.shuffle(lab); m = len(lab) * 3 // 4
for name, rows in dict(train=songs[:k], test=songs[k:], all=songs, mel_train=lab[:m], mel_test=lab[m:]).items():
    open(os.path.join(out, name + '.txt'), 'w', encoding='utf-8', newline='\n').write('\n'.join(rows) + '\n')
print(len(songs), 'utworow,', len(lab), 'z etykieta')
