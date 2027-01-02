# MIDI to NES converter

NesVrc6Export turns any General MIDI, GS or XG song into music for the NES: a FamiTracker module to edit, an NSF file, a `.nes` cartridge that runs on an emulator or a console, or a sound file. It also plays MIDI files in foobar2000. It writes for the NES sound chip (2A03) with the Konami VRC6 expansion: 4 pulses, sawtooth, triangle, noise and DPCM samples.

A MIDI file often has 20 or more notes at a time and this chip plays six. The converter reads the whole song first and then plans every note: whether it plays, on which channel and for how long, so that the melody and the bass stay whole. It never changes how loud the file says a part is. There is nothing to configure per song. It is written in C++23 without any libraries; the sound chip comes from my emulator [NitroNES](https://github.com/hakerg/NitroNES), the first instrument tables from my older [Midi-to-FamiTracker-converter](https://github.com/hakerg/Midi-to-FamiTracker-converter).

## Quick start

1. Download `NesVrc6Export.exe` from [Releases](https://github.com/hakerg/midi-to-nes-converter/releases/latest) (64-bit Windows, one file, nothing to install). It is not signed, so Windows may warn about an unknown publisher.
2. Start it, drop MIDI files on the window, choose the formats and press Export. Or use the command line:

```
NesVrc6Export -f ftm,nes --rate 120 -o exported song.mid folder_with_songs
```

`NesVrc6Export --help` lists all options.

**Building it yourself:** `cmake --preset release` and `cmake --build --preset release` (CMake 3.25, Ninja, MinGW-w64 GCC 15 or newer). The program appears in `build/release`.

## Playing in foobar2000

With a small component, [foobar2000](https://www.foobar2000.org/) plays MIDI files (mid, midi, kar, rmi) through the converter, with exactly the sound of an exported file.

1. Download `foo_nesvrc6.fb2k-component` from [Releases](https://github.com/hakerg/midi-to-nes-converter/releases/latest). The converter is inside. It needs foobar2000 2.x, 64-bit.
2. Open the file with foobar2000 (or *File > Preferences > Components > Install...*), press Apply and let foobar2000 restart.
3. Add MIDI files to a playlist and play them. If another component plays them, such as foo_midi, move *NES VRC6 MIDI player* above it in *Preferences > Playback > Decoding*.

Options of the converter can be added in *Preferences > Advanced > Decoding > NES VRC6 MIDI player: converter and its options*, after the path: for example `--no-vrc6` for the NES alone, or `--no-detune`. To play MIDI files as before, move the component down or remove it.

The component only gives the song to `NesVrc6Export --pipe` and plays what comes back; nothing is written to disk. Four minutes of music are ready in about half a second.

**Building it yourself:** build the converter first, then run `powershell -File foobar2000/build.ps1 <SDK folder>` (Visual Studio and the [foobar2000 SDK](https://www.foobar2000.org/SDK) 2025-03-07). The package appears in `build/foobar2000`. With `-Develop` the component runs the converter from `build/release`, so a new build plays at once.

## Formats

| Format | What it is |
|---|---|
| wav, mp3, flac, ogg | Sound, mono. The loudest moment of every song is at -1 dB, so nothing clips. All but wav need `ffmpeg.exe` in the PATH or next to the program. |
| ftm | FamiTracker module, made to be edited (below). |
| nsf | Music file with its own player. The chip gets the same register values as in the audio formats. |
| nes | Cartridge with mapper 24 (VRC6), up to 256 KB. Optional: a piano roll with a keyboard, channel levels and time; control with the pad (Start pauses, left and right jump, Select picks a channel, A mutes it, B plays it alone). |

The tick rate, 240 per second by default, is how often volume and pitch change. In AI score 120 costs 0.001 and 60 costs 0.012-0.020. A cartridge counts ticks from the picture, so there 60 means 60.1. A song that does not fit in a cartridge is saved at a lower rate and the program says so; at 240 this happened to one song in 300. Notes start on the nearest tick.

**Triangle at rest.** After power-on the triangle of an NES stands at its highest step, and the mixer is not linear, so noise and samples are 2.3 dB quieter until the triangle first plays; in 44% of 300 songs that is later than 10 seconds or never in the first minute. The NSF and cartridge player therefore moves the triangle to zero before the music starts. Drums in an emulator are then within 0.2 dB of the audio formats. A FamiTracker module does the same with a note A#0 of 1/60 s in the first row, when the triangle does not play there. A module that repeats from its first row has no such note, because every repeat would move the triangle again.

**Loop.** With this setting ftm, nsf and nes files repeat. They follow the loop markers of the MIDI file: the texts `loopStart` and `loopEnd` (also as the end of a longer name), `[` and `]`, two or more markers `Loop` (from the first to the second), controllers 116 and 117 (EMIDI, XMI), 110 and 111 (HMI), or 111 alone (RPG Maker). Without an end the loop reaches the end of the file; what follows the end of the loop is left out. A file whose loop holds only silence plays once. Without markers, or with a single `Loop`, which does not say where to go back to, the song starts again from the beginning after the last note fades. In a module the loop starts with a pattern and the last row has Bxx; NSF and nes files return to the exact tick.

**FamiTracker modules.** The song is laid out first and then played by the engine on FamiTracker's own clock, so the module follows the sound closely. Exported by Dn-FamiTracker to NSF and played in an emulator, 24 songs (some at 60 ticks, some without VRC6) have about 98% of the sounding time of each channel in common with the engine, and the volume differs by 0.5 dB on average.

- By default a row is the longest on which the notes still fall, made two times shorter as long as even one note has no row of its own (two notes of a channel in one row, or a note moved to the next row). About a fifth of the songs need no shorter rows than 1/16, others go down to 1/256. When the whole song no longer fits with shorter rows, only the bars that need them get them; there the speed changes in the middle of the song. Notes are lost only when that does not fit either, or when a row would have to be shorter than FamiTracker can play (about 10 ms). With a length of row chosen by hand it stays as chosen. Patterns are whole bars, about 64 rows, and start where the bar starts, also after a change of metre.
- The tempo is the BPM of the song when a row is a 1/16 (speed 6). Tempo changes are written as Fxx in the DPCM channel, only when they exceed 1.5%.
- A note between two rows gets Gxx. With exact timing off every note starts on a row.
- A song of more than 128 patterns gets longer patterns, or two patterns in which every other row is empty become one at half the speed. If that is not enough, patterns are filled up to 256 rows with as many bars as fit, and a bar of more than 256 rows is divided.
- There is one instrument for each program and pulse width, with the usual envelope of its notes as a volume macro. The volume column changes in the middle of a note only when the note departs from it.
- Pitch bend is Qxx, Rxx and Pxx, portamento 3xx, vibrato 4xx, detune Pxx. Pxx reaches only 127 timer steps to each side, so a bend of more than 0.6 semitone moves the note by whole semitones with Qxx or Rxx and Pxx holds the rest; in 205 songs with 349,000 Pxx none reached the end of its range. The lowest note of FamiTracker is C-0 (MIDI 24): the VRC6 notes A0 to B0 that the engine can play sound an octave higher in a module. The DPCM drums lie on their General MIDI keys. The engine mixes DPCM hits, so one drum can need several samples (another volume, or with the tail of the previous hit). A module holds 64: when a song needs more, it is played again with volumes rounded to 2, 3, 4, 8 or 16 dB and shorter tails, and at last with only the loudest of simultaneous hits, until they fit. NSF and .nes files do the same with 126 samples and a limit on their total size.
- The level of the DPCM channel sets the volume of the triangle and the noise. The engine moves it back to the middle (64) after each sample; FamiTracker leaves it where the sample ended. So every sample gets a short tail that returns to 64 by itself, and the song starts with Z40 (without it the triangle was 4.3 dB louder until the first drum). As in the engine, every sample has the level it starts from; one that carries on the sound of an interrupted hit starts away from 64 and lies three octaves higher.
- When two notes of a channel start in the same row and there is no room for shorter rows, one of them is lost. The program reports the number.

Vibrato starts at another phase than in the engine, and FamiTracker's vibrato at 240 ticks can only be 3.75 or 7.5 Hz instead of 5.5.

## How a song is arranged

Nothing is decided in real time. `readScore` (`src/plan/Score.h`) runs the song through the engine without sound and writes down every note: when it starts, when it ends or fades out, and its part. A part is a MIDI channel with an instrument. `Planner` (`src/plan/Planner.h`) then gives each note a channel, a pulse width and an end, or leaves it out, and the engine follows that plan. A song of four minutes takes about half a second, sound included.

**What a note is worth.** The plan looks for the largest sum of values. The value says how much the AI score drops when the note is missing. It was measured by taking random notes and whole parts out of several thousand fragments:

- It grows with the square root of the time the note sounds.
- It is highest where melodies lie, at C5, and falls to half 9 semitones away. The bass is worth as much as C5 at any pitch.
- The second note of a chord from the top is worth half of the first, the third a third.
- An echo, a tone that another part started up to half a second earlier, is worth half.
- It falls with the square of the part that is played: a note cut in the middle keeps a quarter. So a note that would be cut soon is better not started. When only the next note of its own line ends it, as in an arpeggio with the pedal down, it loses just the part it would ring on: the value is the part of the note that plays times the part that plays before the next note of the line. A lower note does not end it: that is the accompaniment under a held melody.
- A note of a line that plays only half within 20 s before and after it is worth a quarter too. So whole lines play instead of scraps of many. A line is one voice of the chords of a part: the top notes, the second ones from the top, and so on. A line of which less than half would play there is silent and the others get its place, until no such line is left. Two or more notes in a row that would each play less than half are silent together. A single cut note stays, or the melody would have a hole.
- The loudness of a part does not matter, and neither does the velocity of a note. They only set how loud it plays.

**One waveform per part.** A line that jumps between pulse, saw and triangle changes its timbre, so each part has one of them for the whole song. All parts start on the pulses, and then each moves to another waveform as long as the sum grows. So a free saw or triangle finds its part by itself. Bass instruments belong on the triangle, saw instruments on the saw and the others on the pulses; elsewhere a part is worth a fifth less. Only basses may take the triangle, or the lowest part when no bass instrument plays. Once every low part was a bass then: three guitars and strings shared one triangle while the pulses were silent (Metallica, One, at 2:43).

**The best arrangement of the notes** of a waveform is found by going from chord to chord and remembering the sets of notes that may sound at that moment, with the best sum for each. Only the 24 best sets are kept. Notes struck within 21 ms are one chord, or some of them would start and be replaced a few milliseconds later.

**One bass.** The bass is the lowest note of the bass instruments that sounds, so a doubled bass does not take a second channel from the melody. When the basses rest for longer than a note lasts, before it, during it and after it, the lowest note of all is the bass (the piano of Onestop at 2:22).

**Channels.** Among the four pulses, notes below A1 try the VRC6 ones first, which reach an octave lower, and so do notes with a width that only the VRC6 has. A note that an NES pulse cannot play (below 55 Hz, A1) plays an octave higher when both VRC6 pulses are taken. Without VRC6 the same plan uses two pulses and the triangle, and saw instruments play on a pulse.

**Bass an octave up.** In the basses of Sound Canvas VA the ear hears the second harmonic 1 to 14 dB louder than the fundamental, and the triangle has no even harmonics at all. So the General MIDI basses (33-40, contrabass, tuba, Bass & Lead) sound an octave higher, on every channel, so that a line does not change octave with its channel.

**Detune.** When several channels play the same tone, also in different octaves, the loudest one plays the nearest period of the timer, and the second goes to the other side of the right pitch: higher if the first comes out too low, lower if too high. A third goes to the side left over. So the smallest possible difference is enough, and they do not lock in phase and partly cancel, which can take away the fundamental and make a melody sound an octave higher. The detune is 5 cents, in whole steps of the timer; from about E4 on the pulses, where one step is more than that, it is one step, as long as it stays within 10 cents of the right pitch. The 10 cents are measured from the right pitch, not between the channels, which lie on both sides of it and so can be up to 13 cents apart. That works up to G#5. Higher up all of them play in tune. Two pulses on one tone used to have exactly the same frequency 62% of the time, now 20%. It is worked out again whenever a note starts, ends or changes pitch, except by vibrato and portamento, and moves smoothly (50 cents per second). The AI score likes detune, and more of it, but to the ear it is only a necessary evil, so its size is not tuned by the score. Periods are rounded to the nearest value of the register. An earlier version switched between two values 240 times a second to hit the exact pitch, which made very high notes crackle. High up the register itself is coarse (15 cents per step at C6, 33 at C7), on VRC6 pulses exactly as on the NES ones: they have the same clock divider and only reach lower, so moving high notes there gains nothing.

**The plan does not touch the volume.** A note that matters more is more likely to get a channel, never louder. The balance is set for instruments, drums and the triangle, and is the same in every song. Every held note sinks by 12 dB within 0.8 s after its attack and stays there, whatever it plays: an unchanging pulse wave covers the others more than a real instrument does. Sound Canvas VA does not do this; the score is about 0.06 higher with it. It used to start with the key, so slow pads and strings lost most of it before they reached their full loudness and were 3-7 phons too quiet next to the other instruments; now they are within about 1 phon. That alone cost 0.004, because the louder pads cover the melody; sinking by 12 dB instead of 8 gives it back (+0.011 against 8 dB on 273 songs). A faster fall is worse (-0.011 at 30 dB/s), a slower one no better. Very soft pads are still too loud, because they are already on the quietest of the 15 volume steps.

### Against the router it replaced

Until January 2027 a router decided about each note the moment it started, from some 15 constants in decibels and a few facts about each part. The plan knows what comes next, so it can leave a note out instead of cutting another one.

| | router | plan |
|---|---|---|
| Score, 1265 fragments | | +0.041 +-0.007 |
| Score without VRC6, 347 songs | | -0.010 +-0.017 |
| Melody notes cut (77 songs) | 2.6% | 1.2% |
| Melody notes silent | 1.6% | 4.0% |
| Melody tones that sound in no octave at all | 1.6% | 1.5% |
| Bass notes cut before the middle | 1.3% | 0.0% |
| Background notes played | 66.0% | 64.6% |
| Background notes cut | 9.6% | 3.7% |
| Times a line stops or comes back | 47,400 | 53,300 |

More melody notes are silent because the plan does not care which of two parts plays a tone they share: nearly always another one plays it, sometimes in another octave. More often than before a background line has a hole.

The rule that whole lines play instead of scraps used to look at the whole song at once, so a part that played well in one place kept its scraps in another. In *Golden Hymn* from *Hollow Song of Birds*, with 15 melodic parts at a time, the trumpet lost up to half of its theme and every tenth note of two guitars came through. Looking 20 s around each note, and leaving out a line that would be mostly holes, scores +0.005 +-0.002 on 1126 songs not used for the choice. Stretches of 5 s in which something, but less than 30%, of a line plays went down from 6.1% to 2.4% (in that song from 10.5% to 3.6%); stretches in which a line is silent went up from 8.3% to 14.6%.

A line was a whole part at first. In *Chaos King* from *Deltarune*, between 2:18 and 2:28, a power chord of the guitar came through in 7 of 36 strokes, because the part played more a few seconds later. Now every voice of its chords counts apart, and the plan is made again after scraps are silenced: +0.010 +-0.004 on 1126 songs not used for the choice. All or nothing is too strict: a line that must play 80% of its notes costs 0.03 for voices and 0.10 for whole parts.

In *Field of Hopes and Dreams* from *Deltarune*, at 1:40, the melody was silent and its echo played, 8 dB quieter and 0.12 s late: its notes are the same but ring a little longer, so they were worth 1% more. An echo worth half scores +0.006 +-0.003 on the same 1126 songs. Preferring louder parts instead also brought the melody back, but the score fell the more, the stronger it was (-0.001 to -0.011). With the loudness of a part taken from 20 s around each note, in dB or in phons, as a mean or a sum, a weak preference next to the echo rule changes nothing (-0.002 to +0.002 on about 600 songs), and in place of it scores 0.001 to 0.008 lower in all but one of the eight variants.

At the start of *BIG SHOT* from *Deltarune*, strings meant to last 1.7 s were cut by a tremolo after 0.2 s, each time just as they had swelled: a free channel always took a note, however short a piece of it would play. Judging single notes, by their attack or by the part that plays, stops this but makes holes in melodies: notes missing between two that play rose from 1.28% to 1.53% of all notes. Silencing cut notes only in a row first lost 0.002, most of all in broken chords with the pedal down, where each note is ended by the next one of its line and nothing is cut. With the value that knows this, the score is +0.0020 +-0.0012 on 2252 fragments and the holes fall to 1.25%. It matters that only a note at least as high ends the one before. When any note did, the score was +0.0005 +-0.0014: in piano pieces the accompaniment cut the melody, and *Hopes and Dreams (Solo)* lost its chords.

A part is not split after a long rest, although it may come back with another melody. Splitting at every rest of 8 s costs 0.011 +-0.004. Splitting only when the mean pitch differs by an octave gives +0.002 +-0.002, too little for two more constants.

Which waveform suits which pitch was measured by moving random parts to other waveforms (4,800 moves). The triangle is better than a pulse below about E3 (+0.23 +-0.07 for a part between E2 and E3) and worse above (-0.15 +-0.05 up to E4); the saw is as good as a pulse at every pitch. Rules made from this (the triangle for every part below F#3, the saw without a penalty) looked better on the first sets, up to +0.02, and gave nothing on new ones. One pool of six channels for all notes, with waveforms chosen afterwards, scored -0.05 +-0.02.

Every rule was switched off alone to see whether it still earns its place (647 songs, about +-0.004). Without the sinking of held notes the score falls by 0.087, without the drum under the snare by 0.041, with every part equally good on every waveform by 0.030, without 5/16 and 7/16 by 0.029, without the triangle for the lowest part when there is no bass by 0.018, with every note worth the same whatever its length by 0.016, without silencing scraps by 0.009, with lines judged over the whole song by 0.008, and without the worth of the bass, of echoes or of chord notes by 0.006 to 0.007. The fallback for resting basses does not show in the score, but without it the piano of Onestop is gone. A planner that remembers nothing and silences the least valuable note at every chord is much shorter and scores 0.0025 +-0.003 lower: one long note beats each short note of a melody alone, though not all of them together, so a pad silenced the flute of a whole song. Fewer remembered sets or fewer rounds lose about 0.003.

Tried and left out, because the score did not rise: a bonus for the part that leads, for the highest note or for loud parts, leaving out whole parts of which little would play, a smaller value for tones that already sound (-0.021 when much smaller) or that a louder part plays at the same moment (-0.003 +-0.003), a wider or narrower range of the melody, a value above zero for very high and low notes (-0.013 +-0.006), a harder loss for cut notes (-0.005 +-0.004), counting a cut by loudness instead of time, and the lowest note as the bass in every song (-0.039 +-0.018). More notes are not the way either: with as many channels as needed for all of them, the score is 0.12 lower.

An earlier version also set the volume from the file: the melody of every song at the same level, the background closer to a common one, the highest note 4 dB louder. It scored about 0.1 higher and was wrong. A quiet, fading passage came out at full volume, and a high piano in the background was boosted for being the highest. A synthesizer has to play the file, not improve it.

### Pulse widths

The width is not tied to the instrument. It is chosen for each part of a song, from the whole file, and stays the same from the first note to the last, because a line that changes its timbre is annoying. The parts choose one after another, the longest first. Each has 1/8, 1/4 and 1/2 to choose from and takes the cheapest:

- a width costs as much as the share of the part's time in which another part with this width plays,
- 1/8 is cheaper for high parts (by 0.5 per octave above F#4, and dearer by as much below it); making it cheaper for the melody too costs 0.027 +-0.008,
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

### How the rules were chosen

A rule stays only if it raises the AI score, saves melody notes, or fixes something a listener heard. The score is the mean of three listening models (GroovaScore, Audiobox Aesthetics and TuneJury), each in units of its spread between songs. This one number decides, not the opinion of a single model. It is measured on 30 s of each song. Detune is switched off on both sides when rules are compared.

The score does not decide alone. A first version of the plan scored just as well, but it left out the long bass note of Onestop again and started notes that were replaced after 10 ms. Counting cut and silent notes, and going back to the places listeners had complained about, found both.

Measured with the routers before, and still true:

- A note that lost its channel must not come back in the middle: -0.10 +-0.01.
- The triangle only for bass instruments: -0.10 +-0.02 without that rule.
- Arpeggios are gone: +0.03 without them. They also sound like another instrument.
- Bass an octave up: +0.01 to +0.04 on the triangle, and +0.02 more when the other channels do the same.

## Drums and effects

**DPCM** sounds are kept as plain recordings (`src/music/samples`, 8-bit WAV) and turned into 1-bit data at the moment of the hit, which takes a fraction of a millisecond. So a hit can have any volume and pitch, and hits that sound together are mixed into one sample: a new hit starts a sample that also holds what is left of the earlier ones. Nothing on DPCM cuts anything else. The same sound at the same pitch twice in one chord plays once, with the power of both, because two copies in phase would be 6 dB louder instead of 3. Volume is the one at the start of the hit. Every sample has a lowest level (see below) and quieter hits play at that level; those below -40 dB are silent.

**Noise** plays what has to be bright: hi-hats, ride, shakers, tambourine. Every sound has a fixed importance, whatever its velocity. A hit at least as important as the one still sounding always replaces it, and a less important one only if it is worth more than what is left of the old decay. Seashore, applause and the other long sounds follow the same rule, and one that has been replaced does not come back. Of hits within 21 ms the most important plays: a closed hi-hat before a ride. When velocity counted, now one won and now the other, and hi-hats were cut after 8 ms (Onestop at 1:04). Snares use both channels: noise, with a quieter drum tone on DPCM under it. Noise fades along a square curve, as real drums do: most of a hit is over in the first half.

**Kits.** Standard, Room, Hip-Hop, Techno, Power, Electronic, 808, 909, Jazz, Brush and Orchestra, chosen by program as in GS or XG. Each has its own kick, snare tone, snare noise and toms (Brush shares some with Jazz and Standard); the drum machines also have a darker hi-hat and the clap and cowbell of the TR-808. Each key of each kit is as loud as on Sound Canvas VA (see Loudness). An unknown GS variation plays as the nearest lower kit (17 is Power, 49 Orchestra), as on Roland modules.

The AI score would like every kit to be the same: the best kick, snare and hi-hat, always. So it only picks the group of sounds that are nearly as good as the best one, and within it every kit gets a sound of its own, close to what it is in the original. Two kits are now at least 0.36 apart in timbre (mean difference of band levels over time, in units of 10 dB); in version 2.0 the closest were at 0.23, and some kicks differed only on paper (0.02, now 0.08).

**How the sounds were chosen.** All drums were chosen again with the three-model score; the first set came from GroovaScore alone. About 500 sounds (Sound Canvas VA, Yamaha S-YXG2006LE, SC-55, FamiTracker modules, NES games, synthesized ones) were played at the same loudness in random combinations in 2,450 songs, and a regression gave the effect of each. The best ones were then compared directly inside each kit, in songs that use it. The new drums against version 2.0: **+0.100 +-0.005** on 1126 songs not used for the choice; songs with brushes +0.13, Yamaha *Live!* kits +0.07, oriental kits +0.16. The results:

- Low drums must be short and clean. The noise of DPCM is always equally loud, so the long quiet tail of a kick or timpani is nothing but crackle, and fast hits merge into a rumble. Kicks and the timpani are plain falling sines of 0.15-0.35 s (timpani +0.04, kicks +0.02 to +0.15 against recordings), one of them with a 3 ms click, toms are sines or recordings cut to 0.25 s, and a low sound ends where only 4 steps of the 7-bit counter are left. Longer sines of 0.3-0.4 s sounded artificial and were removed.
- Noise does not replace a kick: eight kicks on the noise channel lost 0.03-0.14. Noise under a DPCM kick changes nothing, and toms or congas on noise score the same as samples.
- Other ways of encoding (noise shaping, look-ahead search) are noisier than the simple one in the audible range.
- Snare noise should be brighter than it was: periods 7 to 9 of 16 score 0.06 to 0.08 above 11, and a falling pitch at the start loses 0.05 to 0.15, so that effect is gone. The tone under it matters as much (up to 0.1 between tones in one kit). Playing the whole snare on DPCM loses.
- The noise of DPCM does not get quieter with the sound, so every sample has a lowest level, where the two are equally loud in dB(A) (-12 to -24 dB, worked out by `gen_samples.py`). A quieter hit plays at that level. Asking for 3 dB more raises twice as many hits and loses 0.006. A guiro needs a level far below its limit, so it is on noise.
- Recordings must not have been through DPCM before. The orchestra hit, taiko, synth drum, sticks and 808 snare used to be decoded from old DPCM samples and carried that noise into the new ones; now they are recorded from Sound Canvas VA (same score). The snare tone from *Ninja Gaiden* and the tom of the Room kit exist only as DPCM; the snare is still the best one found, so it plays in Standard, three semitones higher than in Hip-Hop.
- The orchestra hit is not the usual one but *Bam Hit*, its GS variation 19, 0.22 s long. The usual one lasts 0.8 s, and for 0.3 s of that the noise of DPCM is nearly as loud as the sound, which is heard as a growl. Cutting it short was not enough (+0.006 to +0.016); about 35 other hits and lengths, from Sound Canvas VA, `gm.dls` and 13 soundfonts, were compared. Bam Hit was the best each time: +0.090 +-0.009 on 141 songs with an orchestra hit, two fragments of each. Saturating it to the loudness of the old one (it is 1-3 phons quieter) costs 0.013. Its level hardly matters to the score, which rises slowly down to silence (+0.008 for 10 dB less, +0.019 without the instrument), so the level stays chosen by ear. Playing it as a falling arpeggio on a pulse is no better: chords and octaves over 1-3 frames per step score 0.04-0.35 lower, the best falling one (+12, 0, -12) the same (-0.013 +-0.011, 164 songs). A short plain note scores 0.06 higher, but silence 0.04, and the note takes a channel from the melody.
- Congas, bongos, cowbells and timbales are samples; hi-hats, cymbals, shakers, tambourines and the clap of acoustic kits are noise (clap +0.03). A sample under a crash, splash or china changes nothing (+0.000), so there is none.
- One snare layer that the model liked was left out: a gong ringing for a second at a fixed pitch, which clashes with the music.

Rare drums used to lower the score, and it was better to mute them. There were three reasons: samples had no volume, so a conga was 12 phons and a kick 10 phons louder than on Sound Canvas VA; some sounds were poor, such as a clap on metallic noise; and hits on DPCM cut each other. Now muting them no longer helps (-0.004 +-0.003).

**Drum levels** are those of Sound Canvas VA (see Loudness), with two corrections for the AI score (`drums::louder`): hi-hats +16 dB, snares and rides +8. Kicks, toms, cymbals, claps and the rest need none. Every correction of version 2.1 was tested again with the new sounds: hi-hats had +13 and +10, kicks, snares and rides +5, the cowbell -2, all others +2. Fewer numbers score higher: together with the limit below, +0.008 +-0.002 on 1047 songs. The level of a kick hardly matters to the score: 5 dB less gains 0.003 +-0.002, while a snare 3 dB quieter loses 0.010.

- Louder hi-hats, snares and rides would score up to 0.005 more, at +20 and +12 dB. But then 80% of the hits reach the full scale of the noise channel (now 43% of the hi-hats and 62% of the snares, before 33% and 39%), where loud and soft ones sound alike.
- A drum sample is never amplified above its recorded level before these corrections. The table asked for up to 6 dB more for low kicks and toms, which only drove them into the full scale of DPCM. The limit gains 0.0013 +-0.0003 on all songs and 0.020 +-0.004 on 54 songs with the Yamaha Dance kit, where the kick was too loud by ear.
- Holding every drum 3 dB below the energy it has on Sound Canvas VA loses 0.009, and 6 dB below 0.033.
- The melodic programs on DPCM were 3-5 phons too quiet by ear and by measurement, so the orchestra hit is 4 dB louder than its measured level and the timpani 2 dB; the taiko and synth drum are at -5 dB (before -7). The score does not ask for this: it sees no clear difference for the orchestra hit and prefers the other three quieter (-0.02 to -0.03 for 4 dB more). Letting them go past the full scale of DPCM costs 0.022, so a hit at full velocity gains less than 1 phon.
- Without a correction a hi-hat plays on steps 1 to 5 of 15 and is lost in the song.
- Toms, cymbals, cowbell and other drums change the score by less than 0.003 for 3 dB either way, so they have no numbers of their own.

A closed or pedal hi-hat always stops an open one. Cymbal and open hi-hat tails are about half as long as on Sound Canvas VA, on purpose: full-length tails hid other hits and lowered the AI score by 0.011 +-0.002.

**GS and XG.** After an XG reset, keys 13-34 mean other drums than in GS (33 is a bass drum, not a metronome); they are translated, and the brush kit has its own snares. The map, drum levels and the effect bank were checked on Yamaha S-YXG2006LE. Also supported: XG part mode, SFX kits (applause, helicopter, gunshot, birds, rain, sea; the rest is silent), the level of a single drum (NRPN 1Ah and the GS and XG messages) and its pitch (NRPN 18h and the XG message; one step is 0.45 semitone in GS and a semitone in XG, as measured), master volume messages. On 200 songs all this gives +0.003 +-0.0015 in AI score.

**Bank 8 of Yamaha keyboards** (Tyros, PSR, Genos; `YamahaArticulation.h`). After an XG reset this bank holds MegaVoice and Super Articulation sounds with program numbers of their own: 0-5 are guitars, 16-19 basses, 64 a trumpet, 82 a saxophone. Read as GM, a guitar was a piano and a bass an organ. In a MegaVoice (LSB below 32) the notes from key 96 up are not music but the noise of strings, frets, valves and breath (21% of its notes in 360 songs), so they are left out, and the velocity chooses a technique, not the loudness; each range gets a loudness of its own. The numbers and ranges come from the Tyros2 Data List, the loudness is a guess, because Yamaha does not publish it. Together +0.164 +-0.015 in AI score on 340 songs. In GS bank 8 is an ordinary variation and nothing changes. Many songs never send the XG reset, or send a GM reset after it; any XG parameter message or an XG drum kit in bank 127 gives them away.

***Live!* kits of Yamaha keyboards** (bank 127, programs 80-89): Standard, Funk, Brush, the same three with percussion, Studio, Power 1 and 2, Acoustic. They play as Standard, Hip-Hop, Brush, Room, Power and Jazz, and the brush ones with the brush keys of XG.

**Latin and oriental kits of Yamaha keyboards** (bank 126, `YamahaKits.h`). The Cuban, Pop Latin, Arabic, Khaligi, Iranian, Turkish and Indian kits have key layouts of their own: read as GM, a bongo was a bass drum and a half-open hi-hat a snare. The layouts come from the PSR-A2000 data list. The oriental kits have two drums of their own, a deep *dum* (djembe) and a dry *tak* (muted pandeiro) at several pitches, which scores 0.040 +-0.018 higher than congas and bongos in four places of the 16 songs that use them most; everything else plays as its nearest GM relative. The score of the 29 songs that use them rises by +0.26 +-0.07 and +0.14 +-0.06 in two places of each song.

**MT-32** (`Mt32.h`). The older Roland modules number their 128 sounds in another order; the table to GM is the one from [ScummVM](https://github.com/scummvm/scummvm/blob/master/audio/mididrv.cpp). It is used in three cases: the song sends data that only an MT-32 understands (timbres, patches, the display), a GS song selects bank 127, which holds the MT-32 sounds, or the whole file shows it: no GM, GS or XG reset, only channels 2-10, and a bass line on program 64-69, too low for the saxophones that GM has there (`Score.h`). The bend range starts at 12 semitones, as on the module. Custom timbres are not decoded. In a song without a reset, bank 127 with the number of an XG drum kit is that kit, as in the XG files that leave out the reset. +0.18 +-0.05 on 62 songs with bank 127.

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

Which of several equal tones stays exactly in tune is decided by loudness: the phons the note has on Sound Canvas VA, less what it has faded, or those of the triangle, which has no volume control.

## How it is measured

The score is one number from three neural models that rate music by ear, without a reference: GroovaScore (the MusicJudge paper), Audiobox Aesthetics and TuneJury. Each difference is divided by the spread between songs, and the three are averaged. So 1.0 is the standard deviation between songs; most changes here are worth about 0.01. Older numbers in this file come from GroovaScore alone.

**GroovaScore** came first. Its instrumental version was chosen because it agrees with the listener's verdicts on earlier versions of this converter: it prefers the better one in 64-70% of 130 songs. Its licence and that of TuneJury allow only non-commercial research, so neither the models nor the scripts that run them are in this repository.

Two clips of 40 s per song. Compared with the version before the last round of changes (4170673), on three sets of 200 songs: +0.018, +0.008 and +0.044, each +-0.006. The first set was also used to choose the triangle level; the other two were not used for anything.

- The model is not enough on its own. It does not notice a melody note cut short or a missing bass line, and does not mind random triangle notes. Such errors are found by counting which notes find no channel, and by ear.
- Helpful but left out: repeating the melody on a second, slightly detuned pulse. It scores higher in 83% of songs, but a synthesizer should play the notes in the file and not add voices of its own.
- Useless or harmful: echo, vibrato, changing the duty during a note.
- Not to be trusted: a low-pass filter raises the score in 99% of songs, but it does the same to Sound Canvas VA itself.
- Tried and removed: an equalizer, 8 dB less around 6 kHz. It scored +0.144 +-0.004 on 315 songs, but it sounds odd, and most of the gain is the same taste for less treble. The sound stays as the chip makes it.
- Songs are now rendered for the judges at 48 kHz, as they are played; before, at 24 kHz. Quieter hi-hats are still worse that way (-0.040 +-0.012 at 13 dB less) and louder ones no better.
- Tuning weights is nearly useless. CMA-ES and 16,000 clips with random weights on 403 songs gave at most 0.01.

## Known limits

- **Uneven chords and lines.** Of two neighbouring chords of a part, one often loses a note, and a background line has holes where more important notes need the channels.
- **No console filters** (90 Hz, 440 Hz, 14 kHz), by design. Only a 1 Hz high-pass stays, which removes the DC offset.
- **No limiter.** Each song is as loud as it can be without clipping, in files and in foobar2000. Single loud hits can still leave the rest of a song quieter than modern recordings, and a quiet song plays as loud as a noisy one.
- **Mono.** MIDI pan is ignored.
- Pulse and noise have 16 volume steps, so very quiet notes are louder than they should be.
- The loudest VRC6 pulse is as loud as the loudest NES pulse, as measured on consoles ([NESdev forum](https://forums.nesdev.org/viewtopic.php?t=17741)). Emulators that mix the VRC6 at another level play NSF and `.nes` files with another balance.
- **GS and XG variations** (bank select) play as the basic instrument. Taking the nearest GM instrument instead, or matching their loudness, did not improve the AI score (-0.016 +-0.010 each).

## Tests

- `ctest --test-dir build/release` after building `robustness_test`, `chip_test`, `export_test` and `cartridge_test`. `robustness_test` feeds random MIDI and checks single rules, GS and XG. `chip_test` compares every channel with the NitroNES classes and needs that repository next to this one. `export_test` checks FamiTracker modules and the export program. `cartridge_test` plays NSF and .nes files in the NitroNES emulator and compares the registers with the engine after every tick.

## Retuning

`tools/py` holds the scripts, each with usage in its header:

| Script | Purpose |
|---|---|
| `calibrate_programs.py`, `gen_tables.py` | generate `ProgramTable.h` (waveforms, widths, first envelopes) |
| `gen_samples.py` | synthesize or record the drum sounds in `src/music/samples` and generate `Samples.h` with the lowest clean level of each; lists where each one comes from |
| `fit_envelopes.py` | fit the envelopes in `ProgramTable.h` to another VST synth, in phons |
| `measure_loudness.py`, `usage.py`, `gen_loudness.py` | measure instrument loudness on a VST synth, find the pitches each instrument usually plays, generate `LoudnessTable.h` |
| `compare_channels.py` | compare the balance between channels of real songs with Sound Canvas VA |
| `gen_player.py` | assemble the NSF and cartridge player (`src/export/player`, needs cc65) into `PlayerCode.h` |

They need Python with numpy, scipy, mido and mosqito, and `vsthost64.exe` from foo_midi to play Sound Canvas VA. They measure the converter through `--pipe`. Never run more than one `vsthost64.exe` with Sound Canvas VA at a time: it fails with "Parameter File1 Read Error".

## Background

- D. Huron, [Tone and Voice](https://www.scilit.net/publications/94cabd5623d929e69eb16f5bd5ad72a0) and [Voice Leading](https://muse.jhu.edu/book/47915): voice leading derived from perception, dominance of the highest voice
- [Equivalent rectangular bandwidth](https://en.wikipedia.org/wiki/Equivalent_rectangular_bandwidth) and [auditory masking](https://en.wikipedia.org/wiki/Auditory_masking): basis of the loudness model
- Simonetta et al., [melody line identification](https://arxiv.org/abs/1906.10547): why "the highest note is the melody" is not enough
- Nakamura and Yoshii, [statistical piano reduction](https://arxiv.org/abs/1808.05006): reduction as a trade-off between fidelity and playability

## License

The code is under the [MIT license](LICENSE). **The license does not cover the drum sounds** in `src/music/samples`, which are built into the program and into the files it exports. Eighteen of them are synthesized by `gen_samples.py` and are free to use. The others belong to their owners: 20 are single hits recorded from Roland Sound Canvas VA, 5 from Yamaha S-YXG2006LE, `snare` and `snare_hiphop` come from *Ninja Gaiden* (Tecmo) and `tom_room` from a FamiTracker module by hEYDON. Replace them if you need a build without third-party sounds.
