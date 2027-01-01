"""Gra zdarzenia MIDI w dowolnym pluginie VST2 przez vsthost64.exe z foo_midi albo w NesVrc6Export.exe.
Sound Canvas VA: tylko jeden VstHost naraz. Host otwiera trzy instancje, a wiecej ten plugin nie obsluguje."""
import io, struct, subprocess, threading
import mido, numpy as np

GS_RESET = bytes([0xF0, 0x41, 0x10, 0x42, 0x12, 0x40, 0x00, 0x7F, 0x00, 0x41, 0xF7])

def synth(host, path, rate=48000, timeout=100):
    return Converter(path, rate) if path.lower().endswith('.exe') else VstHost(host, path, rate, timeout)

class Converter:
    """Konwerter daje kazdy utwor tak glosno, jak sie da. Zeby zmierzyc prawdziwa glosnosc, na koncu gra nuta trojkata, ktory ma zawsze te sama."""
    TRIANGLE, LENGTH = 0.0364, .5 # RMS nuty wzorcowej
    def __init__(self, path, rate): self.path, self.rate = path, rate
    def play(self, events, seconds):
        end = seconds + 1; song, track, now = mido.MidiFile(ticks_per_beat=1000), mido.MidiTrack(), 0 # 120 BPM: 2000 taktow na sekunde
        for t, b in [*events, *((end, [0xB0 | c, 120, 0]) for c in range(15)), (end, [0xBF, 7, 127]), (end, [0xCF, 33]), (end + .1, [0x9F, 33, 100]), (end + .1 + self.LENGTH, [0x8F, 33, 0])]:
            at = max(now, round(t * 2000)); track.append(mido.Message.from_bytes(list(b), time=at - now)); now = at
        song.tracks.append(track); data = io.BytesIO(); song.save(file=data)
        out = subprocess.run([self.path, '--pipe', '--sample-rate', str(self.rate)], input=data.getvalue(), stdout=subprocess.PIPE, check=True).stdout
        raw = np.frombuffer(out[44:], 'u1').reshape(-1, 3).astype(np.int32); x = ((raw[:, 0] << 8 | raw[:, 1] << 16 | raw[:, 2] << 24) >> 8) / 2 ** 23
        mark = x[int((end + .2) * self.rate):int((end + self.LENGTH) * self.rate)]
        return (x[:int(seconds * self.rate)] * self.TRIANGLE / mark.std())[:, None]
    def __enter__(self): return self
    def __exit__(self, *e): pass

class VstHost:
    def __init__(self, host, dll, rate=48000, timeout=100):
        units = np.frombuffer(dll.encode('utf-16-le'), '<u2').astype(np.uint64)
        check = int(sum(int(c) * 820109 & 0xFFFF for c in units) & 0xFFFFFFFF)
        self.rate = rate
        self.p = subprocess.Popen('"%s" "%s" %x' % (host, dll, check), stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        self.guard = threading.Timer(timeout, self.p.kill); self.guard.daemon = True; self.guard.start() # np. wisi na okienku z bledem
        self._ok(); n = [self._u32() for _ in range(6)]
        self.name = [self.p.stdout.read(k).decode('latin1') for k in n[:3]][0]; self.outputs = n[5]
        self._send(5, 4, rate); self._ok()

    def _u32(self):
        b = self.p.stdout.read(4)
        if len(b) < 4: raise RuntimeError('host zakonczyl prace, kod %s' % self.p.wait())
        return struct.unpack('<I', b)[0]
    def _ok(self):
        r = self._u32()
        if r: raise RuntimeError('host odpowiedzial bledem %d' % r)
    def _send(self, *v, raw=b''): self.p.stdin.write(struct.pack('<%dI' % len(v), *v) + raw); self.p.stdin.flush()

    def play(self, events, seconds, block=4096):
        """events: [(sekundy, bajty)] rosnaco -> [probki, kanaly]"""
        out, i, total = [], 0, int(seconds * self.rate)
        for start in range(0, total, block):
            k = min(block, total - start)
            while i < len(events) and events[i][0] * self.rate < start + k:
                at, b = max(0, int(events[i][0] * self.rate) - start), bytes(events[i][1]); i += 1
                if b[0] == 0xF0: self._send(11, len(b), at, raw=b)
                else: self._send(10, b[0] | (b[1] if len(b) > 1 else 0) << 8 | (b[2] if len(b) > 2 else 0) << 16, at)
                self._ok()
            self._send(9, k); self._ok()
            out.append(np.frombuffer(self.p.stdout.read(k * 4 * self.outputs), '<f4').reshape(-1, self.outputs))
        return np.concatenate(out)

    def close(self):
        self._send(0); self.p.wait(10); self.guard.cancel()
    def __enter__(self): return self
    def __exit__(self, *e):
        self.guard.cancel()
        if e[0]: self.p.kill()
        else: self.close()

def events_of(path, limit=1e9):
    out, t = [], 0.0
    for m in mido.MidiFile(path, clip=True):
        t += m.time
        if t > limit: break
        if not m.is_meta: out.append((t, m.bytes()))
    return out, min(t, limit)
