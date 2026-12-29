# NES VRC6 VSTi

A VST2 instrument that plays any General MIDI, GS or XG song on an emulated NES sound chip (2A03) with the Konami VRC6 expansion: 4 pulses, sawtooth, triangle, noise and DPCM. It reads the whole song when it loads and decides which notes are worth playing and on which channel. There is nothing to configure per song.

Built for foobar2000 with [foo_midi](https://github.com/stuerp/foo_midi). Instruments, drum mapping and DPCM samples come from MidiToFamiTrackerConverter, the sound chip from NitroNES.

## Install

1. `cmake --preset release` and `cmake --build --preset release` (CMake, Ninja, MinGW-w64 g++).
2. Copy `build/release/NesVrc6.dll` into the VST folder set in foobar2000 under *Preferences > Playback > Decoding > MIDI*.
3. Select **NES VRC6** as the player on the same page.
4. Install the patched foo_midi ("The song file" below).

The DLL is 64-bit and has no dependencies.

## Settings

The plugin has a window (in foobar2000: the *Configure* button next to the player). It shows the song being played, whether it was arranged and how long that took, how many notes found a channel, and how busy each NES channel has been. foo_midi opens the window in a separate process, so the playing one passes this through shared memory (`Status.h`); nothing is written to disk. There, changes apply from the next song.

| Setting | Default | Meaning |
|---|---|---|
| Volume | 50% | |
| VRC6 expansion | on | two more pulses and a sawtooth; off: only the channels of the NES itself (from the next song) |
| Detune equal tones | on | when several channels play the same tone, each is tuned slightly apart, so they do not cancel each other |

## Export

`build/release/NesVrc6Export.exe` saves songs as files, arranged and played by the same engine. Without options it opens a window (files can also be dropped on it or on the program); with options it works from the command line, see `--help`:

```
NesVrc6Export -f ftm,nes --rate 120 -o exported song.mid folder_with_songs
```

| Format | What it is |
|---|---|
| wav, mp3, flac, ogg | Sound, mono, by default raised to a peak of -1 dB. All but wav need `ffmpeg.exe` in the PATH or next to the program. |
| ftm | FamiTracker module, made to be edited (below). |
| nsf | Music file with its own player. The chip gets the same register values as in the plugin. |
| nes | Cartridge with mapper 24 (VRC6), up to 256 KB. Optional: a piano roll with a keyboard, channel levels and time; control with the pad (Start pauses, left and right jump, Select picks a channel, A mutes it, B plays it alone). |

The tick rate, 240 per second by default, is how often volume and pitch change; the plugin always uses 240. In AI score 120 costs 0.001 and 60 costs 0.012-0.020. A cartridge counts ticks from the picture, so there 60 means 60.1. A song that does not fit in a cartridge is saved at a lower rate and the program says so; at 240 this happened to one song in 300. Notes start on the nearest tick, which is the only difference from the plugin.

**Loop.** With this setting ftm, nsf and nes files repeat. They follow the loop markers of the MIDI file: the texts `loopStart` and `loopEnd` (also as the end of a longer name), `[` and `]`, two or more markers `Loop` (from the first to the second), controllers 116 and 117 (EMIDI, XMI), 110 and 111 (HMI), or 111 alone (RPG Maker). Without an end the loop reaches the end of the file; what follows the end of the loop is left out. A file whose loop holds only silence plays once. Without markers, or with a single `Loop`, which does not say where to go back to, the song starts again from the beginning after the last note fades. In a module the loop starts with a pattern and the last row has Bxx; NSF and nes files return to the exact tick.

**FamiTracker modules.** The song is laid out first and then played by the engine on FamiTracker's own clock, so the module follows the plugin closely. Exported by Dn-FamiTracker to NSF and played in an emulator, 24 songs (some at 60 ticks, some without VRC6) have about 98% of the sounding time of each channel in common with the plugin, and the volume differs by 0.5 dB on average.

- A row is always the same part of a beat. By default it is the longest on which the notes still fall (1/16 in two songs of three). Patterns are whole bars, about 64 rows, and start where the bar starts, also after a change of metre.
- The tempo is the BPM of the song when a row is a 1/16 (speed 6). Tempo changes are written as Fxx in the DPCM channel, only when they exceed 1.5%.
- A note between two rows gets Gxx. With exact timing off every note starts on a row.
- A song of more than 128 patterns gets longer patterns, or two patterns in which every other row is empty become one at half the speed.
- There is one instrument for each program and pulse width, with the usual envelope of its notes as a volume macro. The volume column changes in the middle of a note only when the note departs from it. Arpeggios are instruments too, one for each chord shape.
- Pitch bend is Qxx, Rxx and Pxx, portamento 3xx, vibrato 4xx, detune Pxx. The DPCM drums lie on their General MIDI keys.
- The level of the DPCM channel sets the volume of the triangle and the noise. The plugin moves it back to the middle (64) after each sample; FamiTracker leaves it where the sample ended and jumps to 64 at the next one, with a click. So every sample gets a short tail that returns to 64 by itself, and the song starts with Z40 (without it the triangle was 4.3 dB louder until the first drum). A hit that interrupts a sample still playing uses a second copy, "(joined)", three octaves higher: it starts from the current level, without a jump, and returns to 64 from any level.
- When two notes of a channel start in the same row one of them is lost. If that happens to more than 2.5% of the notes, denser rows are tried. The program reports the number.

Vibrato and arpeggios start at another phase than in the plugin, and FamiTracker's vibrato at 240 ticks can only be 3.75 or 7.5 Hz instead of 5.5.

## The song file

A VST2 plugin only sees events as they are played. The patch in `foo_midi/` makes foo_midi pass the path of the song to its plugin host in the environment variable `FOO_MIDI_FILE`, and the plugin reads that file at start. Another host can do the same before it loads the plugin. Nothing is stored on disk, and there is no delay.

Without the path (stock foo_midi, live playing, a file that cannot be read) there is no arrangement: a note takes a free channel, its own waveform first, or else replaces the oldest note. The window says so.

The plugin is not told where in the song it is, so `SongRouter` recognises the place from the notes themselves. In 40 songs it found all notes when played from the start and 99.6-99.8% after a jump or in a loop. A file that uses several MIDI ports is arranged separately for each, because foo_midi plays each port with its own instance.

To rebuild the patched component (needs Visual Studio 2026 with ATL):

1. Make a folder with `foo_midi` (clone tag `v3.2.3.0` with `--recurse-submodules`), `sdk` (foobar2000 SDK 2025-03-07) and `3rdParty/WTL10_10320` (unpacked from `Releases/WTL10_10320_Final.zip` in the WTL repository; its main branch is the older 9.1).
2. In `foo_midi`, run `git apply --ignore-whitespace` with `song-path.patch`.
3. Copy `build.ps1` next to those folders and run it. Replace only `foo_midi.dll`. Updating foo_midi in foobar2000 removes the patch.

## How a song is arranged

`Arrangement` decides who plays what before the first note, with one set of rules for every song (`ArrangeParams`). It takes about 3 ms, and 0.25 s for the slowest of 8977 files.

1. **Voices.** A part is a MIDI channel and its instrument. Its chords are split into voices counted from the top, and a left hand far below the rest becomes a voice of its own. A voice has one importance and one waveform for the whole song.
2. **Order.** The top line comes first, above all that of a part that is on top for most of the song. Then the bass, then the rest by loudness. The second and further voices of a chord wait behind other parts.
3. **Channels.** Each voice in turn takes a waveform with room for all of it. Parts that alternate can share a channel. If up to 10% of the notes between two pauses do not fit, only those are dropped. If a part's top voice fits nowhere, the voices in its way move to another waveform they are allowed, whole and unshortened, when that makes room. Otherwise only stretches of at least 2 s are played. A top voice that finds no pulse may use a free saw. The four pulses sound alike and form one pool, so the pulse number may change.
4. **Repeats.** Where the part plays the same thing again (at least 8 chords with equal keys and rhythm, or everything between two pauses), it is played the same way: what does not fit in every repeat is left out, except stretches of at least 8 s of a top voice.
5. **Arpeggio.** The notes of a chord share one channel and alternate at 60 Hz. This sounds like a different instrument, so all chords of a part are arpeggios, or none. A part qualifies if it plays at least two notes at once for 90% of its time and at least three for half of it, each for 0.15 s or longer, and more than 20% of these chords would lose notes for lack of channels. Chords with a note below C3 (131 Hz) do not count: a turn of 1/60 s is too short for two periods of the tone, so only a buzz is left.

**Triangle.** Besides parts whose own instrument is the triangle, only a bass line may use it: the top voice of a part or a left hand, not an inner chord voice that is the lowest note only because the bass rests. The line must be steady: it needs at least 80% of the lowest notes of its part (below C4), otherwise the triangle leaves the part alone. Without this rule a ragtime left hand put its bass notes on a pulse and a few chord notes on the triangle, which sounded random.

**Ringing strings.** In a picked guitar, banjo or harp part every string rings on over the next ones. A part in which at least half of the notes start alone and still sound when the next one starts is one line: each note needs its channel only until the next note takes it over, and it rings on only where a channel is left free. In 110 songs with such a part 76% of its notes are heard instead of 51%.

**Quiet octaves.** A part often plays its melody with a quieter copy one or two octaves higher. A note at least 3 dB quieter than a simultaneous note of its part one or two octaves below ranks behind the part's real voices; below C3 this holds at any loudness, because there the lower note is the bass and the upper one only colours it.

**Second voice of a solo.** The lower voices of a part get half of the bonus that its top voice gets for leading the song, so the harmony of a solo goes before background chords.

**Pulse width.** Leading pulse parts play at 12.5%, which sets them apart; every other part keeps the width of its instrument.

**Detune.** When several channels play the same tone, also in different octaves, the loudest one stays in tune and each quieter one is detuned by +1, -1, +2 or -2 steps, so that they do not lock in phase and partly cancel. A step is 10 cents and gets smaller with pitch because high notes beat faster: 1 Hz, but at least 7 cents. It moves to its new pitch smoothly (50 cents per second). Detune is the largest gain of all: about +0.025 in AI score on 200 songs. Periods are rounded to the nearest value of the register. An earlier version switched between two values 240 times a second to hit the exact pitch, which made very high notes crackle. High up the register itself is coarse (15 cents per step at C6, 33 at C7), on VRC6 pulses exactly as on the NES ones: they have the same clock divider and only reach lower, so moving high notes there gains nothing.

**Without VRC6** the same rules arrange the song for two pulses and the triangle. Saw instruments play on a pulse.

### Rules that were removed

A rule stays only if it raises the AI score, saves melody notes, or fixes something a listener heard. Each was switched off on 200 songs. These changed nothing and are gone: a penalty for copies of another part, silence for very quiet phrases, separate limits for chord voices, a shortest length for a bass line, a neural network that adjusted the order, and separate ratings of each phrase before they were averaged. Without them 2.05% of the time of the highest notes is silent instead of 2.45% (900 songs), and the AI score is +0.003 +-0.002 and +0.001 +-0.002 on two sets.

What did matter: arpeggios (-0.008 without), a free saw for pulse parts (-0.006), stretches of 8 s rather than 2 s (-0.003).

## Drums and effects

A hit at least as important as the one still sounding always replaces it, and a less important one only if it is worth more than what is left of the old decay (on DPCM 1.5 times more). Of hits within 21 ms the most valuable plays. A silent channel always plays. Kick and snare are worth the most; on DPCM, toms count for about half of a kick, and sticks, congas and timbales for a tenth to a fifth. The DPCM weights and the factor 1.5 were chosen on 101 songs whose DPCM hits really collide, and checked on 101 others: +0.005 +-0.002 and +0.004 +-0.002 in AI score. At first the factor applied to noise too, which the model liked slightly better (by 0.000 and 0.004), but it hid crashes and snares behind the tails of other hits: 5% of crashes and 11% of snares, now under 1%. A snare is noise, with a DPCM layer added when that channel is free (always tried in 808-type kits, otherwise only if a crash holds the noise channel), so a simultaneous kick does not remove it.

A closed or pedal hi-hat always stops an open one. Cymbal and open hi-hat tails are about half as long as on Sound Canvas VA, on purpose: full-length tails hid other hits and lowered the AI score by 0.011 +-0.002.

**GS and XG.** After an XG reset, keys 13-34 mean other drums than in GS (33 is a bass drum, not a metronome); they are translated, and the brush kit has its own snares. The map, drum levels and the effect bank were checked on Yamaha S-YXG2006LE. Also supported: XG part mode, SFX kits (applause, helicopter, gunshot, birds, rain, sea; the rest is silent), the level of a single drum (NRPN 1Ah and the GS and XG messages), master volume messages. Level 0 also mutes a drum on DPCM, which has no volume otherwise. On 200 songs all this gives +0.003 +-0.0015 in AI score.

**Controllers.** Everything that sounds follows channel volume and expression while it sounds, noise hits included; only the triangle and DPCM cannot. Attack and release time (CC73, CC72 and their NRPN) work as measured on Sound Canvas VA: 16 steps make a note rise or fade 4 times slower. Portamento (CC5, CC65, CC84) moves at a constant speed that depends only on CC5 (38: 68 semitones per second, 64: 23, 100: 4.5).

**Effects** follow recordings of Sound Canvas VA. The reverse cymbal (119) rises in a straight line for 1.35 s, stops dead, and ends early when the key is released. Seashore (122), helicopter (125) and applause (126) are swells on the noise channel too; the gunshot (127) is longer and darker at lower keys. They never take the noise channel from the drums. Birds (123) and the telephone (124) have a pitch, so they play on a pulse, but only while one is free. Fret noise (120) and breath (121) are quieter on Sound Canvas VA than the lowest NES volume step, so they stay silent. GS variations of seashore, helicopter and gunshot play as the basic effect; those of birds, telephone and applause are too different and stay silent.

## Loudness

The balance between instruments follows Roland Sound Canvas VA. Each GM program was measured on both synths at eight pitches with the Zwicker model (ISO 532-1), and the difference became a gain table by program and key (`LoudnessTable.h`); noise drums have a gain for each key of each kit. Between C2 and C7 the pulse and saw instruments differ from Sound Canvas VA by 0.7-2.1 phons on average, depending on the octave. At C1 and C8 it is 6 and 3 phons, because many instruments barely sound there. Common noise drums are within about 2 phons.

**Envelopes.** Attack, decay and release are fitted to notes of 3 s on Sound Canvas VA, in phons (`fit_envelopes.py`). Release times (to -15 phons) now differ by 28 ms on average, before by 73. The quietest of the 15 volume steps lies only 11-18 phons below the attack of a normal note, so the long quiet tail of a piano cannot be copied: the note stays on that step until it would be about 30 phons down, then stops. Sharp attacks are not fitted, because every note starts with a 60 ms accent (twice as loud, less with a slow attack or on loud notes; not on the triangle), which GroovaScore likes.

**Triangle and DPCM** have no volume control. Three things keep them in proportion:

- *One gain per song.* Everything else is made louder or quieter so that the triangle is on average 5 phons below its Sound Canvas VA level. Without it the triangle was 9 phons too loud in one song in ten, and 5.6 in "Greensleeves". The gain keeps the loudest notes between half and full scale. The AI score prefers the triangle quieter still (-3 phons: -0.006, -9: +0.007); 5 is a compromise.
- *A fixed DPCM level.* The NES mixer is not linear: the level of the DPCM channel (register $4011) attenuates the triangle and the noise. It used to stay where the last sample had ended, so the bass changed by several dB from one drum hit to the next. Now it returns to the middle (64) at 30 steps per second. Samples also fit there best: returning to 0 clipped the kick and cost 0.020 in AI score.
- *A limit.* The triangle does not take a part that it would play more than 5 phons too loud.

The best case is still limited: with a very quiet bass under loud parts (about one song in ten) the triangle stays louder than it should, and toms of the 808 kits are about 10 phons too loud.

Velocity, volume and expression follow the GM curve, 40 log10(x/127) dB each, also as in Sound Canvas VA. The one exception is very quiet notes: they play at the lowest volume step instead of falling silent.

How much a part matters to the router is a separate number: the same GM curve plus one constant per instrument, saying how much louder it is than the average instrument at the same pitch. It does not depend on the note played. With loudness by key, a bass line lost its channel whenever it went down, only because low notes sound quieter.

## How it is measured

**GroovaScore** (the MusicJudge paper) is a neural model that rates music by ear, without a reference. Its instrumental version was chosen because it agrees with the listener's verdicts on earlier versions of this plugin: it prefers the better one in 64-70% of 130 songs. Its licence allows only non-commercial research, so neither the model nor the script that runs it is in this repository.

Two clips of 40 s per song. Compared with the version before the last round of changes (4170673), on three sets of 200 songs: +0.018, +0.008 and +0.044, each +-0.006. The first set was also used to choose the triangle level; the other two were not used for anything.

- The model is not enough on its own. It does not notice a melody note cut short or a missing bass line, and does not mind random triangle notes. Such errors are found by counting which notes find no channel, and by ear.
- Pulse widths: which instrument plays makes no difference to it, so the widths were chosen for variety: 1/2 for square lead, flute, violin and harp, 1/4 for brass, saxophones and most guitars, 1/8 for pianos, string ensembles and distortion guitar.
- Helpful but left out: repeating the melody on a second, slightly detuned pulse. It scores higher in 83% of songs, but a synthesizer should play the notes in the file and not add voices of its own.
- Useless or harmful: putting skipped notes on free channels, echo, vibrato, changing the duty during a note.
- Not to be trusted: a low-pass filter raises the score in 99% of songs, but it does the same to Sound Canvas VA itself.
- Tuning weights is nearly useless. CMA-ES and 16,000 clips with random weights on 403 songs gave at most 0.01.

## Known limits

- **Uneven chords.** Of two neighbouring chords of a part, one often loses a note.
- **No console filters** (90 Hz, 440 Hz, 14 kHz), by design. Only a 1 Hz high-pass stays, which removes the DC offset.
- **No limiter.** At the default volume (50%) the first 40 s of 8977 songs peak at 0.51 of full scale at most. Near 100% loud songs can clip.
- **Mono.** MIDI pan is ignored.
- Pulse and noise have 16 volume steps, so very quiet notes are louder than they should be.
- **GS variations** (bank select) play as the basic GM instrument, so their loudness and envelope can be off.

## Tests

- `ctest --test-dir build/release` after building `robustness_test`, `plugin_test`, `chip_test`, `export_test` and `cartridge_test`. The first feeds random MIDI and checks single rules, GS and XG. The second loads the DLL as a host does and checks settings and the window, which stays hidden; with a song and a file name it also saves a picture of the window. The third compares every channel with the NitroNES classes and needs that repository next to this one. `export_test` checks FamiTracker modules and the export program. `cartridge_test` plays NSF and .nes files in the NitroNES emulator and compares the registers with the engine after every tick.
- `python tests/host_test.py <vsthost64.exe> <NesVrc6.dll> <NesVrc6Export.exe> <song.mid>` plays a song through foo_midi's own plugin host and checks that the result equals `NesVrc6Export --live`. With `HOST_TEST_SHOW=<picture>` it also opens the window in a second host process, as foo_midi does.

## Retuning

`tools/py` holds the scripts, each with usage in its header:

| Script | Purpose |
|---|---|
| `calibrate_programs.py`, `gen_tables.py` | generate `ProgramTable.h` (waveforms, widths, first envelopes) and `SampleData.h` |
| `fit_envelopes.py` | fit the envelopes in `ProgramTable.h` to another VST synth, in phons |
| `measure_loudness.py`, `usage.py`, `gen_loudness.py` | measure instrument loudness on a VST synth, find the pitches each instrument usually plays, generate `LoudnessTable.h` |
| `compare_channels.py` | compare the balance between channels of real songs with Sound Canvas VA |
| `audio_check.py` | compare with a soundfont render |
| `gen_player.py` | assemble the NSF and cartridge player (`src/export/player`, needs cc65) into `PlayerCode.h` |

They need Python with numpy, scipy, matplotlib, mido, torch and mosqito, and BASS/BASSMIDI and `vsthost64.exe` from foo_midi. Never run more than one `vsthost64.exe` with Sound Canvas VA at a time: it fails with "Parameter File1 Read Error".

## Background

- D. Huron, [Tone and Voice](https://www.scilit.net/publications/94cabd5623d929e69eb16f5bd5ad72a0) and [Voice Leading](https://muse.jhu.edu/book/47915): voice leading derived from perception, dominance of the highest voice
- [Equivalent rectangular bandwidth](https://en.wikipedia.org/wiki/Equivalent_rectangular_bandwidth) and [auditory masking](https://en.wikipedia.org/wiki/Auditory_masking): basis of the loudness model
- Simonetta et al., [melody line identification](https://arxiv.org/abs/1906.10547): why "the highest note is the melody" is not enough
- Nakamura and Yoshii, [statistical piano reduction](https://arxiv.org/abs/1808.05006): reduction as a trade-off between fidelity and playability
