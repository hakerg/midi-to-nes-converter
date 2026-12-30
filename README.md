# MIDI to NES converter

NesVrc6Export turns any General MIDI, GS or XG song into music for the NES: a FamiTracker module to edit, an NSF file, a `.nes` cartridge that runs on an emulator or a console, or a sound file. It writes for the NES sound chip (2A03) with the Konami VRC6 expansion: 4 pulses, sawtooth, triangle, noise and DPCM samples.

A MIDI file often has 20 or more notes at a time and this chip plays six. The converter reads the whole song first and decides which notes are worth playing and on which channel, so that the melody and the bass stay whole. There is nothing to configure per song. It is written in C++23 without any libraries; the sound chip comes from my emulator [NitroNES](https://github.com/hakerg/NitroNES), the first instrument tables from my older [Midi-to-FamiTracker-converter](https://github.com/hakerg/Midi-to-FamiTracker-converter).

## Quick start

1. Download `NesVrc6Export.exe` from [Releases](https://github.com/hakerg/midi-to-nes-converter/releases/latest) (64-bit Windows, one file, nothing to install). It is not signed, so Windows may warn about an unknown publisher.
2. Start it, drop MIDI files on the window, choose the formats and press Export. Or use the command line:

```
NesVrc6Export -f ftm,nes --rate 120 -o exported song.mid folder_with_songs
```

`NesVrc6Export --help` lists all options.

**Building it yourself:** `cmake --preset release` and `cmake --build --preset release` (CMake 3.25, Ninja, MinGW-w64 GCC 15 or newer). The program appears in `build/release`.

## Formats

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
- There is one instrument for each program and pulse width, with the usual envelope of its notes as a volume macro. The volume column changes in the middle of a note only when the note departs from it.
- Pitch bend is Qxx, Rxx and Pxx, portamento 3xx, vibrato 4xx, detune Pxx. The DPCM drums lie on their General MIDI keys. The plugin mixes DPCM hits, so one drum can need several samples (another volume, or with the tail of the previous hit). A module holds 64: when a song needs more, it is played again with volumes rounded to 2, 3, 4, 8 or 16 dB and shorter tails, and at last with only the loudest of simultaneous hits, until they fit. NSF and .nes files do the same with 126 samples and a limit on their total size.
- The level of the DPCM channel sets the volume of the triangle and the noise. The plugin moves it back to the middle (64) after each sample; FamiTracker leaves it where the sample ended and jumps to 64 at the next one, with a click. So every sample gets a short tail that returns to 64 by itself, and the song starts with Z40 (without it the triangle was 4.3 dB louder until the first drum). A hit that interrupts a sample still playing uses a second copy, "(joined)", three octaves higher: it starts from the current level, without a jump, and returns to 64 from any level.
- When two notes of a channel start in the same row one of them is lost. If that happens to more than 2.5% of the notes, denser rows are tried. The program reports the number.

Vibrato starts at another phase than in the plugin, and FamiTracker's vibrato at 240 ticks can only be 3.75 or 7.5 Hz instead of 5.5.

## How a song is arranged

`Arrangement` decides who plays what before the first note, with one set of rules for every song (`ArrangeParams`). It takes about 3 ms, and 0.03 s for the slowest of 4948 songs.

1. **Voices.** A part is a MIDI channel and its instrument. Notes that it strikes together (within 21 ms) are one chord: the top note and further voices counted down from it. A left hand far below the rest is a voice of its own. A voice has one waveform for the whole song.
2. **Sections.** A section lasts as long as the same voices play. A new one starts at the bar line where an instrument enters or stops (is silent for 16 beats), or goes from single notes to chords, which is the entry of its next voice. Changes less than 16 beats apart are one transition. Sections with the same set of voices are one kind, and a voice has one importance in each kind, so what is right for the verse does not have to be right for the chorus.
3. **Importance.** The top line comes first, above all that of a part that is on top for most of the song. Then the bass, then the rest by loudness. The second and further voices of a chord wait behind other parts.
4. **Waveform.** Starting with the most important, each voice takes the waveform on which the voices before it leave the most room, out of those it may use: the triangle for basses, the saw for saw instruments and for top voices without a free pulse, a pulse for everything except saws and basses that fit elsewhere. The four pulses sound alike and form one pool, so the pulse number may change.
5. **Notes.** One pass through the song. When all channels of a waveform are busy, a new note replaces the least important one, and a note that is sounding loses 120 dB of importance per second. So new notes usually win and old ones end early, but a note of the melody (the highest loud voice at that moment) is cut only by the next note of that melody.
6. **Whole or nothing.** A line full of holes sounds worse than no line. In each kind of section a top voice is left out when less than 85% of it fits, and an inner voice when less than 50% does; the melody always plays, and the lines that stay go ahead of everything else. So a section that comes back plays the same way. What is left out frees channels, so voices left out come back where at least 85% of them fits on free channels, the most important first. Then step 5 is done once more, and whatever still has holes is left out for good.

**Triangle.** Besides parts whose own instrument is the triangle, only a bass line may use it: the top voice of a part or a left hand, not an inner chord voice that is the lowest note only because the bass rests. The line must be steady: it needs at least 80% of the lowest notes of its part (below C4), otherwise the triangle leaves the part alone. Without this rule a ragtime left hand put its bass notes on a pulse and a few chord notes on the triangle, which sounded random.

**Bass an octave up.** In the basses of Sound Canvas VA the ear hears the second harmonic 1 to 14 dB louder than the fundamental, and the triangle has no even harmonics at all. So the General MIDI basses (33-40, contrabass, tuba, Bass & Lead) sound an octave higher, on every channel, so that a line does not change octave with its channel.

**One octave for a voice.** The NES pulses reach down to 55 Hz (A1), the VRC6 ones to 27 Hz. Voices that go lower stay on the VRC6 pulses and the others make room for them. A voice that still has a note below its channel plays the whole song an octave higher, with the rest of its part if it is the top voice. Single notes that jump up an octave spoil a melody.

**Ringing strings.** In a picked guitar, banjo or harp part every string rings on over the next ones. A part in which at least half of the notes start alone and still sound when the next one starts is one line: each note needs its channel only until the next note takes it over, and it rings on only where a channel is left free. In 110 songs with such a part 76% of its notes are heard instead of 51%.

**The top note is the melody.** In a chord the highest note always comes first, however loud the others are: velocities in MIDI files change too much to tell which note matters. The inner notes play only when the top one does, because a chord without it sounds like another melody. In octaves below C3 it is the other way round: the lower note is the bass and the upper one only colours it.

**Second voice of a solo.** The lower voices of a part get half of the bonus that its top voice gets for leading the song, so the harmony of a solo goes before background chords.

**Pulse width.** Leading pulse parts play at 12.5%, which sets them apart; every other part keeps the width of its instrument.

**Detune.** When several channels play the same tone, also in different octaves, the loudest one stays in tune, the second is a little higher and the third a little lower, so that they do not lock in phase and partly cancel. The difference is at most 5 cents, in whole steps of the timer. From about 320 Hz (E4) on the pulses one step is already more than that, and then all of them play in tune: being in tune matters more than avoiding the overlap. It is worked out again whenever a note starts, ends or changes pitch, except by vibrato and portamento, and moves smoothly (50 cents per second). The AI score likes detune, and more of it, but to the ear it is only a necessary evil, so its size is not tuned by the score. Periods are rounded to the nearest value of the register. An earlier version switched between two values 240 times a second to hit the exact pitch, which made very high notes crackle. High up the register itself is coarse (15 cents per step at C6, 33 at C7), on VRC6 pulses exactly as on the NES ones: they have the same clock divider and only reach lower, so moving high notes there gains nothing.

**Without VRC6** the same rules arrange the song for two pulses and the triangle. Saw instruments play on a pulse.

### How the rules were chosen

A rule stays only if it raises the AI score, saves melody notes, or fixes something a listener heard. The present router replaced a longer one, which reserved whole voices one after another and then tried to repair the gaps. Compared with it on songs not used for tuning:

| | before | now |
|---|---|---|
| Score with VRC6 (500 songs) | | +0.064 +-0.013 |
| Score without VRC6 (150 songs) | | +0.083 +-0.028 |
| Notes that sound nowhere | 33.6% | 30.3% |
| Silent highest notes | 2.3% | 2.2% |
| Melody notes cut short | 0.4% | 0.3% |
| Repeats played differently | 2.0% | 1.2% |
| Single holes in top lines | 0.2% | 1.0% |

The score is the mean of three listening models (GroovaScore, Audiobox Aesthetics and TuneJury), each in units of its spread between songs, measured on 30 s of each song. Detune is switched off on both sides when rules are compared.

- Arpeggios are gone: +0.03 without them. They also sound like another instrument.
- Bass an octave up: +0.01 to +0.04 on the triangle, and +0.02 more when the other channels do the same.
- The highest note of a chord first, whatever its loudness: no difference in the score, but one melody instead of two mixed ones.
- New notes over old ones: -0.024 when a sounding note does not lose importance.
- One waveform for a voice and equal repeats: +0.017.
- Sections instead of a search for repeated passages: no difference in the score (+0.002 on 370 songs), but half as many holes in lines and unequal repeats, and less code. Letting a voice change its waveform between sections gains nothing either, and loses on songs with many short sections.
- Sections that follow the instruments instead of a fixed grid of 16 beats: no difference in the score (+0.001 on 300 songs), but a theme no longer starts in the section before it.
- No sections at all: no difference in the score (-0.002 on 340 songs), but lines start and stop 10-60% more often. Not adopted.
- A chord as one event, instead of looking for its notes again in every rule: no difference in the score, less code.
- Voices that copy another one (a fifth of all notes) moved to the end of the queue: -0.015 for all copies; unisons and octaves alone -0.06 and -0.10 on the 23 songs from Deltarune, echoes no difference. Not adopted.
- Room left by muted voices given to others: no difference in the score (+0.000 on 300 songs), but channels no longer stand empty while a theme is silent.
- The importance of bass only for one of several equal bass lines: about zero on 330 songs, -0.086 on the 23 songs from Deltarune, where the lines get ragged. Not adopted.
- A strict order (melody, bass, lines, inner notes) instead of the weights of step 3: first +0.015, on 300 new songs +0.001, with nearly twice as many silent highest notes. Not adopted.
- No difference: a shorter tolerance for the notes of a chord (now 21 ms), also one that depends on the attack, a limit of voices for a part, a minimum time before a note can be replaced, a penalty for notes doubled by another part.

## Drums and effects

**DPCM** sounds are kept as plain recordings (`src/music/samples`, 8-bit WAV) and turned into 1-bit data at the moment of the hit, which takes a fraction of a millisecond. So a hit can have any volume and pitch, and hits that sound together are mixed into one sample: a new hit starts a sample that also holds what is left of the earlier ones. Nothing on DPCM cuts anything else. The same sound at the same pitch twice in one chord plays once, with the power of both, because two copies in phase would be 6 dB louder instead of 3. Volume is the one at the start of the hit. Every sample has a lowest level (see below) and quieter hits play at that level; those below -40 dB are silent.

**Noise** plays what has to be bright: hi-hats, ride, shakers, tambourine. A hit at least as important as the one still sounding always replaces it, and a less important one only if it is worth more than what is left of the old decay. Seashore, applause and the other long sounds follow the same rule, and one that has been replaced does not come back. Of hits within 21 ms the most valuable plays. Snares and crashes use both channels: noise, with a quieter sample under it.

**Kits.** Standard, Room, Hip-Hop, Techno/Dance, Power, Electronic, 808, 909, Jazz, Brush and Orchestra, chosen by program as in GS or XG. They differ in kicks, snares, toms, claps and cowbells, and each key of each kit is as loud as on Sound Canvas VA (see Loudness).

**How the sounds were chosen.** 1700 candidates were collected: 24 Sound Canvas VA kits, SC-55 and Windows soundfonts, FamiTracker modules, samples ripped from NES games, and synthesized ones. About 380 variants were played in 60-160 songs each and scored with GroovaScore, all at the same loudness. The results:

- Low drums must be short and clean. The noise of DPCM is always equally loud, so the long quiet tail of a kick or timpani is nothing but crackle, and fast hits merge into a rumble. Kicks and the timpani are plain falling sines of 0.15-0.35 s (timpani +0.04, kicks +0.02 against recordings), the usual tom is a recording cut to 0.25 s, and a low sound ends where only 4 steps of the 7-bit counter are left. Longer sines of 0.3-0.4 s sounded artificial and were removed.
- Noise does not replace a kick: eight kicks on the noise channel lost 0.03-0.14. Noise under a DPCM kick changes nothing, and toms or congas on noise score the same as samples.
- Other ways of encoding (noise shaping, look-ahead search) are noisier than the simple one in the audible range.
- Snares are noise of 0.2 s with a short tone. Playing the whole snare on DPCM loses.
- The noise of DPCM does not get quieter with the sound, so every sample has a lowest level, where the two are equally loud in dB(A) (-12 to -24 dB, worked out by `gen_samples.py`). A quieter hit plays at that level, and a second layer that would have to be quieter is left out. Asking for 3 dB more raises twice as many hits and loses 0.006. A guiro needs a level far below its limit, so it is on noise.
- Recordings must not have been through DPCM before. The orchestra hit, taiko, synth drum, sticks and 808 snare used to be decoded from old DPCM samples and carried that noise into the new ones; now they are recorded from Sound Canvas VA (same score, and the orchestra hit stays clean 5 dB lower). The snares from *Super Mario Bros. 3* and *Ninja Gaiden* and the kick and tom of the Room kit exist only as DPCM; clean replacements scored 0.007-0.011 lower, so they stay.
- Congas, bongos, claps, cowbells and timbales are better as samples, hi-hats, shakers and tambourines as noise. A crash is best as both (98% of songs).
- One snare layer that the model liked was left out: a gong ringing for a second at a fixed pitch, which clashes with the music.

Rare drums used to lower the score, and it was better to mute them. There were three reasons: samples had no volume, so a conga was 12 phons and a kick 10 phons louder than on Sound Canvas VA; some sounds were poor, such as a clap on metallic noise; and hits on DPCM cut each other. Now muting them no longer helps (-0.004 +-0.003).

The new drums against the old: +0.064 +-0.006 on 150 songs, better in 81%. An earlier version with drums up to 8 dB too loud next to the melody scored 0.012 more.

Hi-hats play 8 dB louder than on Sound Canvas VA. It is the only group of drums on which all three models agree: +0.047 +-0.006 on 185 songs, +0.077 on Deltarune and +0.062 without VRC6. The score keeps rising up to at least +11 dB, so it does not show where to stop; the listener decides. A snare 4 dB louder pleases one model and displeases another; kicks, toms and cymbals change little.

A closed or pedal hi-hat always stops an open one. Cymbal and open hi-hat tails are about half as long as on Sound Canvas VA, on purpose: full-length tails hid other hits and lowered the AI score by 0.011 +-0.002.

**GS and XG.** After an XG reset, keys 13-34 mean other drums than in GS (33 is a bass drum, not a metronome); they are translated, and the brush kit has its own snares. The map, drum levels and the effect bank were checked on Yamaha S-YXG2006LE. Also supported: XG part mode, SFX kits (applause, helicopter, gunshot, birds, rain, sea; the rest is silent), the level of a single drum (NRPN 1Ah and the GS and XG messages) and its pitch (NRPN 18h and the XG message; one step is 0.45 semitone in GS and a semitone in XG, as measured), master volume messages. On 200 songs all this gives +0.003 +-0.0015 in AI score.

**Controllers.** Everything that sounds follows channel volume and expression while it sounds, noise hits included; the triangle cannot, and a DPCM hit keeps the volume it started with. Attack and release time (CC73, CC72 and their NRPN) work as measured on Sound Canvas VA: 16 steps make a note rise or fade 4 times slower. Portamento (CC5, CC65, CC84) moves at a constant speed that depends only on CC5 (38: 68 semitones per second, 64: 23, 100: 4.5).

**Effects** follow recordings of Sound Canvas VA. The reverse cymbal (119) rises in a straight line for 1.35 s, stops dead, and ends early when the key is released. Seashore (122), helicopter (125) and applause (126) are swells on the noise channel too; the gunshot (127) is longer and darker at lower keys. They are drum hits like any other. Birds (123) and the telephone (124) have a pitch, so they are notes on a pulse, arranged like those of any instrument. Fret noise (120) and breath (121) are quieter on Sound Canvas VA than the lowest NES volume step, so they stay silent. GS variations of seashore, helicopter and gunshot play as the basic effect; those of birds, telephone and applause are too different and stay silent.

## Loudness

The balance between instruments follows Roland Sound Canvas VA. Each GM program was measured on both synths at eight pitches with the Zwicker model (ISO 532-1), and the difference became a gain table by program and key (`LoudnessTable.h`); drums have a gain for each key of each kit, for the noise and the sample together. A drum gets the phons it has on Sound Canvas VA, but at most 3 dB more K-weighted level (BS.1770). Without that limit a pure low sound, which has few phons for its energy, would cover the bass and the melody.

Only some of the notes fit on six channels, so the melody of a song is quieter than on Sound Canvas VA, usually by about 3 dB. The drums of the song, and everything else on noise and DPCM (timpani, taiko, orchestra hit), are turned down by as much, calculated from its notes when it is loaded.

Between C2 and C7 the pulse and saw instruments differ from Sound Canvas VA by 0.7-2.1 phons on average, depending on the octave. At C1 and C8 it is 6 and 3 phons, because many instruments barely sound there. Drums differ by less than 1 phon in most groups and kits; toms of the Techno and Power kits, and the Orchestra kit, are 2-4 phons too quiet. The timpani is about 5 phons too quiet: it is a pure low sound, and the 3 dB limit holds it back so that it does not rumble.

**Envelopes.** Attack, decay and release are fitted to notes of 3 s on Sound Canvas VA, in phons (`fit_envelopes.py`). Release times (to -15 phons) now differ by 28 ms on average, before by 73. The quietest of the 15 volume steps lies only 11-18 phons below the attack of a normal note, so the long quiet tail of a piano cannot be copied: the note stays on that step until it would be about 30 phons down, then stops. Sharp attacks are not fitted, because every note starts with a 60 ms accent (twice as loud, less with a slow attack or on loud notes; not on the triangle), which GroovaScore likes.

**The triangle** has no volume control, and DPCM changes the volume of others. Three things keep them in proportion:

- *One gain per song.* Everything else is made louder or quieter so that the triangle is on average 5 phons below its Sound Canvas VA level. Without it the triangle was 9 phons too loud in one song in ten, and 5.6 in "Greensleeves". The gain keeps the loudest notes between half and full scale. The AI score prefers the triangle quieter still (-3 phons: -0.006, -9: +0.007); 5 is a compromise.
- *A fixed DPCM level.* The NES mixer is not linear: the level of the DPCM channel (register $4011) attenuates the triangle and the noise. It used to stay where the last sample had ended, so the bass changed by several dB from one drum hit to the next. Now it returns to the middle (64) at 30 steps per second. Samples also fit there best: returning to 0 clipped the kick and cost 0.020 in AI score.
- *A limit.* The triangle does not take a part that it would play more than 5 phons too loud.

The best case is still limited: with a very quiet bass under loud parts (about one song in ten) the triangle stays louder than it should.

Velocity, volume and expression follow the GM curve, 40 log10(x/127) dB each, also as in Sound Canvas VA. The one exception is very quiet notes: they play at the lowest volume step instead of falling silent.

How much a part matters to the router is a separate number: the same GM curve plus one constant per instrument, saying how much louder it is than the average instrument at the same pitch. It does not depend on the note played. With loudness by key, a bass line lost its channel whenever it went down, only because low notes sound quieter.

## How it is measured

**GroovaScore** (the MusicJudge paper) is a neural model that rates music by ear, without a reference. Its instrumental version was chosen because it agrees with the listener's verdicts on earlier versions of this plugin: it prefers the better one in 64-70% of 130 songs. Its licence allows only non-commercial research, so neither the model nor the script that runs it is in this repository.

Two clips of 40 s per song. Compared with the version before the last round of changes (4170673), on three sets of 200 songs: +0.018, +0.008 and +0.044, each +-0.006. The first set was also used to choose the triangle level; the other two were not used for anything.

- The model is not enough on its own. It does not notice a melody note cut short or a missing bass line, and does not mind random triangle notes. Such errors are found by counting which notes find no channel, and by ear.
- Pulse widths: which instrument plays makes no difference to it, so the widths were chosen for variety: 1/2 for square lead, flute, violin and harp, 1/4 for brass, saxophones and most guitars, 1/8 for pianos, string ensembles and distortion guitar.
- Helpful but left out: repeating the melody on a second, slightly detuned pulse. It scores higher in 83% of songs, but a synthesizer should play the notes in the file and not add voices of its own.
- Useless or harmful: echo, vibrato, changing the duty during a note.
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
| `calibrate_programs.py`, `gen_tables.py` | generate `ProgramTable.h` (waveforms, widths, first envelopes) |
| `gen_samples.py` | synthesize or record the drum sounds in `src/music/samples` and generate `Samples.h` with the lowest clean level of each; lists where each one comes from |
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

## The foobar2000 plugin (optional)

The same engine also builds as a VST2 instrument, for listening to MIDI files in foobar2000 without converting them. **It is not a general-purpose synthesizer.** It has to know the whole song, and a VST2 host does not tell it which file is playing, so it needs foo_midi with the patch from `foo_midi/`, built by you. In any other host, or with the ordinary foo_midi, it cannot arrange anything: each note just takes a free channel and most songs sound wrong. If you only want to hear or use the result, take the converter.

### Install

1. `cmake --preset release -DNESVRC6_PLUGIN=ON` and `cmake --build --preset release`.
2. Copy `build/release/NesVrc6.dll` into the VST folder set in foobar2000 under *Preferences > Playback > Decoding > MIDI*.
3. Select **NES VRC6** as the player on the same page.
4. Build and install the patched foo_midi ("The song file" below). Without this step the plugin is of no use.

The DLL is 64-bit and has no dependencies.

### Settings

The plugin has a window (in foobar2000: the *Configure* button next to the player). It shows the song being played, whether it was arranged and how long that took, how many notes found a channel, and how busy each NES channel has been. foo_midi opens the window in a separate process, so the playing one passes this through shared memory (`Status.h`); nothing is written to disk. There, changes apply from the next song.

| Setting | Default | Meaning |
|---|---|---|
| Volume | 50% | |
| VRC6 expansion | on | two more pulses and a sawtooth; off: only the channels of the NES itself (from the next song) |
| Detune equal tones | on | when several channels play the same tone, each is tuned slightly apart, so they do not cancel each other |

### The song file

A VST2 plugin only sees events as they are played. The patch in `foo_midi/` makes foo_midi pass the path of the song to its plugin host in the environment variable `FOO_MIDI_FILE`, and the plugin reads that file at start. Nothing is stored on disk, and there is no delay.

Without the path (stock foo_midi, live playing, a file that cannot be read) there is no arrangement: a note takes a free channel, its own waveform first, or else replaces the oldest note. The window says so.

The plugin is not told where in the song it is, so `SongRouter` recognises the place from the notes themselves. In 40 songs it found all notes when played from the start and 99.6-99.8% after a jump or in a loop. A file that uses several MIDI ports is arranged separately for each, because foo_midi plays each port with its own instance.

To rebuild the patched component (needs Visual Studio 2026 with ATL):

1. Make a folder with `foo_midi` (clone tag `v3.2.3.0` with `--recurse-submodules`), `sdk` (foobar2000 SDK 2025-03-07) and `3rdParty/WTL10_10320` (unpacked from `Releases/WTL10_10320_Final.zip` in the WTL repository; its main branch is the older 9.1).
2. In `foo_midi`, run `git apply --ignore-whitespace` with `song-path.patch`.
3. Copy `build.ps1` next to those folders and run it. Replace only `foo_midi.dll`. Updating foo_midi in foobar2000 removes the patch.

## License

The code is under the [MIT license](LICENSE). **The license does not cover the drum sounds** in `src/music/samples`, which are built into the program and into the files it exports. Seven of them are synthesized by `gen_samples.py` and are free to use. The others belong to their owners: 26 are single hits recorded from Roland Sound Canvas VA, `snare_room` comes from *Super Mario Bros. 3* (Nintendo), `snare_hiphop` from *Ninja Gaiden* (Tecmo), `kick_room` from a FamiTracker module by RushJet1 and `tom_room` from one by hEYDON. Replace them if you need a build without third-party sounds.
