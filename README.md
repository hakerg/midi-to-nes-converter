# MIDI to NES converter

NesVrc6Export turns any General MIDI, GS or XG song into music for the NES: a FamiTracker module to edit, an NSF file, a `.nes` cartridge that runs on an emulator or a console, or a sound file. It writes for the NES sound chip (2A03) with the Konami VRC6 expansion: 4 pulses, sawtooth, triangle, noise and DPCM samples.

A MIDI file often has 20 or more notes at a time and this chip plays six. The converter decides for every note, the moment it starts, whether it is worth playing and on which channel, so that the melody and the bass stay whole. Before that it listens to the whole song to find out which parts lead and which would not fit. It never changes how loud the file says a part is. There is nothing to configure per song. It is written in C++23 without any libraries; the sound chip comes from my emulator [NitroNES](https://github.com/hakerg/NitroNES), the first instrument tables from my older [Midi-to-FamiTracker-converter](https://github.com/hakerg/Midi-to-FamiTracker-converter).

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

- By default a row is the longest on which the notes still fall, made two times shorter as long as even one note has no row of its own (two notes of a channel in one row, or a note moved to the next row). About a fifth of the songs need no shorter rows than 1/16, others go down to 1/256. When the whole song no longer fits with shorter rows, only the bars that need them get them; there the speed changes in the middle of the song. Notes are lost only when that does not fit either, or when a row would have to be shorter than FamiTracker can play (about 10 ms). With a length of row chosen by hand it stays as chosen. Patterns are whole bars, about 64 rows, and start where the bar starts, also after a change of metre.
- The tempo is the BPM of the song when a row is a 1/16 (speed 6). Tempo changes are written as Fxx in the DPCM channel, only when they exceed 1.5%.
- A note between two rows gets Gxx. With exact timing off every note starts on a row.
- A song of more than 128 patterns gets longer patterns, or two patterns in which every other row is empty become one at half the speed. If that is not enough, patterns are filled up to 256 rows with as many bars as fit, and a bar of more than 256 rows is divided.
- There is one instrument for each program and pulse width, with the usual envelope of its notes as a volume macro. The volume column changes in the middle of a note only when the note departs from it.
- Pitch bend is Qxx, Rxx and Pxx, portamento 3xx, vibrato 4xx, detune Pxx. Pxx reaches only 127 timer steps to each side, so a bend of more than 0.6 semitone moves the note by whole semitones with Qxx or Rxx and Pxx holds the rest; in 205 songs with 349,000 Pxx none reached the end of its range. The lowest note of FamiTracker is C-0 (MIDI 24): the VRC6 notes A0 to B0 that the plugin can play sound an octave higher in a module. The DPCM drums lie on their General MIDI keys. The plugin mixes DPCM hits, so one drum can need several samples (another volume, or with the tail of the previous hit). A module holds 64: when a song needs more, it is played again with volumes rounded to 2, 3, 4, 8 or 16 dB and shorter tails, and at last with only the loudest of simultaneous hits, until they fit. NSF and .nes files do the same with 126 samples and a limit on their total size.
- The level of the DPCM channel sets the volume of the triangle and the noise. The plugin moves it back to the middle (64) after each sample; FamiTracker leaves it where the sample ended. So every sample gets a short tail that returns to 64 by itself, and the song starts with Z40 (without it the triangle was 4.3 dB louder until the first drum). As in the plugin, every sample has the level it starts from; one that carries on the sound of an interrupted hit starts away from 64 and lies three octaves higher.
- When two notes of a channel start in the same row and there is no room for shorter rows, one of them is lost. The program reports the number.

Vibrato starts at another phase than in the plugin, and FamiTracker's vibrato at 240 ticks can only be 3.75 or 7.5 Hz instead of 5.5.

## How a song is arranged

`Router` turns one state into another. The MIDI state is the set of notes that sound now, each with its instrument, pitch, loudness and time since it was struck. Whenever a note starts, this state is rewritten into the NES state, which note plays on which waveform, and the difference between the new NES state and the old one is what the channels do next. Only things that change the sound count: not the number of the MIDI channel, not what played before, and not what comes later. So the same notes always get the same channels, and the plugin and the converter play the same.

1. **Description.** Which note is the melody (below), which is the lowest among the loud ones (at most 13 dB below the loudest), the place of each note in its chord (notes of one instrument struck within 21 ms), and whether a bass instrument sounds.
2. **Waveform.** Bass instruments want the triangle, saw instruments the saw, all others the pulses. With the file known, each part has one waveform for the whole song instead (below). The triangle and the saw go to the most important note that wants them; the rest use the pulses. A note keeps its waveform to the end. Among the four pulses, notes below A3 try the VRC6 ones first, which reach an octave lower and are tuned more finely, and so do notes with a width that only the VRC6 has. A note that an NES pulse cannot play takes the place of one that can, which moves there.
3. **Importance.** The loudness of the part (volume, expression, the typical loudness of its instrument and, with the file known, the average velocity of the part), plus 40 dB for the melody, plus 15 dB for a bass instrument or the lowest note. The second note of a chord from the top loses 45 dB and each further one 10 dB more. A sounding note loses 120 dB per second, but 25 dB at most, so nothing much less important can cut it however long it lasts. The melody, and notes on the triangle or the saw (below), lose nothing. Notes far from the range of a melody lose some more, and with the file known the part counts too (both below).
4. **Places.** From the most important note down, each takes a place on its waveform, or else on a pulse, or else is silent. Notes that already play stay on their channels. A note that lost its place does not come back in the middle.

**One bass, one waveform.** While another note of the same bass instrument sounds, a bass note does not move to a pulse; it is left out. Otherwise a bass with an echo (the Kahoot lobby music) mixes triangle and pulse.

**Triangle without a bass.** When no bass instrument sounds, notes up to D3 of the other instruments want the triangle. Saw instruments keep the saw, or their line would have a hole in every rest of the bass. Guitars do not want it either: their riffs fill the rests of the bass, and would change waveform every few notes.

**The next note of a line takes over.** The triangle and the saw play one note at a time, so a new note of the same channel and instrument gets them at once, even if the one before is still held. The louder of the two used to win, and where the notes of a line overlap a little, whole notes were missing (the saw melody of Onestop; 1689 notes in 300 songs). Another part does not get in that way: a note there does not lose importance with time, so a bass is not cut by its own quieter echo on another channel. Score +0.008 +-0.003 on 619 fragments.

**The velocity of a note does not count.** It changes from note to note, so a line would lose single notes at random; it only sets how loud a note plays. The score stays the same (+0.001 +-0.002 on 1601 fragments), together with the same rule for the noise channel and the choice of the triangle by notes. Averaging volume and expression over the song too scores the same, but a part that has been turned down would keep its channel.

**A held note is sure of its place.** It used to lose importance without end, so after a second any quiet background note could cut it. With the limit of 25 dB the score rises by 0.006 +-0.003 (1235 fragments) and a third fewer melody notes are cut. The melody is now chosen by the part alone, not by how far a note has already faded: same score, and in 100 songs 2.0% of melody notes cut instead of 3.4%. While no bass instrument plays, a held note up to D3 is the bass itself: neither its length nor its low pitch counts against it (the piano of Onestop at 2:22). That does not change the score (-0.001 +-0.003); the same rule under a bass instrument costs 0.007 +-0.004. Tried and left out: no advantage for new notes at all (-0.003 +-0.008, and with one fixed importance per part -0.016 +-0.010), no loss for low pitch (-0.014 +-0.006), deciding again when the rest of a chord arrives (-0.003 +-0.002), and the average loudness of a part in phons, pitch included (-0.001 +-0.002 on 998 fragments).

**Bass an octave up.** In the basses of Sound Canvas VA the ear hears the second harmonic 1 to 14 dB louder than the fundamental, and the triangle has no even harmonics at all. So the General MIDI basses (33-40, contrabass, tuba, Bass & Lead) sound an octave higher, on every channel, so that a line does not change octave with its channel.

**Lowest notes.** The NES pulses reach down to 55 Hz (A1), the VRC6 ones to 27 Hz. A lower note plays an octave higher on an NES pulse, but a high note moves from a VRC6 pulse to an NES one to make room for it. Without VRC6 a line that crosses A1 on a pulse changes octave there.

**The melody has a range, not a rank.** It is the loudest note that lies where melodies lie. From C5 to C6 a note loses nothing; below that it loses 0.7 dB per semitone, above it 1.5 dB. So a high ornament over the tune does not count as the melody only because nothing is higher. Within one chord only the top note can be the melody: starting from the bottom scored 0.012 +-0.006 lower.

**Detune.** When several channels play the same tone, also in different octaves, the loudest one plays the nearest period of the timer, and the second goes to the other side of the right pitch: higher if the first comes out too low, lower if too high. A third goes to the side left over. So the smallest possible difference is enough, and they do not lock in phase and partly cancel, which can take away the fundamental and make a melody sound an octave higher. The detune is 5 cents, in whole steps of the timer; from about E4 on the pulses, where one step is more than that, it is one step, as long as it stays within 10 cents of the right pitch. The 10 cents are measured from the right pitch, not between the channels, which lie on both sides of it and so can be up to 13 cents apart. That works up to G#5. Higher up all of them play in tune. Two pulses on one tone used to have exactly the same frequency 62% of the time, now 20%. It is worked out again whenever a note starts, ends or changes pitch, except by vibrato and portamento, and moves smoothly (50 cents per second). The AI score likes detune, and more of it, but to the ear it is only a necessary evil, so its size is not tuned by the score. Periods are rounded to the nearest value of the register. An earlier version switched between two values 240 times a second to hit the exact pitch, which made very high notes crackle. High up the register itself is coarse (15 cents per step at C6, 33 at C7), on VRC6 pulses exactly as on the NES ones: they have the same clock divider and only reach lower, so moving high notes there gains nothing.

**Without VRC6** the same rules use two pulses and the triangle. Saw instruments play on a pulse.

**Volume is not the router's business.** Leading, or being the highest, makes a note more likely to get a channel, never louder. The balance is set for instruments, drums and the triangle, and is the same in every song. Every held note sinks by 12 dB within 0.8 s after its attack and stays there, whatever it plays: an unchanging pulse wave covers the others more than a real instrument does. Sound Canvas VA does not do this; the score is about 0.06 higher with it. It used to start with the key, so slow pads and strings lost most of it before they reached their full loudness and were 3-7 phons too quiet next to the other instruments; now they are within about 1 phon. That alone cost 0.004, because the louder pads cover the melody; sinking by 12 dB instead of 8 gives it back (+0.011 against 8 dB on 273 songs). A faster fall is worse (-0.011 at 30 dB/s), a slower one no better. Very soft pads are still too loud, because they are already on the quietest of the 15 volume steps.

### What the whole file is for

Before a song plays, `listen` (`SongFacts.h`) runs it through the engine without sound and notes a few facts about each part (a MIDI channel with an instrument): how much of the time it is the melody, how much of it gets a channel (the top notes and the other notes of its chords separately), and whether it plays low. It does so three times, each time knowing the facts from the time before, in about 65 ms altogether. This is not a plan of notes: the router still decides from what sounds now, so playing on after a jump works the same. The facts choose notes and waveforms and do not touch the volume.

- **A part that leads** gets up to 20 dB of importance.
- **A part that fits** gets up to 40 dB, and one that does not loses as much (half of that for the lower notes of chords). The channels then go to lines that can play whole, instead of being passed around.
- **A background part that fits for less than a third of its time stays silent**, except for a note that is the melody at the moment. Otherwise it would play stray notes in random places.
- **One waveform per part.** A line that jumps between pulse, saw and triangle changes its timbre, so each part gets one of them for the whole song: the one on which it played the longest when the router decided note by note. A part on the saw or the triangle never uses a pulse, not even for chords; it waits or stays silent. Only the lower notes of chords from the pulses may take the triangle while there is no bass: without that the score falls by 0.008 +-0.004. The triangle is only for parts that play low (on average over their notes, not over time, or a few long basses would outweigh a hundred high notes, as in the piano of Onestop) and do not accompany another bass, or they would fill its rests. The same instrument on another MIDI channel may get another waveform.
- **A free saw** goes to the parts of pulse instruments that lose the most notes, if they play one note at a time and hardly ever sound together with another part on the saw.

  | 300 songs | note by note | free saw only | one waveform per part | next note takes over |
  |---|---|---|---|---|
  | Notes played | 71.4% | 72.8% | 72.8% | 73.4% |
  | Notes cut | 6.9% | 6.8% | 6.5% | 6.7% |
  | Melody notes played | 98.9% | 98.9% | 98.6% | 99.1% |
  | Lines that mix waveforms, of about 2200 | not counted | 110 | 0 | 0 |
  | Score against the column before | | +0.005 +-0.002 | +0.006 +-0.004 | +0.008 +-0.003 |

- **Pulse widths** keep the parts apart, see below.
- **A bass instrument that plays high** (on average above A3) is not a bass in this song: no triangle and no octave shift.

This does not raise the score. It is there for the faults the score does not hear:

| 285 songs | file not known | file known |
|---|---|---|
| Notes cut by another part | 5.7% | 3.6% |
| Melody notes cut | 1.3% | 0.7% |
| Silent melody notes | 0.7% | 0.9% |
| Times a line stops or comes back, per 100 notes | 11.0 | 6.3 |
| Notes that sound nowhere | 26.9% | 30.2% |

Without VRC6 the cuts fall from 7.7% to 3.3%, and those of the melody from 3.0% to 1.1%.

An earlier version also set the volume from the file: the melody of every song at the same level, the background closer to a common one, the highest note 4 dB louder. It scores about 0.1 higher than this one and was wrong. A quiet, fading passage came out at full volume, and a high piano in the background was boosted for being the highest. A synthesizer has to play the file, not improve it.

| Score against the router that did not know the file (songs not used for tuning, without the pulse widths below) | |
|---|---|
| With VRC6, 80 songs | +0.111 +-0.018 |
| Without VRC6, 60 songs | +0.120 +-0.028 |
| Deltarune, 15 songs | +0.127 +-0.046 |

Tried with the whole file and left out, because the score did not rise: silencing a line only in the seconds where it does not fit, a free saw for the part that plays the longest, for single notes or for chord notes (that one -0.012 +-0.004), leaving out lines or notes that would mostly be silent, a bonus for the parts of the melody or for long notes, sparing notes that are about to end, average instead of actual loudness of a part, chord notes aligned in time, fewer chord notes, and an even level of the drums. More notes are not the way either: with as many channels as needed for all of them, the score is 0.12 lower.

### Pulse widths

The width is not tied to the instrument. It is chosen for each part of a song, from the whole file, and stays the same from the first note to the last, because a line that changes its timbre is annoying. The parts choose one after another, the longest and the leading ones first. Each has 1/8, 1/4 and 1/2 to choose from and takes the cheapest:

- a width costs as much as the share of the part's time in which another part with this width plays,
- 1/8 is cheaper for the melody (by 0.8 for a part that always leads) and for high parts (by 0.5 per octave above F#4, and dearer by as much below it),
- 1/4 is cheaper by 0.3.

The VRC6 also has 5/16 and 7/16. A quarter lacks every fourth harmonic and a half every second one; these two have them all, and they score better. But an NES pulse cannot play them. So they replace 1/4 and 1/2 only in parts that together fit on the two VRC6 pulses, all channels with one instrument and width or none of them, since these are heard as one line.

| | one width per instrument | 5/16 and 7/16 on every VRC6 pulse, chord notes apart | now |
|---|---|---|---|
| Notes that change the width of their part (110 songs) | | 19.3% | 0.1% |
| Time at 1/8, about 1/4, about 1/2 (150 songs) | 28, 60, 12% | 33, 41, 25% | 34, 44, 22% |
| Songs with one width for over 90% of the time | 24% | 0% | 10% |
| Time with several parts in which they differ in width | 68% | 99% | 98% |
| Score with VRC6, 341 songs | | +0.045 +-0.008 | +0.016 +-0.008 |
| Deltarune, 15 songs | | +0.158 +-0.043 | +0.073 +-0.048 |

The score does not hear the changes, so here the ear decided. Tried and dropped: another width at the start of a note (-0.14 to -0.19), widths by velocity, choosing for each note from what sounds at that moment (no gain, and lines change timbre), and the rule of version 1.0, 1/8 for leading parts and a fixed width of the instrument for the others (-0.031 +-0.009 against one width per instrument).

Without the file each instrument keeps the width at which its loudness was measured.

### How the rules were chosen

A rule stays only if it raises the AI score, saves melody notes, or fixes something a listener heard. The score is the mean of three listening models (GroovaScore, Audiobox Aesthetics and TuneJury), each in units of its spread between songs. This one number decides, not the opinion of a single model. It is measured on 30 s of each song. Detune is switched off on both sides when rules are compared.

Until version 1.0 the whole song was arranged as a plan: voices kept one waveform, and a line played a whole section or not at all. The present router has no plan. Counted from what the channels really played when it was replaced, before the router knew anything from the file:

| | plan | state to state |
|---|---|---|
| Notes that sound nowhere (238 songs) | 33.2% | 31.8% |
| Silent highest notes | 2.5% | 2.8% |
| the same on 25 songs from Deltarune | 7.0% | 3.7% |
| Highest notes cut short | 0.3% | 1.7% |
| Repeated phrases with a difference | 3.1% | 3.1% |
| Times a line stops or comes back, per 100 notes | 1.7 | 10.4 |
| Score with VRC6 (230 songs, new drum levels included) | | +0.002 +-0.023 |

Background lines do have more holes than in the plan. In return, an instrument that joins in the background no longer changes what the melody plays on. An earlier real-time router remembered the last 4 seconds and which channel held what; dropping that memory costs nothing with VRC6 (+0.001 +-0.012 on 220 songs) and gains +0.032 +-0.016 without it (170 songs).

What the score says about the rules, from random rule sets, each song played with sets of its own:

- A note that lost its channel must not come back in the middle: -0.10 +-0.01, and still -0.03 +-0.01 when only notes younger than 0.1 s may. This is the one place where the past matters: a silent note stays silent after the one that pushed it out has ended. Of the MIDI states that occur more than once in a song, 1.7% therefore give another NES state (500 songs).
- The triangle only for bass instruments: -0.10 +-0.02. Its limit at A2 or E2 instead of D3 loses 0.02 and 0.05.
- Overflow from the triangle and saw to the pulses: +0.03 +-0.01 to +0.05 where basses double each other.
- A penalty for a pitch that already sounds: -0.013 +-0.005.
- The size of the bonus for the highest note or the bass, the speed of ageing, a fixed role from the start of the note: no measurable effect.
- Arpeggios are gone: +0.03 without them. They also sound like another instrument.
- Bass an octave up: +0.01 to +0.04 on the triangle, and +0.02 more when the other channels do the same.

## Drums and effects

**DPCM** sounds are kept as plain recordings (`src/music/samples`, 8-bit WAV) and turned into 1-bit data at the moment of the hit, which takes a fraction of a millisecond. So a hit can have any volume and pitch, and hits that sound together are mixed into one sample: a new hit starts a sample that also holds what is left of the earlier ones. Nothing on DPCM cuts anything else. The same sound at the same pitch twice in one chord plays once, with the power of both, because two copies in phase would be 6 dB louder instead of 3. Volume is the one at the start of the hit. Every sample has a lowest level (see below) and quieter hits play at that level; those below -40 dB are silent.

**Noise** plays what has to be bright: hi-hats, ride, shakers, tambourine. Every sound has a fixed importance, whatever its velocity. A hit at least as important as the one still sounding always replaces it, and a less important one only if it is worth more than what is left of the old decay. Seashore, applause and the other long sounds follow the same rule, and one that has been replaced does not come back. Of hits within 21 ms the most important plays: a closed hi-hat before a ride. When velocity counted, now one won and now the other, and hi-hats were cut after 8 ms (Onestop at 1:04). Snares and crashes use both channels: noise, with a quieter sample under it.

**Kits.** Standard, Room, Hip-Hop, Techno/Dance, Power, Electronic, 808, 909, Jazz, Brush and Orchestra, chosen by program as in GS or XG. They differ in kicks, snares, toms, claps and cowbells, and each key of each kit is as loud as on Sound Canvas VA (see Loudness).

**How the sounds were chosen.** 1700 candidates were collected: 24 Sound Canvas VA kits, SC-55 and Windows soundfonts, FamiTracker modules, samples ripped from NES games, and synthesized ones. About 380 variants were played in 60-160 songs each and scored with GroovaScore, all at the same loudness. The results:

- Low drums must be short and clean. The noise of DPCM is always equally loud, so the long quiet tail of a kick or timpani is nothing but crackle, and fast hits merge into a rumble. Kicks and the timpani are plain falling sines of 0.15-0.35 s (timpani +0.04, kicks +0.02 against recordings), the usual tom is a recording cut to 0.25 s, and a low sound ends where only 4 steps of the 7-bit counter are left. Longer sines of 0.3-0.4 s sounded artificial and were removed.
- Noise does not replace a kick: eight kicks on the noise channel lost 0.03-0.14. Noise under a DPCM kick changes nothing, and toms or congas on noise score the same as samples.
- Other ways of encoding (noise shaping, look-ahead search) are noisier than the simple one in the audible range.
- Snares are noise of 0.2 s with a short tone. Playing the whole snare on DPCM loses.
- The noise of DPCM does not get quieter with the sound, so every sample has a lowest level, where the two are equally loud in dB(A) (-12 to -24 dB, worked out by `gen_samples.py`). A quieter hit plays at that level, and a second layer that would have to be quieter is left out. Asking for 3 dB more raises twice as many hits and loses 0.006. A guiro needs a level far below its limit, so it is on noise.
- Recordings must not have been through DPCM before. The orchestra hit, taiko, synth drum, sticks and 808 snare used to be decoded from old DPCM samples and carried that noise into the new ones; now they are recorded from Sound Canvas VA (same score). The snares from *Super Mario Bros. 3* and *Ninja Gaiden* and the kick and tom of the Room kit exist only as DPCM; clean replacements scored 0.007-0.011 lower, so they stay.
- The orchestra hit is not the usual one but *Bam Hit*, its GS variation 19, 0.22 s long. The usual one lasts 0.8 s, and for 0.3 s of that the noise of DPCM is nearly as loud as the sound, which is heard as a growl. Cutting it short was not enough (+0.006 to +0.016); about 35 other hits and lengths, from Sound Canvas VA, `gm.dls` and 13 soundfonts, were compared. Bam Hit was the best each time: +0.090 +-0.009 on 141 songs with an orchestra hit, two fragments of each. Saturating it to the loudness of the old one (it is 1-3 phons quieter) costs 0.013. Its level hardly matters to the score, which rises slowly down to silence (+0.008 for 10 dB less, +0.019 without the instrument), so the level stays chosen by ear. Playing it as a falling arpeggio on a pulse is no better: chords and octaves over 1-3 frames per step score 0.04-0.35 lower, the best falling one (+12, 0, -12) the same (-0.013 +-0.011, 164 songs). A short plain note scores 0.06 higher, but silence 0.04, and the note takes a channel from the melody.
- Congas, bongos, claps, cowbells and timbales are better as samples, hi-hats, shakers and tambourines as noise. A crash is best as both (98% of songs).
- One snare layer that the model liked was left out: a gong ringing for a second at a fixed pitch, which clashes with the music.

Rare drums used to lower the score, and it was better to mute them. There were three reasons: samples had no volume, so a conga was 12 phons and a kick 10 phons louder than on Sound Canvas VA; some sounds were poor, such as a clap on metallic noise; and hits on DPCM cut each other. Now muting them no longer helps (-0.004 +-0.003).

The new drums against the old: +0.064 +-0.006 on 150 songs, better in 81%. An earlier version with drums up to 8 dB too loud next to the melody scored 0.012 more.

**Drum levels** start from Sound Canvas VA (see Loudness) and are then corrected for the AI score, relative to the melody (`drums::louder`): closed and pedal hi-hats +13 dB, open hi-hat +10, kicks and rides +5, cowbell -2, other drums +2. Every key, every kit and the kick and snare of every kit were varied at random, 8,800 clips of 770 songs, in two rounds on different songs. On 160 songs not used for that the corrections gain +0.039 +-0.009.

- All kits want to be louder: +0.024 for 3 dB, +0.037 for 6 dB, +0.039 for 9 dB. More than that only pushes hits against the full scale of DPCM and noise, where loud and soft ones sound alike.
- The melodic programs on DPCM were 3-5 phons too quiet by ear and by measurement, so the orchestra hit is 4 dB louder than its measured level and the timpani 2 dB; the taiko and synth drum are at -5 dB (before -7). The score does not ask for this: it sees no clear difference for the orchestra hit and prefers the other three quieter (-0.02 to -0.03 for 4 dB more). Letting them go past the full scale of DPCM costs 0.022, so a hit at full velocity gains less than 1 phon.
- Without a correction a hi-hat plays on steps 1 to 5 of 15 and is lost in the song.
- A snare 4 dB louder still scores 0.014 +-0.005 lower (290 songs). Toms, crashes, claps, congas and the differences between kits have no measurable effect, so they have no numbers of their own.

A closed or pedal hi-hat always stops an open one. Cymbal and open hi-hat tails are about half as long as on Sound Canvas VA, on purpose: full-length tails hid other hits and lowered the AI score by 0.011 +-0.002.

**GS and XG.** After an XG reset, keys 13-34 mean other drums than in GS (33 is a bass drum, not a metronome); they are translated, and the brush kit has its own snares. The map, drum levels and the effect bank were checked on Yamaha S-YXG2006LE. Also supported: XG part mode, SFX kits (applause, helicopter, gunshot, birds, rain, sea; the rest is silent), the level of a single drum (NRPN 1Ah and the GS and XG messages) and its pitch (NRPN 18h and the XG message; one step is 0.45 semitone in GS and a semitone in XG, as measured), master volume messages. On 200 songs all this gives +0.003 +-0.0015 in AI score.

**Bank 8 of Yamaha keyboards** (Tyros, PSR, Genos; `YamahaArticulation.h`). After an XG reset this bank holds MegaVoice and Super Articulation sounds with program numbers of their own: 0-5 are guitars, 16-19 basses, 64 a trumpet, 82 a saxophone. Read as GM, a guitar was a piano and a bass an organ. In a MegaVoice (LSB below 32) the notes from key 96 up are not music but the noise of strings, frets, valves and breath (21% of its notes in 360 songs), so they are left out, and the velocity chooses a technique, not the loudness; each range gets a loudness of its own. The numbers and ranges come from the Tyros2 Data List, the loudness is a guess, because Yamaha does not publish it. Together +0.164 +-0.015 in AI score on 340 songs. In GS bank 8 is an ordinary variation and nothing changes. Many songs never send the XG reset, or send a GM reset after it; any XG parameter message or an XG drum kit in bank 127 gives them away.

**Latin and oriental kits of Yamaha keyboards** (bank 126, `YamahaKits.h`). The Cuban, Pop Latin, Arabic, Khaligi, Iranian, Turkish and Indian kits have key layouts of their own: read as GM, a bongo was a bass drum and a half-open hi-hat a snare. The layouts come from the PSR-A2000 data list. Each sound plays as its nearest GM relative, for example the *dum* of a darbuka as a low conga and its *tak* as a bongo. The score of the 29 songs that use them rises by +0.26 +-0.07 and +0.14 +-0.06 in two places of each song.

**MT-32** (`Mt32.h`). The older Roland modules number their 128 sounds in another order; the table to GM is the one from [ScummVM](https://github.com/scummvm/scummvm/blob/master/audio/mididrv.cpp). It is used in three cases: the song sends data that only an MT-32 understands (timbres, patches, the display), a GS song selects bank 127, which holds the MT-32 sounds, or the whole file shows it: no GM, GS or XG reset, only channels 2-10, and a bass line on program 64-69, too low for the saxophones that GM has there (`SongFacts.h`). The plugin can know the last one only when it knows the file. The bend range starts at 12 semitones, as on the module. Custom timbres are not decoded. In a song without a reset, bank 127 with the number of an XG drum kit is that kit, as in the XG files that leave out the reset. +0.18 +-0.05 on 62 songs with bank 127.

**Sound effects.** GS keeps rain, engines, laughter or explosions in the banks of programs 122-127, XG in bank 64. All of them were built on noise and pulse from measurements of Sound Canvas VA and S-YXG2006LE, and in songs the AI judge preferred silence to nearly every one. Only the wind chimes and the second telephone play. Silencing the rest, which used to sound like the sea or a helicopter, gave +0.044 +-0.008 on 210 songs.

**Controllers.** Everything that sounds follows channel volume and expression while it sounds, noise hits included; the triangle cannot, and a DPCM hit keeps the volume it started with. Attack and release time (CC73, CC72 and their NRPN) work as measured on Sound Canvas VA: 16 steps make a note rise or fade 4 times slower. Portamento (CC5, CC65, CC84) moves at a constant speed that depends only on CC5 (38: 68 semitones per second, 64: 23, 100: 4.5).

**Effects** follow recordings of Sound Canvas VA. The reverse cymbal (119) rises in a straight line for 1.35 s, stops dead, and ends early when the key is released. Seashore (122), helicopter (125) and applause (126) are swells on the noise channel too; the gunshot (127) is longer and darker at lower keys. They are drum hits like any other. Birds (123) and the telephone (124) have a pitch, so they are notes on a pulse, arranged like those of any instrument. Fret noise (120) and breath (121) are quieter on Sound Canvas VA than the lowest NES volume step, so they stay silent. GS variations of seashore, helicopter and gunshot play as the basic effect; those of birds, telephone and applause are too different and stay silent.

## Loudness

The balance between instruments follows Roland Sound Canvas VA. Each GM program was measured on both synths at eight pitches with the Zwicker model (ISO 532-1), and the difference became a gain table by program and key (`LoudnessTable.h`); drums have a gain for each key of each kit, for the noise and the sample together. A drum gets the phons it has on Sound Canvas VA, but at most 3 dB more K-weighted level (BS.1770). Without that limit a pure low sound, which has few phons for its energy, would cover the bass and the melody.

Only some of the notes fit on six channels, so a song is quieter than on Sound Canvas VA. Drums and the instruments played as samples are corrected for that by ear and score (Drum levels, above).

Pianos, chromatic percussion, pizzicato, harp and the ethnic instruments play 2 dB louder than measured (`loudness::louder`): they fade fast and were lost under sounds that last. Every group of instruments was varied at random; only this change was confirmed on other songs (+0.021 +-0.005 in AI score, twice). Louder leads, basses, brass or organs and quieter strings or distorted guitars made no difference that repeated. With the samples above, the new balance gains +0.012 +-0.002 on 530 songs, though 15 Deltarune songs lose 0.025 +-0.008.

Within one instrument the balance between pitches differs from Sound Canvas VA by 0.6 phons on average between E2 and C7 (without the 2 dB above; before, 1.05). The table is fitted to 22 pitches, every 4 semitones: the notes C alone mislead, since some samples of Sound Canvas VA are quieter than their neighbours (the piano at C4 by 2-3 phons). The truer curve scored 0.0065 lower only because it was about 0.4 dB quieter in the middle, where the melody is; with 0.5 dB more for all notes the score is the same as before (+0.0000 +-0.0015 on 647 songs). Every wave has a loudness curve for the instruments that play on another one than their own: on another pulse width the error is 0.3-0.9 phons, and a saw instrument moved to a pulse stays within 1.6 phons of the saw, except that at full velocity the pulse reaches its highest volume and is up to 2.3 phons quieter. The triangle has no volume control, so quiet low notes are too loud on it, by 8 phons or more in 40% of cases; moving them to a pulse lowers the score by 0.089 +-0.018, so they stay. Drums differ by less than 1 phon in most groups and kits; toms of the Techno and Power kits, and the Orchestra kit, are 2-4 phons too quiet. The timpani is about 4 phons too quiet: it is a pure low sound, and the 3 dB limit holds it back so that it does not rumble.

**Envelopes.** Attack, decay and release are fitted to notes of 3 s on Sound Canvas VA, in phons (`fit_envelopes.py`). Release times (to -15 phons) now differ by 28 ms on average, before by 73. The quietest of the 15 volume steps lies only 11-18 phons below the attack of a normal note, so the long quiet tail of a piano cannot be copied: the note stays on that step until it would be about 30 phons down, then stops. Sharp attacks are not fitted, because every note starts with a 60 ms accent (twice as loud, less with a slow attack or on loud notes; not on the triangle), which GroovaScore likes.

**The triangle** has no volume control, and DPCM changes the volume of others. Two things keep them in proportion:

- *One gain for all songs.* Everything but the triangle plays 6 to 8.5 dB louder than in the measurements, or the triangle would be too loud next to it. The two gains (8.5 dB for notes, 6 dB for drums) are the same in every song. In about 3% of the songs some notes are then too loud for a channel and play at its maximum.
- *A fixed DPCM level.* The NES mixer is not linear: the level of the DPCM channel (register $4011) attenuates the triangle and the noise. It used to stay where the last sample had ended, so the bass changed by several dB from one drum hit to the next. Now it returns to the middle (64) at 30 steps per second, and every sample starts from its own level: 64, or where the sound of the hit it interrupts should be. Before, small errors of interrupted samples added up in dense drum parts and the level could stay near 10 for seconds, with the triangle and noise up to 3 dB too loud. The correction is a jump of more than 16 steps in 6% of the hits of such songs, but it falls in the attack of a louder hit. Score +0.005 +-0.001 on 300 songs with the most drift; spreading the jump over 1 to 50 ms was no better. Samples also fit there best: returning to 0 clipped the kick and cost 0.020 in AI score.

The best case is still limited: with a very quiet bass under loud parts (about one song in ten) the triangle stays louder than it should.

Velocity, volume and expression follow the GM curve, 40 log10(x/127) dB each, also as in Sound Canvas VA. The one exception is very quiet notes: they play at the lowest volume step instead of falling silent.

How much a part matters to the router is a separate number: the same GM curve plus one constant per instrument, saying how much louder it is than the average instrument at the same pitch. It does not depend on the note played. With loudness by key, a bass line lost its channel whenever it went down, only because low notes sound quieter.

## How it is measured

**GroovaScore** (the MusicJudge paper) is a neural model that rates music by ear, without a reference. Its instrumental version was chosen because it agrees with the listener's verdicts on earlier versions of this plugin: it prefers the better one in 64-70% of 130 songs. Its licence allows only non-commercial research, so neither the model nor the script that runs it is in this repository.

Two clips of 40 s per song. Compared with the version before the last round of changes (4170673), on three sets of 200 songs: +0.018, +0.008 and +0.044, each +-0.006. The first set was also used to choose the triangle level; the other two were not used for anything.

- The model is not enough on its own. It does not notice a melody note cut short or a missing bass line, and does not mind random triangle notes. Such errors are found by counting which notes find no channel, and by ear.
- Helpful but left out: repeating the melody on a second, slightly detuned pulse. It scores higher in 83% of songs, but a synthesizer should play the notes in the file and not add voices of its own.
- Useless or harmful: echo, vibrato, changing the duty during a note.
- Not to be trusted: a low-pass filter raises the score in 99% of songs, but it does the same to Sound Canvas VA itself.
- Tuning weights is nearly useless. CMA-ES and 16,000 clips with random weights on 403 songs gave at most 0.01.

## Known limits

- **Uneven chords and lines.** Of two neighbouring chords of a part, one often loses a note, and a background line has holes where more important notes need the channels.
- **No console filters** (90 Hz, 440 Hz, 14 kHz), by design. Only a 1 Hz high-pass stays, which removes the DC offset.
- **No limiter.** At the default volume (50%) the first 40 s of 4948 songs peak at 0.77 of full scale at most, half of them below 0.36. Near 100% loud songs can clip.
- **Mono.** MIDI pan is ignored.
- Pulse and noise have 16 volume steps, so very quiet notes are louder than they should be.
- **GS and XG variations** (bank select) play as the basic instrument. Taking the nearest GM instrument instead, or matching their loudness, did not improve the AI score (-0.016 +-0.010 each).

## Tests

- `ctest --test-dir build/release` after building `robustness_test`, `plugin_test`, `chip_test`, `export_test` and `cartridge_test`. The first feeds random MIDI and checks single rules, GS and XG. The second loads the DLL as a host does and checks settings and the window, which stays hidden; with a song and a file name it also saves a picture of the window. The third compares every channel with the NitroNES classes and needs that repository next to this one. `export_test` checks FamiTracker modules and the export program. `cartridge_test` plays NSF and .nes files in the NitroNES emulator and compares the registers with the engine after every tick.
- `python tests/host_test.py <vsthost64.exe> <NesVrc6.dll> <NesVrc6Export.exe> <song.mid>` plays a song through foo_midi's own plugin host and checks that the result equals `NesVrc6Export --live`. With `HOST_TEST_SHOW=<picture>` it plays in real time and opens the window in a second host process, as foo_midi does.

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

## The VST2 plugin

The same engine also builds as a VST2 instrument (64-bit), for listening to MIDI files without converting them. It plays whatever it is sent, in real time and without delay, in any host. To know the parts of a song it also needs the file, which a VST2 host does not tell it; foo_midi in foobar2000 does with the patch below. Without it the plugin plays by the sounding notes alone. The window says which is the case.

### Install

1. `cmake --preset release` and `cmake --build --preset release`.
2. Copy `build/release/NesVrc6.dll` into the VST folder of the host. In foobar2000 it is set under *Preferences > Playback > Decoding > MIDI*; select **NES VRC6** as the player on the same page.

The DLL has no dependencies.

### The song file (optional)

The patch in `foo_midi/` makes foo_midi pass the path of the song to its plugin host in the environment variable `FOO_MIDI_FILE`. The plugin reads that file at start; nothing is stored on disk.

1. Make a folder with `foo_midi` (clone tag `v3.2.3.0` with `--recurse-submodules`), `sdk` (foobar2000 SDK 2025-03-07) and `3rdParty/WTL10_10320` (unpacked from `Releases/WTL10_10320_Final.zip` in the WTL repository; its main branch is the older 9.1).
2. In `foo_midi`, run `git apply --ignore-whitespace` with `song-path.patch`.
3. Copy `build.ps1` next to those folders and run it. Replace only `foo_midi.dll`. Updating foo_midi in foobar2000 removes the patch.

### Settings

The plugin has a window (in foobar2000: the *Configure* button next to the player). It shows what each NES channel plays at the moment: loudness, note, pulse width and instrument or drum. It also says whether the song is arranged from the whole file or live. A host renders ahead without saying how far, so the window works it out from the clock and may be off by a fraction of a second. foo_midi opens the window in a separate process, so the playing one passes this through shared memory (`Status.h`); nothing is written to disk. There, changes apply from the next song.

| Setting | Default | Meaning |
|---|---|---|
| Volume | 50% | |
| VRC6 expansion | on | two more pulses and a sawtooth; off: only the channels of the NES itself |
| Detune equal tones | on | when several channels play the same tone, each is tuned slightly apart, so they do not cancel each other |

## License

The code is under the [MIT license](LICENSE). **The license does not cover the drum sounds** in `src/music/samples`, which are built into the program and into the files it exports. Seven of them are synthesized by `gen_samples.py` and are free to use. The others belong to their owners: 26 are single hits recorded from Roland Sound Canvas VA, `snare_room` comes from *Super Mario Bros. 3* (Nintendo), `snare_hiphop` from *Ninja Gaiden* (Tecmo), `kick_room` from a FamiTracker module by RushJet1 and `tom_room` from one by hEYDON. Replace them if you need a build without third-party sounds.
