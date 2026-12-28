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
3. **Planning by part** (`NoteRouter`). NES channels are given to parts (MIDI channels), not to single notes. The four pulse channels sound alike, so it only matters how many of them each part gets and who gets the saw and the triangle. That is few enough combinations to find the best one exactly at every attack. A split gains for the weight of its parts (melody most, further chord notes less) and loses for every audible fault it would cause: a cut note, a line that falls silent or changes waveform, a missing top note. A silent part keeps a weak claim to its channels. A part in unison with a more important one gives way; a bass that belongs on the triangle counts as more important there, since it takes no pulse from anyone. The triangle always plays at full volume, so a part that should be much quieter is kept off it.
4. **One sound per part.** Saw and triangle do sound different, so a chord is never spread over different waveforms.
5. **Choosing notes.** When a part has more notes than channels, it keeps the voice that is outermost in the whole song: usually the top one, the bottom one if nothing else plays the bass. While that voice holds a note, no inner voice of the same part can take its channel. A note that merely overlaps the next one (legato) is not held in this sense and gives way. Voices never cross: notes and channels are matched in pitch order with the smallest total leap.

Decisions are made only at an attack: a skipped note never enters late, and a sounding note never moves to another channel.

Noise and DPCM work separately: a new hit replaces the old one only if it is worth more than what is left of its decay. A snare is noise, with a DPCM layer added when that channel is free (always tried in 808-type kits, otherwise only if a crash holds the noise channel), so a simultaneous kick does not remove it.

## Score router (this branch)

On this branch `ScoreRouter` replaces the router described above. Each note has points and the plan for the next 500 ms collects as many as it can (beam search, renewed at every attack; only its first moment is carried out).

- Points grow with loudness and slightly with length, and fall with a slow attack, a foreign waveform and the number of notes the part plays at once. The top line of each part, the highest loud note and the lowest one get a bonus; short ornaments get less of it.
- A tone that already sounds is worth a tenth. Cutting a note costs up to eight times its points, in proportion to what is left of it. Silencing a line or moving it to another waveform costs too.
- There are no song-wide statistics. The router only remembers the waveform each line used within the last second.

| | Main router | Score router |
|---|---|---|
| Notes played differently in the second pass of a loop (60 songs) | 6-12% | 0-3% |
| Notes played differently when simultaneous notes arrive in another order | 2-7% | 0% |
| GroovaScore, 120 songs not used for tuning | reference | -0.026 +-0.006, better in 38% |

`looptest` measures the first two rows.

## Loudness

The balance between instruments follows Roland Sound Canvas VA. Each GM program was measured on both synths at eight pitches with the Zwicker model (ISO 532-1), and the difference became a gain table by program and key (`LoudnessTable.h`). Noise drums have a gain for each key of each kit. In 808-type kits the snare uses two channels, noise and DPCM; it was measured as one sound, and the noise layer balances the sum. The NES mixer is not linear, so a hit sounds louder or quieter depending on where the last DPCM sample ended; hits were therefore measured both alone and after a kick, and averaged. Attack, decay and release times were measured on Sound Canvas VA too.

The one exception is very quiet notes: they play at the lowest of the 16 volume steps instead of falling silent.

Two things were set with GroovaScore (see below): every note starts with a 60 ms accent, and each instrument has its own pulse width. All three widths stay in use: 1/2 for 15% of the time (square lead, flute, violin, harp), 1/4 for 26% (brass, saxophones, most guitars) and 1/8 for 58% (pianos, string ensembles, distortion guitar), which gives two different widths in an average song. Loudness was measured again with both in place: sustained and plucked instruments differed from Sound Canvas VA by 0.4 phons (standard deviation), 1.9 at most, before the last correction.

Velocity, volume and expression follow the GM curve, 40 log10(x/127) dB each, also as in Sound Canvas VA.

How much a part matters to the router is a separate number: the same GM curve plus one constant per instrument, saying how much louder it is than the average instrument at the same pitch. It does not depend on the note played. With loudness by key, a bass line lost its channel whenever it went down, only because low notes sound quieter. Melody detection uses only velocity, volume and expression.

## How it is measured

**GroovaScore** (the MusicJudge paper) is a neural model that rates music by ear, without a reference. Its instrumental version was chosen because it agrees with the listener's verdicts on earlier versions of this plugin: it prefers the better one in 64-70% of 130 songs. SongEval failed the same test. GroovaScore's licence allows only non-commercial research, so neither the model nor the script that runs it is in this repository.

More than 100 variants were scored on 112 songs, all with the same model. What it showed:

- Helpful and used: the attack accent.
- Pulse widths: 455 songs were scored with random widths for every instrument, 14 times each. The model prefers narrow pulses in high registers and 1/4 between keys 48 and 59; which instrument plays makes no difference to it. 1/8 for everything scores only about 0.005 higher, which is within the noise, so the widths were chosen for variety. The set beats the converter's widths and equals the previous, less varied one.
- Helpful but left out: repeating the melody on a second, slightly detuned pulse. It scores higher in 83% of songs, but a synthesizer should play the notes in the file and not add voices of its own. It also took channels from 2-3% of the notes.
- Useless or harmful: arpeggios instead of missing chord notes, putting skipped notes on free channels, echo, vibrato, changing the duty during a note, a preview longer than 200 ms.
- Not to be trusted: a low-pass filter raises the score in 99% of songs, but it does the same to Sound Canvas VA itself, so this is a taste of the model and not a flaw of the plugin. Effects outside the chip are left out anyway.
- 11 of 28 routing parameters made no difference together and were removed.

Result on 120 other songs, not used for tuning. They also served to compare variants of the doubling, which is no longer in the plugin, and to check the pulse widths:

| Compared with | Songs where this version scores higher |
|---|---|
| the version before loudness balancing | 62% |
| the version with loudness balancing (a20993d) | 78% |
| 1d0a864, which cut the melody in Chaos King | 58% |

The model does not notice a melody note that is cut short: turning off the rule that protects it changes nothing in the score. That is why the lead melody is measured separately.

**Lead melody.** `faults` also reports, separately, how often the lead line breaks: a note cut short, a note missing between played ones, a change of waveform. These are plain counts, since one such break can ruin a song. The lead is the part whose top voice is most often the highest of the loud ones within 4 seconds either way, or the labelled track where a file has one. `faults --where` lists the times.

**`faults`** counts audible faults per minute in what the NES channels play: cut notes, lines that flicker, missing top or bottom notes, uneven chords, a triangle that is too loud. A fault weighs as much as its note is loud compared with everything else sounding at that moment, in sones. The kinds are not weighed against each other, because nobody has measured how much each one bothers a listener, so the total is only a warning light.

| Per minute | Before loudness balancing | a20993d | This version |
|---|---|---|---|
| Lead breaks, 62 ShinkoNetCavy songs | 1.6 | 1.6 | **0.7** |
| Lead breaks, 68 songs with a labelled melody | 1.0 | 0.8 | **0.4** |
| Lead breaks, 378 mixed songs | 2.3 | 2.4 | **1.4** |
| All faults, ShinkoNetCavy | 46.9 | 40.2 | 56.6 |

The first column is the old router with the current sound. The total is higher mostly because of uneven chords and missing bass notes; the listener finds breaks in the melody far worse than those.

`evaluate` guards against buying cleanliness with silence. It weighs notes by partial loudness and reports how much of the melody and bass survives in the same 508 songs:

| Router | Melody | Bass | Labelled melody (68 other songs) |
|---|---|---|---|
| **this plugin** | **0.967** | **0.910** | **0.960** |
| converter rules, without song lookahead | 0.885 | 0.748 | 0.878 |
| oldest-note stealing | 0.845 | 0.807 | 0.858 |

"Converter rules" is the note priority from MidiToFamiTrackerConverter, not the whole converter: its channel assignment needs the complete song.

## Known limits

- **Uneven chords.** Of two neighbouring chords of a part, one often loses a note. This is the most common fault left.
- **200 ms latency.** foo_midi does not compensate for it, and its default "Never loop" stops at the last MIDI event, which cuts the final 200 ms. About 30% of 577 test songs would lose their last attack. Choose "Never loop. Use decay time" in foo_midi instead. Playing live from a keyboard is impractical.
- **No console filters** (90 Hz, 440 Hz, 14 kHz), by design. Only the 1 Hz high-pass from NitroNES stays: the NES mixer output is never negative, and this removes the DC offset.
- **No limiter.** At the default volume (50%) the loudest of 584 test songs peaks at 0.87 of full scale. Near 100% loud songs can clip.
- **Mono.** MIDI pan is ignored.
- **Sound effects** (GM programs 121-127, SFX kits) are silent.
- Triangle and DPCM have no volume control, as on the real chip, so notes play there at full volume and long releases are cut short.
- Pulse and noise have 16 volume steps, so very quiet notes are louder than they should be.
- **GS variations** (bank select) play as the basic GM instrument, so their loudness and envelope can be off.

## Tests

- `ctest --test-dir build/release` after building `robustness_test` and `chip_test`. The first feeds random MIDI. The second compares every channel with the NitroNES classes and needs that repository next to this one.
- `python tests/host_test.py <vsthost64.exe> <NesVrc6.dll> <render.exe> <song.mid>` plays a song through foo_midi's own plugin host and checks that the result equals `render`.

## Retuning

`tools/py` holds the scripts, each with usage in its header:

| Script | Purpose |
|---|---|
| `calibrate_programs.py`, `gen_tables.py` | measure envelopes of GM instruments on a VST synth, generate `ProgramTable.h` and `SampleData.h` |
| `measure_loudness.py`, `usage.py`, `gen_loudness.py` | measure instrument loudness on a VST synth, find the pitches each instrument usually plays, generate `LoudnessTable.h` |
| `compare_channels.py` | compare the balance between channels of real songs with Sound Canvas VA |
| `find_labels.py`, `make_lists.py` | find songs with a named melody track, split songs into training and test lists |
| `train_melody.py` | train melody detection from `evaluate --dump` |
| `tune.py` | tune `RouterParams` with `faults --serve` (not used for the current weights) |
| `roll.py` | draw what each channel plays |
| `audio_check.py` | compare with a soundfont render |

They need Python with numpy, scipy, matplotlib, mido, torch and mosqito, and BASS/BASSMIDI and `vsthost64.exe` from foo_midi. Never run more than one `vsthost64.exe` with Sound Canvas VA at a time: it fails with "Parameter File1 Read Error".

## Background

- D. Huron, [Tone and Voice](https://www.scilit.net/publications/94cabd5623d929e69eb16f5bd5ad72a0) and [Voice Leading](https://muse.jhu.edu/book/47915): voice leading derived from perception, dominance of the highest voice
- [Equivalent rectangular bandwidth](https://en.wikipedia.org/wiki/Equivalent_rectangular_bandwidth) and [auditory masking](https://en.wikipedia.org/wiki/Auditory_masking): basis of the loudness model
- Simonetta et al., [melody line identification](https://arxiv.org/abs/1906.10547): why "the highest note is the melody" is not enough
- Nakamura and Yoshii, [statistical piano reduction](https://arxiv.org/abs/1808.05006): reduction as a trade-off between fidelity and playability
