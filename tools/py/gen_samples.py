"""Robi src/music/samples/*.wav (mono, 8 bitow, 22050 Hz) i src/music/Samples.h.
Uzycie: gen_samples.py <src/music> [<vsthost64.exe> <SOUND Canvas VA.dll>]; bez Sound Canvas VA robi sam plik Samples.h
Stopy, kociol i ton werbla sa policzone tutaj, czesc perkusjonaliow nagrana z Sound Canvas VA. Pozostale pliki
(IMPORTED) nie powstaja tym skryptem: zostaja takie, jakie sa w katalogu, a tu jest tylko ich pochodzenie."""
import glob, os, sys, wave
from fractions import Fraction
import numpy as np
from scipy.signal import resample_poly
from vst_host import VstHost, GS_RESET
SR, OUT, LONGEST = 48000, 22050, .98 # dluzej niz 0,98 s probka DPCM nie zagra
CLEAN = 0 # dB(A), najmniejsza przewaga dzwieku nad szumem; przy 3 gra za duzo za glosnych uderzen (GroovaScore -0.006)

def sweep(high, low, fall, seconds, decay=None):
    """Sinus, ktorego wysokosc opada z `high` do `low` Hz ze stala czasowa `fall`, a glosnosc liniowo do zera albo wykladniczo (`decay`)."""
    t = np.arange(int(seconds * SR)) / SR; loud = 1 - t / seconds if decay is None else np.exp(-t / decay) * np.clip((seconds - t) / .03, 0, 1)
    return np.sin(2 * np.pi * (low * t + (high - low) * fall * (1 - np.exp(-t / fall)))) * loud

def click(x):
    """Trzask bijaka: 3 ms szumu na poczatku stopy."""
    n = int(.003 * SR); return x + np.pad(.5 * np.random.default_rng(1).uniform(-1, 1, n) * np.linspace(1, 0, n), (0, len(x) - n))

# Niskie dzwieki musza byc krotkie i czyste. Szum DPCM jest zawsze tak samo glosny, wiec w dlugim, cichym ogonie slychac same trzaski,
# a szybko powtarzane uderzenia zlewaja sie w pomruk. GroovaScore tez je woli: kociol +0.04, stopa +0.02 wobec nagran. Sinus dluzszy niz 0,3 s brzmi sztucznie.
MADE = dict(kick=sweep(260, 60, .03, .28), kick_room=sweep(400, 60, .02, .28), kick_hiphop=sweep(180, 45, .05, .2), kick_techno=sweep(400, 60, .02, .2), kick_power=sweep(260, 60, .03, .2),
            kick_electronic=click(sweep(180, 60, .03, .2)), kick_808=sweep(150, 50, .04, .28), kick_dance=sweep(600, 55, .015, .2), kick_jazz=sweep(180, 60, .03, .2), kick_orchestra=sweep(120, 45, .04, .3),
            snare_techno=sweep(260, 140, .02, .12), snare_electronic=sweep(330, 170, .02, .15),
            snare_808=sweep(234, 180, .01, .1) + .6 * sweep(429, 330, .01, .1), snare_jazz=sweep(330, 170, .02, .06),
            tom=sweep(221, 130, .03, .18), tom_hiphop=sweep(200, 110, .03, .2), tom_jazz=sweep(240, 150, .02, .15), timpani=sweep(150, 87.3, .015, .35, .12))
# nazwa: (program zestawu, klawisz)
RECORDED = dict(clap_808=(25, 39), side_stick=(0, 37), side_stick_808=(11, 37), claves=(0, 75), wood_block=(0, 76), cowbell=(0, 56), cowbell_808=(25, 56), bongo=(25, 60), conga=(0, 63), stick=(0, 31), dum=(49, 65), tak=(49, 79),
                tom_606=(28, 47), tom_power=(0, 47), tom_808=(25, 47), tom_dance=(27, 47))
SHORT = dict(dum=(.3, .18), tak=(.1, .06), tom_power=(.25, .17), tom_808=(.25, .15), tom_dance=(.25, .15)) # s: dlugosc i wyciszenie. Nagrany tom ma alikwoty, ktorych brak sinusowi: przy tej samej energii jest 9 fonow glosniejszy
# (program, klawisz, wariacja GS) na zwyklym kanale. Orchestra hit to Bam Hit: zwykly ma 0,8 s, a jego ogon na DPCM warczy
MELODIC = dict(wood=(115, 60, 0), orchestra_hit=(55, 65, 19), taiko=(116, 60, 0), tom_synth=(118, 60, 0))
IMPORTED = dict(tom_room='modul FamiTrackera, hEYDON', snare_hiphop='gra Ninja Gaiden', snare='to samo 3 poltony wyzej') | {n: f'Yamaha S-YXG2006LE, bank 127, program {p}, klawisz {k}' for n, p, k in (
    ('snare_power', 0, 38), ('snare_room', 8, 38), ('snare_dance', 25, 40), ('tom_electronic', 24, 47), ('timbale', 24, 65))}

def shape(x, short=None):
    if short: x = x[np.nonzero(abs(x) > .02 * abs(x).max())[0][0]:][:int(short[0] * SR)].copy(); n = int(short[1] * SR); x[-n:] *= np.linspace(1, 0, n) ** 1.5
    ratio = Fraction(OUT, SR); x = resample_poly(np.asarray(x, float), ratio.numerator, ratio.denominator); x /= abs(x).max()
    x = x[max(0, np.nonzero(abs(x) > .02)[0][0] - 8):][:int(LONGEST * OUT)]
    x = x[:np.nonzero(abs(x) > .012)[0][-1] + 60]; fade = min(300, len(x) // 4); x[-fade:] *= np.linspace(1, 0, fade)
    return x / abs(x).max()

def save(path, x):
    with wave.open(path, 'wb') as w: w.setnchannels(1); w.setsampwidth(1); w.setframerate(OUT); w.writeframes(np.round(128 + 127 * x).astype('u1').tobytes())

def quietest(path):
    """Najnizszy poziom (dB), na ktorym dzwiek jest jeszcze glosniejszy od szumu DPCM, w dB(A). Koduje tak samo jak Dpcm.h, wszystkie poziomy naraz."""
    with wave.open(path) as w: x = (np.frombuffer(w.readframes(w.getnframes()), 'u1') - 128.) / 127
    rate = 1789773 / 54; crossings = np.count_nonzero(np.diff(x[:OUT // 10] > 0)); low = crossings * OUT < 800 * min(len(x), OUT // 10)
    levels = np.arange(0, -25, -1); gain = 62 * 10 ** (levels / 20); quiet = np.minimum(4, .4 * gain) / gain if low else np.zeros(len(gain))
    ends = np.array([np.nonzero(abs(x) >= q)[0][-1] + 1 for q in quiet]); at = np.arange(1, int(min(len(x) * rate / OUT, 4081 * 8))) * OUT / rate
    wave_ = np.interp(at, np.arange(len(x)), x)[:, None] * gain * np.clip((ends - at[:, None]) / (.012 * OUT), 0, 1)
    out = np.empty_like(wave_); level = np.zeros(len(gain))
    for i, w in enumerate(wave_): level = np.clip(level + np.where(w > level, 2, -2), -64, 62); out[i] = level
    f = np.maximum(np.fft.rfftfreq(len(at), 1 / rate), 10)
    a = (12194 ** 2 * f ** 4 / ((f ** 2 + 20.6 ** 2) * np.sqrt((f ** 2 + 107.7 ** 2) * (f ** 2 + 737.9 ** 2)) * (f ** 2 + 12194 ** 2))) ** 2 * (f < 14000)
    noise = np.where(at[:, None] < ends, out - wave_, 0); power = lambda y: (abs(np.fft.rfft(y - y.mean(0), axis=0)) ** 2 * a[:, None]).sum(0)
    ratio = 10 * np.log10(power(wave_) / power(noise)); return int(levels[np.nonzero(ratio >= CLEAN)[0][-1]]) if (ratio >= CLEAN).any() else int(levels[ratio.argmax()])

def record(host, dll):
    step, events, at = 2.0, [(0, GS_RESET)] + [(.2, [0xB0 | ch, c, v]) for ch in (0, 9) for c, v in ((91, 0), (93, 0), (7, 127))], {}
    for i, (name, (program, key, *variation)) in enumerate((RECORDED | MELODIC).items()):
        t = .5 + i * step; at[name] = t; ch = 0 if name in MELODIC else 9
        events += [(t - .12, [0xB0 | ch, 0, *variation])] * len(variation) + [(t - .1, [0xC0 | ch, program]), (t, [0x90 | ch, key, 100]), (t + 1.2, [0x80 | ch, key, 0])]
    with VstHost(os.path.abspath(host), os.path.abspath(dll), SR, timeout=300) as h: x = h.play(events, .5 + len(at) * step).mean(1)
    return {n: x[int(t * SR):int((t + step - .1) * SR)] for n, t in at.items()}

if __name__ == '__main__':
    out = sys.argv[1]; folder = out + '/samples'
    for name, x in (MADE | record(*sys.argv[2:4]) if len(sys.argv) > 2 else {}).items(): save(f'{folder}/{name}.wav', shape(x, SHORT.get(name)))
    names = sorted(MADE | RECORDED | MELODIC | IMPORTED); found = sorted(os.path.basename(p)[:-4] for p in glob.glob(folder + '/*.wav'))
    if names != found: sys.exit(f'brak: {set(names) - set(found)}, zbedne: {set(found) - set(names)}')
    with open(out + '/Samples.h', 'w', encoding='utf-8', newline='\n') as f:
        f.write('#pragma once\n// Plik generowany: tools/py/gen_samples.py. Nagrania z katalogu samples; DPCM robi z nich Dpcm.h.\n#include "Dpcm.h"\n\nnamespace samples {\nnamespace wav {\n')
        for n in names: f.write(f'inline constexpr uint8_t {n.upper()}[] = {{\n#embed "samples/{n}.wav"\n}};\n')
        f.write('} // namespace wav\n\n' + ''.join(f'inline constexpr RawSound {n.upper()}(wav::{n.upper()}, {quietest(f"{folder}/{n}.wav")});\n' for n in names) + '} // namespace samples\n')
    print(len(names), 'nagran,', sum(os.path.getsize(f'{folder}/{n}.wav') for n in names) // 1024, 'KB')
