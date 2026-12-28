"""Test calosciowy: laduje plugin prawdziwym hostem foo_midi (vsthost64.exe), gra MIDI po tym samym
protokole potokowym co foobar2000 i porownuje dzwiek z narzedziem `render`. Podaje hostowi sciezke utworu tak jak przerobione
foo_midi; gdy obok wtyczki lezy NesVrc6.plans z planem utworu, `render` dostaje ten sam plan.
Uzycie: host_test.py <vsthost64.exe> <NesVrc6.dll> <render.exe> <plik.mid> [sekundy] [wynik.wav]"""
import os, struct, subprocess, sys, tempfile, time
import mido, numpy as np
from scipy.io import wavfile

host, dll, render, midi = sys.argv[1:5]; limit = float(sys.argv[5]) if len(sys.argv) > 5 else 60
dll, render = os.path.abspath(dll), os.path.abspath(render); SR, BLOCK = 44100, 4096
units = np.frombuffer(dll.encode('utf-16-le'), '<u2').astype(np.uint64)
check = int(sum(int(c) * 820109 & 0xFFFF for c in units) & 0xFFFFFFFF)   # (WCHAR)(c * 820109), suma w uint32
h = 14695981039346656037
for b in open(midi, 'rb').read(): h = (h ^ b) * 1099511628211 & 0xFFFFFFFFFFFFFFFF
plans = os.path.splitext(dll)[0] + '.plans'; plan = None
if os.path.exists(plans): plan = next((l.split()[1:] for l in open(plans) if l.startswith('%016x' % h)), None)
print('plan utworu:', ' '.join(plan) if plan else 'brak')
p = subprocess.Popen('"%s" "%s" %x' % (host, dll, check), stdin=subprocess.PIPE, stdout=subprocess.PIPE, env={**os.environ, 'FOO_MIDI_FILE': os.path.abspath(midi)})
def u32(): 
    b = p.stdout.read(4)
    if len(b) < 4: raise SystemExit('host zakonczyl prace, kod %s' % p.wait())
    return struct.unpack('<I', b)[0]
def send(*v, raw=b''): p.stdin.write(struct.pack('<%dI' % len(v), *v) + raw); p.stdin.flush()
def ok():
    r = u32(); assert r == 0, 'host odpowiedzial bledem %d' % r
ok(); n = [u32() for _ in range(6)]; name, vendor, product = (p.stdout.read(k).decode() for k in n[:3])
print('plugin: %r, producent %r, wersja %d, id %08x, wyjsc %d' % (name, vendor, n[3], n[4], n[5]))
assert n[5] == 2 and name
send(5, 4, SR); ok()
ev, t = [], 0.0
for m in mido.MidiFile(midi, clip=True):
    t += m.time
    if not m.is_meta: ev.append((t, m.bytes()))
total = int(min(limit, t + 1) * SR); out, i, slow = [], 0, 0.0
for start in range(0, total, BLOCK):
    k = min(BLOCK, total - start)
    while i < len(ev) and ev[i][0] * SR < start + k:
        at, b = max(0, int(ev[i][0] * SR) - start), ev[i][1]; i += 1
        if b[0] == 0xF0: send(11, len(b), at, raw=bytes(b))
        else: send(10, b[0] | (b[1] if len(b) > 1 else 0) << 8 | (b[2] if len(b) > 2 else 0) << 16, at)
        ok()
    a = time.perf_counter(); send(9, k); ok(); d = p.stdout.read(k * 8); slow = max(slow, time.perf_counter() - a) if start else slow
    out.append(np.frombuffer(d, '<f4').reshape(-1, 2))
send(0); code = p.wait(10)
x = np.concatenate(out); assert len(x) == total and np.isfinite(x).all() and (x[:, 0] == x[:, 1]).all()
w = os.path.join(tempfile.gettempdir(), 'host_test_%d.wav' % os.getpid())
q = w + '.txt'; open(q, 'w').write('\n'.join(' '.join(plan[i:i + 2]) for i in range(0, len(plan), 2)) if plan else '\n')
subprocess.run([render, midi, w, str(total / SR), str(SR), 'perceptual', q], check=True, stdout=subprocess.DEVNULL); r = wavfile.read(w)[1]; os.remove(w); os.remove(q)
k = min(len(r), total); err = float(np.abs(r[:k] - x[:k, 0]).max()); c = float(np.corrcoef(r[:k], x[:k, 0])[0, 1])
print('zagrane %.1f s, szczyt %.2f, najwolniejszy blok %.2f ms, korelacja z render %.6f, max roznica %.4f, kod wyjscia %s' % (total / SR, np.abs(x).max(), slow * 1000, c, err, code))
if len(sys.argv) > 6: wavfile.write(sys.argv[6], SR, x)
assert np.abs(x).max() > .05 and c > .98, 'dzwiek z hosta rozni sie od render'
print('OK')
