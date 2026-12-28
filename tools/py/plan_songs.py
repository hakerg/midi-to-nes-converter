"""Uklada plany utworow (NesVrc6.plans): model AI slucha wariantow kazdego utworu i wybiera najlepszy.

Uzycie: plan_songs.py <lista.txt> <plany.jsonl> <NesVrc6.plans> --judge <folder> [--generations 5] [--children 4]

lista.txt     sciezki plikow MIDI, UTF-8, po jednej w wierszu
plany.jsonl   stan: gotowe utwory i wszystkie proby; ponowne uruchomienie dokancza liste
--judge       folder z modulem aimodel.py: klasa Judge z feats(klipy) i score(cechy), klipy 40 s, 24 kHz

Plan to roznice wobec ustawien domyslnych: parametry routera, waznosc (b) i wypelnienie (d) kazdej partii, czyli pary
kanal-instrument. Szuka wspinaczka: w kazdym pokoleniu kilka losowych zmian najlepszego dotad planu i polaczenie dwoch
udanych. Model nie slyszy urwanej melodii ani brakujacego basu i lubi wyciszony akompaniament, dlatego plan, ktory
pogarsza ktoras z miar narzedzia `plan`, odpada, zanim model go uslyszy.
"""
import argparse, json, os, re, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BIN = os.path.join(ROOT, 'build', 'release')
RATE, CLIP = 24000, 40
DUTIES = (1, 3, 7)  # 12,5%, 25%, 50%
SEARCHED = ('loud rank attack length top line chord solo twin least leastChord low other tri bassTri bassKey bassLoud '
            'cut shift leave').split()

source = open(os.path.join(ROOT, 'src', 'router', 'ScoreRouter.h'), encoding='utf-8').read()
DEFAULT = {k: float(v) for k, v in re.findall(r'float (\w+) = (-?[\d.]+)f;', source)}
RANGE = {k: (float(a), float(b)) for k, a, b in re.findall(r'\{"(\w+)", &P::\w+, (-?[\d.]+)f, (-?[\d.]+)f\}', source)}


def fnv(path):
    h = 14695981039346656037
    for b in open(path, 'rb').read():
        h = (h ^ b) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
    return '%016x' % h


def text(plan, sep='\n'):
    return sep.join('%s %.4g' % (k, v) for k, v in sorted(plan.items()))


class Song:
    def __init__(self, path, tmp):
        self.path, self.tmp, self.key = path, tmp, fnv(path)
        self.rng = np.random.default_rng(int(self.key, 16))
        self.best, self.previous, self.improved, self.tried, self.log = {}, {}, [], {''}, []
        seconds = float(subprocess.run([os.path.join(BIN, 'plan.exe'), path, '1e9', '--length'], capture_output=True, text=True, check=True).stdout)
        seconds = min(seconds, 420.0)
        clips = int(np.clip(round(seconds / 55), 1, 5))
        self.starts = [float(x) for x in np.linspace(0, max(0.0, seconds - CLIP), clips)]
        self.limit = self.starts[-1] + CLIP
        out = self.measure({}, 'base')
        self.parts, self.base = out[0], out[1]
        self.pulse = [p for p in self.parts if p[3] == 1]

    def measure(self, plan, tag):
        q = os.path.join(self.tmp, '%s_%s.txt' % (self.key, tag))
        with open(q, 'w') as f:
            f.write(text(plan) + '\n')
        lines = subprocess.run([os.path.join(BIN, 'plan.exe'), self.path, str(self.limit), q], capture_output=True, text=True, check=True).stdout.splitlines()
        os.remove(q)
        n = int(lines[0])
        return [[float(x) for x in l.split()] for l in lines[1:1 + n]], [float(x) for x in lines[1 + n].split()]

    def legal(self, plan, tag):
        duties = {int(plan.get('d%d_%d' % (p[0], p[1]), p[4])) for p in self.pulse}
        if len(self.pulse) >= 3 and len(duties) < 2:
            return False
        melody, bass, lines, notes, cut, lead = self.measure(plan, tag)[1]
        b = self.base
        return melody >= b[0] - .015 and bass >= b[1] - .03 and lines >= .95 * b[2] and notes >= .93 * b[3] and cut <= b[4] + .01 and lead <= b[5] + .01

    def pick(self, parts):
        w = np.array([p[2] for p in parts]) ** .5 + 1e-3
        return parts[self.rng.choice(len(w), p=w / w.sum())]

    def mutant(self):
        g, plan = self.rng, dict(self.best)
        for _ in range(g.integers(1, 4)):
            r = g.random()
            if r < .4 and self.pulse:
                p = self.pick(self.pulse)
                k = 'd%d_%d' % (p[0], p[1])
                plan[k] = int(g.choice([d for d in DUTIES if d != int(plan.get(k, p[4]))]))
            elif r < .7 and len(self.parts) > 1:
                p = self.pick(self.parts)
                k = 'b%d_%d' % (p[0], p[1])
                plan[k] = float(np.clip(plan.get(k, 0) + g.choice([-1, 1]) * g.uniform(.4, 1.5), -2, 2))
            else:
                k = str(g.choice(SEARCHED))
                low, high = RANGE[k]
                plan[k] = float(np.clip(plan.get(k, DEFAULT[k]) + (high - low) * .3 * g.standard_normal(), low, high))
        return plan

    def children(self, count):
        found = []
        if len(self.improved) > 1:  # dwie udane, niezalezne zmiany naraz
            plan = dict(self.previous)
            for _, other in reversed(self.improved[:2]):
                plan.update({k: v for k, v in other.items() if self.previous.get(k) != v})
            if text(plan) not in self.tried and self.legal(plan, 'join'):
                found.append(plan)
        for i in range(12 * count):
            if len(found) >= count:
                break
            plan = self.mutant()
            if text(plan) not in self.tried and self.legal(plan, i):
                found.append(plan)
                self.tried.add(text(plan))
        return found[:count]

    def tell(self, plans, scores):
        self.log += [(text(p, ' '), [round(float(x), 4) for x in s]) for p, s in zip(plans, scores)]
        self.previous = self.best
        self.improved = sorted(((float(s.mean()), p) for p, s in zip(plans, scores) if s.mean() > self.score), key=lambda r: -r[0])
        if self.improved:
            self.score, self.best = self.improved[0]


class Scorer:
    def __init__(self, folder, tmp, threads):
        sys.path.insert(0, os.path.abspath(folder))
        import torch
        from aimodel import Judge
        self.torch, self.judge, self.tmp, self.pool, self.count = torch, Judge(), tmp, ThreadPoolExecutor(threads), 0

    def clips(self, job):
        from scipy.io import wavfile
        number, song, plan = job
        wav, q = (os.path.join(self.tmp, '%d.%s' % (number, e)) for e in ('wav', 'txt'))
        with open(q, 'w') as f:
            f.write(text(plan) + '\n')
        subprocess.run([os.path.join(BIN, 'render.exe'), song.path, wav, str(song.limit), str(RATE), 'perceptual', q], check=True, stdout=subprocess.DEVNULL)
        x = wavfile.read(wav)[1]
        os.remove(wav), os.remove(q)
        out = []
        for start in song.starts:
            c = x[int(start * RATE):int(start * RATE) + CLIP * RATE]
            c = np.pad(c, (0, CLIP * RATE - len(c)))
            out.append((c / (np.sqrt(np.mean(c ** 2)) + 1e-9) * .1).astype('f4'))
        return out

    def __call__(self, jobs):  # [(utwor, plan)] -> [oceny klipow]
        numbered = [(self.count + i, *j) for i, j in enumerate(jobs)]
        self.count += len(jobs)
        waiting, scores = [], []

        def flush():
            if waiting:
                with self.torch.autocast('cuda', self.torch.bfloat16):
                    features = self.judge.feats(waiting)
                scores.append(self.judge.score(features).astype('f4').mean(1))
                waiting.clear()
        for a in range(0, len(numbered), 64):  # po kawalku, zeby nagrania nie zapelnily pamieci
            for clips in self.pool.map(self.clips, numbered[a:a + 64]):
                for c in clips:
                    waiting.append(c)
                    if len(waiting) == 8:
                        flush()
        flush()
        flat, at, out = np.concatenate(scores), 0, []
        for song, _ in jobs:
            out.append(flat[at:at + len(song.starts)])
            at += len(song.starts)
        return out


def export(state, target):
    rows = {}
    for line in open(state, encoding='utf-8'):
        r = json.loads(line)
        if r['plan']:
            rows[r['key']] = r['key'] + ' ' + text(r['plan'], ' ')
    with open(target + '.tmp', 'w', newline='\n') as f:
        f.writelines(row + '\n' for _, row in sorted(rows.items()))
    os.replace(target + '.tmp', target)
    return len(rows)


def main():
    a = argparse.ArgumentParser()
    a.add_argument('list'), a.add_argument('state'), a.add_argument('target')
    a.add_argument('--judge', required=True)
    a.add_argument('--generations', type=int, default=5)
    a.add_argument('--children', type=int, default=4)
    a.add_argument('--group', type=int, default=24)
    a.add_argument('--threads', type=int, default=16)
    a = a.parse_args()
    done = {json.loads(l)['key'] for l in open(a.state, encoding='utf-8')} if os.path.exists(a.state) else set()
    paths = [l.strip() for l in open(a.list, encoding='utf-8') if l.strip()]
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(a.threads) as cpu:
        score, begin, gains = Scorer(a.judge, tmp, a.threads), time.time(), []

        def load(path):
            try:
                return None if fnv(path) in done else Song(path, tmp)
            except (OSError, ValueError, subprocess.CalledProcessError) as e:
                print('pomijam', os.path.basename(path), e, flush=True)
        for at in range(0, len(paths), a.group):
            songs = list({s.key: s for s in cpu.map(load, paths[at:at + a.group]) if s and s.parts}.values())
            if not songs:
                continue
            for s, y in zip(songs, score([(s, {}) for s in songs])):
                s.first = s.score = float(y.mean())
                s.log.append(('', [round(float(x), 4) for x in y]))
            for _ in range(a.generations):
                plans = list(cpu.map(lambda s: s.children(a.children), songs))
                jobs = [(s, p) for s, ps in zip(songs, plans) for p in ps]
                if not jobs:
                    break
                results = iter(score(jobs))
                for s, ps in zip(songs, plans):
                    s.tell(ps, [next(results) for _ in ps])
            with open(a.state, 'a', encoding='utf-8') as f:
                for s in songs:
                    f.write(json.dumps({'key': s.key, 'file': s.path, 'first': s.first, 'score': s.score, 'plan': s.best, 'starts': s.starts, 'parts': s.parts, 'log': s.log}, ensure_ascii=False) + '\n')
                    done.add(s.key)
            gains += [s.score - s.first for s in songs]
            print('%d/%d  zysk sredni %+.4f, tej grupy %+.4f, %.0f s, planow %d' % (min(at + a.group, len(paths)), len(paths), np.mean(gains), np.mean(gains[-len(songs):]), time.time() - begin, export(a.state, a.target)), flush=True)


if __name__ == '__main__':
    main()
