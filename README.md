# NES VRC6 VSTi

A VST2 instrument that plays any General MIDI stream on an emulated NES sound chip (2A03) with the Konami VRC6 expansion: 4 pulses, sawtooth, triangle, noise and DPCM. It decides by itself, in real time, which notes are worth playing and on which channel. There is nothing to configure per song.

Built for foobar2000 with [foo_midi](https://github.com/stuerp/foo_midi). Instruments, drum mapping and DPCM samples come from MidiToFamiTrackerConverter, the sound chip from NitroNES.

## Install

1. `cmake --preset release` and `cmake --build --preset release` (CMake, Ninja, MinGW-w64 g++).
2. Copy `build/release/NesVrc6.dll` into the VST folder set in foobar2000 under *Preferences > Playback > Decoding > MIDI*.
3. Select **NES VRC6** as the player on the same page.

The DLL is 64-bit and has no dependencies. Its only parameter is the volume.

## How routing works

The plugin plays everything 200 ms late, so it knows that much of the future. Beyond that it decides from what has sounded so far.

1. **Looking ahead** (`Arranger`, `Synth`). Every event is announced on arrival and played 200 ms later. The delay is constant, so rhythm does not change. Notes due within 21 ms count as one chord, since chord notes often arrive a few milliseconds apart. The rest of the preview tells the router which parts are about to enter and which notes are short. Longer previews, tried up to 1 s, gain little more.
2. **Role detection** (`ChannelAnalyzer`). For each MIDI channel it tracks how often it is the top or bottom voice, how monophonic, loud and varied it is, and so on. A softmax regression, trained on songs whose melody track is labelled, turns this into the probability that the channel carries the melody.
3. **Planning by part** (`NoteRouter`). NES channels are given to parts (MIDI channels), not to single notes. The four pulse channels sound alike, so it only matters how many of them each part gets and who gets the saw and the triangle. That is few enough combinations to find the best one exactly at every attack. A split gains for the weight of its parts (melody most, further chord notes less) and loses for every audible fault it would cause: a cut note, a line that falls silent or changes waveform, a chord thinner than the one before. A silent part keeps a weak claim to its channels. A part in unison with a more important one gives way.
4. **One sound per part.** Saw and triangle do sound different, so a chord is never spread over different waveforms.
5. **Choosing notes.** When a part has more notes than channels, it keeps the voice that is outermost in the whole song: usually the top one, the bottom one if nothing else plays the bass. Notes already played by a more important part are dropped first. A note that a better one of its part would cut before half its length does not start at the expense of a longer note, and a held note resists being cut that early. Voices never cross: notes and channels are matched in pitch order with the smallest total leap.

Decisions are made only at an attack: a skipped note never enters late, and a sounding note never moves to another channel.

Noise and DPCM work separately: a new hit replaces the old one only if it is worth more than what is left of its decay. A snare is noise, with a DPCM layer added when that channel is free (always tried in 808-type kits, otherwise only if a crash holds the noise channel), so a simultaneous kick does not remove it.

## How it is measured

`faults` counts audible faults per minute in what the NES channels play. It rewards neither the number of notes played nor similarity to the original: leaving out a whole part is not a fault. Each fault weighs as much as the loudness of its note. Averages for 62 songs from the ShinkoNetCavy collection, not used for tuning:

| Faults per minute | Oldest-note stealing | Previous version | This plugin |
|---|---|---|---|
| Line changes waveform | 198.8 | 0.6 | **0.4** |
| Line flickers on and off | 28.0 | **1.3** | 1.6 |
| Stray note of a silent part | 2.4 | **1.4** | 1.6 |
| Note cut before half its length | 53.1 | 3.0 | **2.9** |
| Top note of the song missing | 10.2 | 3.3 | **2.0** |
| Bottom note of the song missing | 5.8 | **1.6** | 2.2 |
| Chord thinner than its neighbour | 21.5 | 23.5 | **18.7** |
| Loud note skipped while a pulse is idle | **0** | 5.5 | 2.6 |
| **Total** | 319.8 | 40.2 | **32.0** |

Other songs not used for tuning: 21.5 to **16.7** for 68 with a labelled melody, 25.8 to **21.5** for 378 mixed ones. Of all 508, 315 improved and 87 got worse by more than 0.5.

`tune.py` (CMA-ES) set the weights on 1047 songs. A rise of any kind of fault in any group of songs is penalised extra, so the result depends less on how the kinds are weighed against each other. The measure itself is a model of a listener, checked only against one person's verdicts on two songs. It ignores drums and does not notice a part playing on a waveform that is not its own, so the two weights behind these are set by hand.

`evaluate` guards against buying cleanliness with silence. It weighs notes by partial loudness and reports how much of the melody and bass survives:

| Router | Melody | Bass | Labelled melody (68 other songs) |
|---|---|---|---|
| **this plugin** | **0.961** | **0.910** | **0.948** |
| converter rules, without song lookahead | 0.881 | 0.705 | 0.873 |
| oldest-note stealing | 0.794 | 0.789 | 0.861 |

"Converter rules" is the note priority from MidiToFamiTrackerConverter, not the whole converter: its channel assignment needs the complete song.

## Known limits

- **Uneven chords.** Of two neighbouring chords of a part, one often loses a note. This is the most common fault left.
- **200 ms latency.** foo_midi does not compensate for it, and its default "Never loop" stops at the last MIDI event, which cuts the final 200 ms. About 30% of 577 test songs would lose their last attack. Choose "Never loop. Use decay time" in foo_midi instead. Playing live from a keyboard is impractical.
- **No console filters** (90 Hz, 440 Hz, 14 kHz), by design. Only the 1 Hz high-pass from NitroNES stays: the NES mixer output is never negative, and this removes the DC offset.
- **No limiter.** At the default volume (50%) the loudest of 584 test songs peaks at 0.80 of full scale. Near 100% loud songs can clip.
- **Mono.** MIDI pan is ignored.
- **Sound effects** (GM programs 121-127, SFX kits) are silent.
- Triangle and DPCM have no volume control, as on the real chip, so quiet notes play there at full volume. Elsewhere, noise included, volume is velocity x volume x expression, as in the converter, times the instrument envelope. High notes are softer, also as in the converter.

## Tests

- `ctest --test-dir build/release` after building `robustness_test` and `chip_test`. The first feeds random MIDI. The second compares every channel with the NitroNES classes and needs that repository next to this one.
- `python tests/host_test.py <vsthost64.exe> <NesVrc6.dll> <render.exe> <song.mid>` plays a song through foo_midi's own plugin host and checks that the result equals `render`.

## Retuning

`tools/py` holds the scripts, each with usage in its header:

| Script | Purpose |
|---|---|
| `calibrate_programs.py`, `gen_tables.py` | measure GM instruments on a soundfont, generate the tables in `src/music` |
| `find_labels.py`, `make_lists.py` | find songs with a named melody track, split songs into training and test lists |
| `train_melody.py` | train melody detection from `evaluate --dump` |
| `tune.py` | tune `RouterParams` with `faults --serve` |
| `roll.py` | draw what each channel plays |
| `audio_check.py` | compare with a soundfont render |

They need Python with numpy, scipy, matplotlib, mido and torch, and BASS/BASSMIDI from foo_midi.

## Background

- D. Huron, [Tone and Voice](https://www.scilit.net/publications/94cabd5623d929e69eb16f5bd5ad72a0) and [Voice Leading](https://muse.jhu.edu/book/47915): voice leading derived from perception, dominance of the highest voice
- [Equivalent rectangular bandwidth](https://en.wikipedia.org/wiki/Equivalent_rectangular_bandwidth) and [auditory masking](https://en.wikipedia.org/wiki/Auditory_masking): basis of the loudness model
- Simonetta et al., [melody line identification](https://arxiv.org/abs/1906.10547): why "the highest note is the melody" is not enough
- Nakamura and Yoshii, [statistical piano reduction](https://arxiv.org/abs/1808.05006): reduction as a trade-off between fidelity and playability
