# NES VRC6 VSTi

A VST2 instrument that plays any General MIDI stream on an emulated NES sound chip (2A03) with the Konami VRC6 expansion: 4 pulses, sawtooth, triangle, noise and DPCM. It decides by itself, in real time, which notes are worth playing and on which channel. There is nothing to configure per song.

Built for foobar2000 with [foo_midi](https://github.com/stuerp/foo_midi). Instruments, drum mapping and DPCM samples come from MidiToFamiTrackerConverter, the sound chip from NitroNES.

## Install

1. `cmake --preset release` and `cmake --build --preset release` (CMake, Ninja, MinGW-w64 g++).
2. Copy `build/release/NesVrc6.dll` into the VST folder set in foobar2000 under *Preferences > Playback > Decoding > MIDI*.
3. Select **NES VRC6** as the player on the same page.

The DLL is 64-bit and has no dependencies. Its only parameter is the volume.

## How routing works

Apart from a 21 ms delay used to collect chords, the plugin does not see the future: everything is decided from what has sounded so far.

1. **Hearing the whole chord** (`Arranger`, `Synth`). Chord notes often arrive a few milliseconds apart, so every event is delayed by a fixed 21 ms (5 ticks of 1/240 s). When the first note of a chord is due, the router already sees the rest and does not start a note that would lose its channel to a later one. The same goes for drums. The delay is constant, so rhythm does not change, and hosts can read it as plugin latency. On files with uneven chords it cuts notes dropped right after their attack from 3.6% to 0.8%.
2. **Role detection** (`ChannelAnalyzer`). For each MIDI channel it tracks how often it is the top or bottom voice, how monophonic, loud and varied it is, and so on. A softmax regression, trained on songs whose melody track is labelled, turns this into the probability that the channel carries the melody.
3. **Planning by part** (`NoteRouter`). NES channels are given to parts (MIDI channels), not to single notes. A part asks for as many voices as it plays at once. The first voice of every part counts more than further chord notes, melody and bass count most, and a part doubling a more important one counts least. A part keeps its channels through short rests. A part that gets no channel stays silent instead of slipping odd notes into gaps.
4. **Choosing notes.** When a part has more notes than channels, the outer notes stay. Each note goes to the channel of its part that last played nearest in pitch, so a line keeps one sound.

Decisions are made only at an attack: a skipped note never enters late, and a sounding note never moves to another channel.

Noise and DPCM work separately: a new hit replaces the old one only if it is worth more than what is left of its decay. A snare is noise, with a DPCM layer added when that channel is free (always tried in 808-type kits, otherwise only if a crash holds the noise channel), so a simultaneous kick does not remove it.

## How it is measured

`evaluate` scores an arrangement with knowledge of the whole song. A note's weight is its partial loudness: notes excite ERB bands and mask each other, as in hearing. The components are melody, bass, overall audible content, attacks, harmony, continuity, timbre stability and drums. `tune.py` (CMA-ES) maximises the weighted sum.

Results on 62 songs not used for tuning (ShinkoNetCavy collection):

| Router | Total | Melody | Bass | Audible content | Attacks | Continuity |
|---|---|---|---|---|---|---|
| **this plugin** | **0.938** | **0.976** | **0.917** | **0.847** | 0.903 | **0.985** |
| converter rules, without song lookahead | 0.843 | 0.881 | 0.705 | 0.757 | 0.896 | 0.777 |
| oldest-note stealing | 0.787 | 0.794 | 0.789 | 0.743 | **0.934** | 0.760 |

On 68 songs with a labelled melody track, also unseen, 96.9% of the true melody survives, against 87.3% and 86.1%.

These totals reward fitting in more notes, and an earlier note-by-note router scored as high while sounding like a jumble. `lines.py` therefore measures whether the NES channels play coherent lines. On 50 songs from the same set:

| | Note-by-note router (40 songs) | This plugin |
|---|---|---|
| Foreign note inside another part's line | 14.3% | 0.2% |
| Line jumps to a channel with another waveform | 3.5% | 0.7% |
| Notes entering after their attack | 6.5% | 0% |
| Notes cut before half their length | 4.7% | 0.6% |
| Notes played | 83% | 69% |

`trace` writes what each channel plays, for drawing piano rolls. `audio_check.py` compares the sound with the same MIDI played through an SC-55 soundfont:

| Router | Harmony | Rhythm | Bass | Lead pitch |
|---|---|---|---|---|
| **this plugin** | **0.938** | 0.762 | **0.956** | **0.612** |
| converter rules, without song lookahead | 0.934 | **0.778** | 0.947 | 0.597 |
| oldest-note stealing | 0.937 | 0.758 | 0.955 | 0.586 |

"Converter rules" is the note priority from MidiToFamiTrackerConverter, not the whole converter: its channel assignment needs the complete song.

## Known limits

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
| `tune.py` | tune `RouterParams` |
| `lines.py` | measure how coherent the lines are |
| `audio_check.py` | compare with a soundfont render |

They need Python with numpy, scipy, mido and torch, and BASS/BASSMIDI from foo_midi.

## Background

- D. Huron, [Tone and Voice](https://www.scilit.net/publications/94cabd5623d929e69eb16f5bd5ad72a0) and [Voice Leading](https://muse.jhu.edu/book/47915): voice leading derived from perception, dominance of the highest voice
- [Equivalent rectangular bandwidth](https://en.wikipedia.org/wiki/Equivalent_rectangular_bandwidth) and [auditory masking](https://en.wikipedia.org/wiki/Auditory_masking): basis of the loudness model
- Simonetta et al., [melody line identification](https://arxiv.org/abs/1906.10547): why "the highest note is the melody" is not enough
- Nakamura and Yoshii, [statistical piano reduction](https://arxiv.org/abs/1808.05006): reduction as a trade-off between fidelity and playability
