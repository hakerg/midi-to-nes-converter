# NES VRC6 VSTi

A VST2 instrument that plays any General MIDI stream on an emulated NES sound chip (2A03) with the Konami VRC6 expansion: 4 pulses, sawtooth, triangle, noise and DPCM. It decides by itself, in real time, which notes are worth playing and on which channel. There is nothing to configure per song.

Built for foobar2000 with [foo_midi](https://github.com/stuerp/foo_midi). Instruments, drum mapping and DPCM samples come from MidiToFamiTrackerConverter, the sound chip from NitroNES.

## Install

1. `cmake --preset release` and `cmake --build --preset release` (CMake, Ninja, MinGW-w64 g++).
2. Copy `build/release/NesVrc6.dll` into the VST folder set in foobar2000 under *Preferences > Playback > Decoding > MIDI*.
3. Select **NES VRC6** as the player on the same page.

The DLL is 64-bit and has no dependencies.

## Settings

The plugin has a window (in foobar2000: the *Configure* button next to the player). It shows the song being played, whether it was analysed and how long that took, how many notes found a channel, the delay, and how busy each NES channel has been. foo_midi opens the window in a separate process, so the playing one passes this through shared memory (`Status.h`); nothing is written to disk. There, changes apply from the next song.

| Setting | Default | Meaning |
|---|---|---|
| Volume | 50% | |
| VRC6 expansion | on | two more pulses and a sawtooth; off: only the channels of the NES itself (from the next song) |
| Analyse whole song | on | arrange the whole song before playing ("Knowing the whole song"); needs the patched foo_midi |
| No delay when analysed | on | an analysed song plays without the delay |
| Delay | 500 ms | how far ahead notes are known when a song is not analysed, 0-1000 ms |
| Detune equal tones | on | when several channels play the same tone, each is tuned slightly apart, so they do not cancel each other (see Detune below for how much) |

What the delay is worth, in AI score on 90 ShinkoNetCavy songs, compared with an analysed song:

| Delay | 0 | 100 ms | 250 ms | 500 ms | 1000 ms |
|---|---|---|---|---|---|
| not analysed | -0.029 | -0.026 | -0.013 | -0.004 | -0.004 |
| analysed | 0.000 | | | 0 | |

An analysed song gains nothing from the delay. Without it the same notes get the same channels when a song is played from the start, and 98% of them after a jump or in a loop.

## How routing works

If the plugin knows the whole song, it arranges it once when the song loads ("Knowing the whole song" below). Otherwise it applies the same rules as it plays ("Without the path"). This section describes `ScoreRouter`, the router from before both; it stays in the code for comparison (`plan 0`, `live 0`).

The plugin plays everything 500 ms late, so it knows that much of the future. The delay is constant, so rhythm does not change. At every attack it plans all notes of the next 500 ms again, but carries out only the moment that is due (`Arranger`, `ScoreRouter`). An analysed song does not need the delay ("Settings"). The plan starts from what each channel is playing now.

Each note has points, and the plan (beam search) collects as many as it can:

- **Importance of the part.** Half of it is loudness and half is only the rank of the part among those playing in the window, in steps of 3 dB. Both use the average level of the part, not of the single note, because velocity in MIDI files is often random.
- **Bass on the triangle.** As in most NES music, the bass plays on the triangle even if its instrument is a pulse or a saw (a piano, for example). The bass is the lowest part in the window or the lowest voice of a chord, below about G#3. A quiet echo of the bass does not count, and a part whose own waveform is the triangle goes first. The part keeps its waveform until it moves clearly up or down, and the triangle is not used if it would be much too loud.
- **Place.** The top line of each part and the highest loud note get a large bonus, the lowest note a small one; short ornaments get less of it. A note under a held one is not the top line.
- **Less for** a slow attack, a short note, a foreign waveform, and many notes at once in one part (the top voice loses less than the others).
- **A tone that already sounds** is worth 0.3 of its points.
- **Threshold.** A note must be worth at least 0.6 of the loudest one, before bonuses, so quiet background parts are left out even when a channel is free. The threshold is lower for chord notes and does not apply to the bass.
- **Penalties.** Cutting a note costs up to eight times its points, in proportion to what is left of it. A note held only by the pedal is cheap to cut. Silencing a line or moving it to another waveform costs too.

Notes due within 21 ms count as one chord, and the order in which they arrive does not matter. A sounding note never moves to another channel, and a skipped note never enters late. There are no song-wide statistics: besides the notes themselves, the router only remembers the waveform each line used within the last second, so a loop sounds nearly the same every time.

Noise and DPCM work separately: a hit at least as important as the one still sounding always replaces it, and a less important one only if it is worth more than what is left of the old decay (on DPCM 1.5 times more). Of hits within 21 ms the most valuable plays. A silent channel always plays. Kick and snare are worth the most; on DPCM, toms count for about half of a kick, and sticks, congas and timbales for a tenth to a fifth. The DPCM weights and the factor 1.5 were chosen on 101 songs whose DPCM hits really collide, and checked on 101 others: +0.005 +-0.002 and +0.004 +-0.002 in AI score. At first the factor applied to noise too, which the model liked slightly better (by 0.000 and 0.004), but it hid crashes and snares behind the tails of other hits: 5% of crashes and 11% of snares, now under 1%. A snare is noise, with a DPCM layer added when that channel is free (always tried in 808-type kits, otherwise only if a crash holds the noise channel), so a simultaneous kick does not remove it.

The reverse cymbal (program 119) is a swell, not a hit. As on Sound Canvas VA, it rises in a straight line for 1.35 s at every key, stops dead, and ends early when the key is released; higher keys are brighter (noise period 9 at key 36, 3 at key 96). It never takes the noise channel from the drums: a hit is heard at once, and the swell returns when the hit's tail is quieter. Its loudness is fitted to Sound Canvas VA, which leaves only a few of the 16 volume steps, so the rise is coarse.

The other sound effects follow recordings of Sound Canvas VA too. Seashore (122), helicopter (125) and applause (126) are swells on the noise channel like the reverse cymbal; the gunshot (127) is longer and darker at lower keys. Birds (123) and the telephone (124) have a pitch, so they play on a pulse, but only while one is free: they never take it from a note. The telephone is two tones at once, played here in turns, one frame each. Fret noise (120) and breath (121) are quieter on Sound Canvas VA than the lowest NES volume step, so they stay silent; playing 120 anyway cost 0.025 +-0.011 in AI score (9 songs). GS variations of seashore, helicopter and gunshot (rain, wind, jet, explosion) play as the basic effect; those of birds, telephone and applause (dog, door, laughing) are too different and stay silent, as do effect numbers in banks from 64 up, which are other instruments on, for example, the Roland SD-90. In 90 songs with effects the AI score did not change (-0.003 +-0.004).

Portamento (CC5, CC65, CC84) works as measured on Sound Canvas VA: a note starts at the key played last on its channel and moves at a constant speed that depends only on CC5 (CC5 = 38: 68 semitones per second, 64: 23, 100: 4.5). CC84 sets the starting key for one note. In "The Sign" the pitch of the lead differs from Sound Canvas VA by a median of 0.02 semitone.

Everything that sounds follows channel volume and expression while it sounds, noise hits included. Only the triangle and DPCM cannot. For the same reason the three slow pads that used to belong to the triangle (89, 95, 101) now play on pulses, where they can fade in (+0.006 +-0.004 on 85 songs).

Cymbal and open hi-hat tails are about half as long as on Sound Canvas VA, on purpose. Full-length tails hid other hits (closed hi-hats lost: 48% instead of 43%) and lowered the AI score by 0.011 +-0.002; letting every hit cut through them lowered it by 0.046 +-0.004 (90 songs).

The previous router (`NoteRouter`, 200 ms, with melody detection in `ChannelAnalyzer`) gave channels to parts from what had sounded so far in the song. It stays in the code for comparison:

| | Previous router | This router |
|---|---|---|
| Notes played differently in the second pass of a loop | 6-12% | 1.6% |
| Notes played differently when simultaneous notes arrive in another order | 2-7% | 0% |
| Notes played differently when velocity changes at random by up to 12 | 6-9% | 5% |

`looptest` measures all three.

## Knowing the whole song

A VST2 plugin only sees events as they are played. The patch in `foo_midi/` makes foo_midi pass the path of the song to its plugin host in the environment variable `FOO_MIDI_FILE`, and the plugin reads that file at start (`LeadParts.h`). Nothing is stored on disk.

`Arrangement` then decides who plays what, before the first note, in memory, with one set of rules for every song (`ArrangeParams`). It works on phrases, not single notes:

1. **Voices.** A part is a MIDI channel and its instrument. Its chords are split into voices counted from the top, and a left hand far below the rest becomes a voice of its own.
2. **Phrases.** Each voice is cut at pauses of 1.5 s.
3. **Order.** The top line comes first, above all that of a part that is on top for most of the song. Then the bass, then the rest by loudness. The second and further voices of a chord wait behind other parts.
4. **Fixed parts.** Each voice of a part keeps one waveform for the whole song: the one where all of it fits, or else most of it. Its phrases share one place in the queue. Where the part plays the same thing again (at least 8 chords with equal keys and rhythm, or a whole phrase), it is played the same way: what does not fit in every repeat is left out, except stretches of at least 8 s of a line of its own that no other part doubles. The four pulses sound alike and form one pool, so the pulse number may change.
5. **Copies.** A phrase that repeats what another part plays drops a little; a third copy goes to the end of the queue.
6. **Network.** A small neural network adjusts the order a little (below).
7. **Channels.** Each phrase in turn takes a waveform with room for all of it. Two parts that alternate can share a channel. If up to 10% of its notes do not fit, only those are dropped. If a line of its own fits nowhere, the phrases in its way move to another waveform they are allowed, whole and unshortened, when that makes room. Otherwise only stretches of at least 2 s are played, and, only without the path, the rest of the phrase looks for room on the next waveform. A line of its own that finds no pulse may use a free saw.
8. **Arpeggio.** The notes of a chord share one channel and alternate at 60 Hz. This sounds like a different instrument, so it is decided once for each part: all of its chords are arpeggios, or none. A part qualifies if it plays at least two notes at once for 90% of its time and at least three for half of it, each for 0.15 s or longer, and more than 20% of these chords would lose notes for lack of channels. Chords with a note below C3 (131 Hz) do not count, and such notes never join an arpeggio: a turn of 1/60 s is too short for two periods of the tone, so only a buzz is left (power chords in a Donut Plains remix sounded like a swarm of bees). Its lower notes then need no channels, and the arrangement is made again without them. If the top note is held while the notes below it change, the new ones join in. Without the path the part is judged by what it has played so far, after 16 chords and 10 s, and goes back only if they fall below 80% of its time. Until this rule every chord was decided separately: on 120 songs parts switched 12 times a minute and three quarters of those with arpeggios played only some chords that way; now it is 0.4 times and none (40 songs without the path: 9 times before, 0.7 now). The AI score is the same (0.000 and -0.001 +-0.004; without the path -0.006 and -0.005 +-0.004). No arpeggios at all scores 0.005-0.016 lower.

**Triangle.** Besides parts whose own instrument is the triangle, only a bass line of at least four notes may use it. A bass line is a line of its own or a left hand, not an inner voice of a chord that is the lowest note only because the bass rests. Until this rule, inner notes of guitar chords filled the free triangle one at a time, which sounded like random notes. The AI score is the same either way (0.000 +-0.001 and +0.001 +-0.001 on two held-out sets). The line must also be steady: it needs at least 80% of the lowest notes of its part (below C4), otherwise the triangle leaves the part alone. A left hand that alternates bass and chord, as in ragtime, used to put its single bass notes on a pulse and only some chord notes on the triangle. On 60 songs of each set this changes the AI score by +0.002 +-0.001 and -0.009 +-0.005; it stays because random triangle notes are worse to hear than a silent triangle.

Leading pulse parts play at 12.5%, which sets them apart (`LeadParts.h`); every other part keeps the pulse width of its instrument. In 598 songs, 68% of the notes on pulse channels play at 12.5%, 22% at 25% and 10% at 50%.

The plugin is not told where in the song it is, so `SongRouter` recognises the place from the notes themselves. In 40 songs it found all notes when played from the start and 99.6-99.8% after a jump or in a loop; the others are routed as they come. Arranging takes about 3 ms, and at most 1 s for the largest file of 9013. Above 100,000 notes the song is not arranged.

**Ringing strings.** In a picked guitar, banjo or harp part every string rings on over the next ones. This used to look like chords, so only the upper notes got a channel and the pattern had holes (intro (2), 0:20). A part in which at least half of the notes start alone and still sound when the next one starts is now one line: each note needs its channel only until the next note takes it over, and it rings on only where a channel is left free. Parts with real chords, such as two-handed piano, are not affected. In 110 songs with such a part 76% of its notes are heard instead of 51%, the leading parts lose nothing, and the AI score is +0.006 +-0.003.

**Detune.** When several channels play the same tone, also in different octaves, the loudest one stays exactly in tune and each quieter one is detuned: by +1, -1, +2 and -2 steps, so that they do not lock in phase and partly cancel. The order is set again whenever a note starts or ends, a note that already sounds needs to be 2 dB quieter to lose its place, and it moves to its new pitch smoothly (50 cents per second). The loudest tone is in tune 83% of the time (48% when the channel decided). This costs 0.004 +-0.002 in AI score, which prefers wide detune, and is kept because the leading tone sounds in tune. A step is 10 cents, as in GXSCC, and gets smaller with pitch because high notes beat faster: 1 Hz, but at least 7 cents (reached near B3). High up, one step of the pitch register is wider than that (15 cents at C6, 33 at C7), so a detuned note switches between the two nearest register values up to 240 times a second and is right on average. An earlier version used at least one whole register step instead, which put high notes 10-60 cents out of tune. In AI score the new rule is slightly better on 71 songs (+0.004 +-0.002) and slightly worse on 70 others (-0.005 +-0.002); a minimum of 5 cents costs 0.008-0.013 and none at all 0.015-0.017. The setting only turns detune on or off. Only notes from the file are affected. Detune is the largest gain of all: about +0.025 in AI score on 200 songs, and better in over 80% of them; unison alone gives about half of it.

**How far from the best plan.** Which notes to play and on which waveform was also solved exactly, as an integer program, for the first 130 s of 96 songs: a note is worth its phrase's priority (doubling every 20 dB) times its length, and breaking a line costs a second on each side. In the 93 songs where the solver proved the optimum, the router reaches 98.0% of it on average (median about 99%, worst 84%); 85% if all phrases were worth the same, 99.9% if the value doubled every 10 dB (28 songs each, measured before the rule below). The judge hears no difference between the optimal plans and the router's (+0.001 +-0.007 and -0.002 +-0.005). Moving phrases that block a line of its own came from this comparison: it brought back 18 such lines in the 93 songs and lost 5, with 8% fewer notes of such lines missing; AI score +0.0035 +-0.0014, 0.000 +-0.002 and +0.002 +-0.001 on three sets. Inner chord voices do not move others: that gained nothing measurable and took room from lines.

**Fixed parts, measured.** When every phrase was decided on its own, a chorus could be played with chords once and as a bare line the next time, depending on what had taken the channels first. The chance that two occurrences of a note are treated differently, on 136 + 116 songs: lines 2.5 -> 1.4% and 2.4 -> 1.4%, further chord voices 4.5 -> 1.9% and 5.0 -> 2.1%, another waveform 4.0 -> 1.0% on both. The price is 1.5-1.8 percentage points of all note time, mostly background and copies of other parts. The judge hears no difference (-0.0005 +-0.0030 and -0.0004 +-0.0026 on 110 + 110 songs, against the version before it, which joined only repeated phrases). Without the 8 s stretches the lines are steadier still (0.4% on both), but long separate lines disappear, such as the one at 1:20 in "Hollow Song of Birds". Playing each part completely or not at all loses 4-7 points of the parts' main voices. Without the path the plugin does not know the whole song, so none of this applies.

**Quiet octaves.** A part often plays its melody with a quieter copy one or two octaves higher. The highest note used to count as the melody, so the copy stayed and the real, louder line was dropped as an inner chord voice (Pokemon SM, Battle! VS Red/Blue, 2:10). A note at least 3 dB quieter than a simultaneous note of its part one or two octaves below now ranks behind the part's real voices. Below C3 this holds at any loudness: in left-hand octaves the lower note is the bass and the upper one only colours it, so it ranks as an inner voice instead of the top one (the piano near the end of onestop.mid lost its chords to such octaves: between 180 and 190 s its lower voices now play 17 s of 20 instead of 1). Without low arpeggios 26.5% of the time of the song's lowest notes would be unplayed; with this rule it is 25.1%, as before. The AI score of both changes together is the same as before (+0.002 and -0.001 +-0.003 on two sets of 80 songs, -0.004 and -0.003 without the path).

**Second voice of a solo.** The lower voices of a part get half of the bonus that its top voice gets for leading the song, so the harmony of a solo goes before background chords. The AI score does not change (0.000 +-0.0003).

**Without VRC6** the same rules arrange the song for two pulses and the triangle (noise and DPCM are not affected). Saw instruments play on a pulse. On 120 songs 70% of the note time finds no channel (42% with VRC6) and leading parts lose 7% of their highest notes (0.1% with VRC6). On 50 songs of each set the AI score is 0.045 lower on one and equal on the other. Separate settings for two pulses were tried (shorter runs, a larger bonus for the lead, other instruments on the free triangle, no fixed roles); none was clearly better on both sets.

**Without the path** (stock foo_midi, another host, live playing, a file that cannot be read) the plugin makes the same kind of plan at every chord, from the last 5 s and the 500 ms preview. Parts keep their roles from everything heard so far, a phrase that is playing goes first, and one that has been silent does not enter for a moment. If the last 64 notes already sounded once, the plugin also knows what comes next, up to 8 s ahead. This scores the same as the plan made from the file (difference 0.000 and -0.001 on two sets of 100 songs), but has more faults. It takes about 0.1% of the time of an ordinary song. Another host can pass the file by setting `FOO_MIDI_FILE` in its process before loading the plugin. Files that use several MIDI ports are always planned this way, because each port is played by a separate instance that hears only its own notes.

**Network.** `PhraseNet.h` is a 30-24-12-1 network that estimates how much a phrase is worth to the judge per second of a channel. It was trained on 14,000 phrases from 432 songs: each was removed from the recording, or added to it, and scored again. In songs it has not seen, its estimates correlate with the real change at 0.29 for played phrases (the hand-made order: 0.13), and hardly at all for skipped ones. It may not lower a line of its own: without that limit it gains more (+0.008 and +0.004), but by dropping lines, which the judge does not mind and a listener does. With the limit it gains 0.003 and 0.001, within the noise in the second set. Gradients of the judge with respect to phrases were tried as well; they can be computed, but agree with the real changes only at 0.21.

Compared with `ScoreRouter` without detune, two clips of 40 s per song:

| Songs not used to choose the rules | AI score | Songs that score higher |
|---|---|---|
| 136 ShinkoNetCavy | +0.052 +-0.006 | 82% |
| 120 from the control list | +0.040 +-0.007 | 72% |
| the same, without the path: ShinkoNetCavy | +0.053 +-0.006 | 82% |
| the same, without the path: control list | +0.046 +-0.007 | 76% |

Rules that cut faults further scored lower in ShinkoNetCavy songs, so they were not used.

To rebuild the patched component (needs Visual Studio 2026 with ATL):

1. Make a folder with `foo_midi` (clone tag `v3.2.3.0` with `--recurse-submodules`), `sdk` (foobar2000 SDK 2025-03-07) and `3rdParty/WTL10_10320` (unpacked from `Releases/WTL10_10320_Final.zip` in the WTL repository; its main branch is the older 9.1).
2. In `foo_midi`, run `git apply --ignore-whitespace` with `song-path.patch`.
3. Copy `build.ps1` next to those folders and run it. Replace only `foo_midi.dll`. Updating foo_midi in foobar2000 removes the patch.

## Loudness

The balance between instruments follows Roland Sound Canvas VA. Each GM program was measured on both synths at eight pitches with the Zwicker model (ISO 532-1), and the difference became a gain table by program and key (`LoudnessTable.h`). Noise drums have a gain for each key of each kit. In 808-type kits the snare uses two channels, noise and DPCM; it was measured as one sound, and the noise layer balances the sum. The NES mixer is not linear, so a hit sounds louder or quieter depending on where the last DPCM sample ended; hits were therefore measured both alone and after a kick, and averaged. Attack, decay and release times were measured on Sound Canvas VA too. For slow attacks (100 ms or more to half amplitude: pads, slow and synth strings) the whole envelope is fitted to the recording. Doubling the time to half amplitude, as for the others, made pad 94 (metallic) rise twice as long as it should and never fall back, so long notes ended about 12 dB too loud.

The one exception is very quiet notes: they play at the lowest of the 16 volume steps instead of falling silent.

Two things were set with GroovaScore (see below): every note starts with a 60 ms accent (twice as loud, less with a slow attack or on loud notes; not on the triangle), and each instrument has its own pulse width. All three widths stay in use: 1/2 for 15% of the time (square lead, flute, violin, harp), 1/4 for 26% (brass, saxophones, most guitars) and 1/8 for 58% (pianos, string ensembles, distortion guitar), which gives two different widths in an average song. Loudness was measured again with both in place: sustained and plucked instruments differ from Sound Canvas VA by 0.4 phons (standard deviation), 1.9 at most.

Velocity, volume and expression follow the GM curve, 40 log10(x/127) dB each, also as in Sound Canvas VA.

How much a part matters to the router is a separate number: the same GM curve plus one constant per instrument, saying how much louder it is than the average instrument at the same pitch. It does not depend on the note played. With loudness by key, a bass line lost its channel whenever it went down, only because low notes sound quieter.

## How it is measured

**GroovaScore** (the MusicJudge paper) is a neural model that rates music by ear, without a reference. Its instrumental version was chosen because it agrees with the listener's verdicts on earlier versions of this plugin: it prefers the better one in 64-70% of 130 songs. SongEval failed the same test. GroovaScore's licence allows only non-commercial research, so neither the model nor the script that runs it is in this repository.

Hundreds of variants were scored, all with the same model. What it showed:

- Helpful and used: the attack accent. The model likes it ever stronger: without it the score falls by 0.024, at 1.5 times by 0.012, and at 3.5 times it rises by 0.004. The listener found 2.5 times too much, so it is 2 times, which costs 0.002-0.003 on held-out songs.
- Pulse widths: 455 songs were scored with random widths for every instrument, 14 times each. The model prefers narrow pulses in high registers and 1/4 between keys 48 and 59; which instrument plays makes no difference to it. 1/8 for everything scores only about 0.005 higher, which is within the noise, so the widths were chosen for variety. The set beats the converter's widths and equals the previous, less varied one.
- Helpful but left out: repeating the melody on a second, slightly detuned pulse. It scores higher in 83% of songs, but a synthesizer should play the notes in the file and not add voices of its own. It also took channels from 2-3% of the notes.
- Arpeggios instead of missing chord notes did not help the router that decides as it plays. In the arrangement, limited to longer chords, they do.
- Detuning notes that share a tone helps (above).
- Useless or harmful: putting skipped notes on free channels, echo, vibrato, changing the duty during a note.
- Not to be trusted: a low-pass filter raises the score in 99% of songs, but it does the same to Sound Canvas VA itself, so this is a taste of the model and not a flaw of the plugin. Effects outside the chip are left out anyway.
- Preview: 500 ms scores 0.005 higher than 200 ms and has 7-12% fewer faults.
- Unison: the model likes two parts playing the same tone. Full points for it would raise the score by about 0.007, but the second channel is better spent on another note, so it gets 0.3.
- Tuning weights is nearly useless. CMA-ES and 16,000 clips with random weights on 403 songs gave at most 0.01.
- Asking about one part at a time works: 403 songs were scored with each part removed, boosted, limited to 1-3 voices or moved to another waveform (about 17,000 clips). The model wanted the left hand of piano songs removed. It turned out to dislike low parts on a pulse: the same part on the triangle scores 0.08 higher. This is where the bass rule comes from, and removing parts no longer helps.
- The number of voices in a chord hardly matters to the model.
- The model did not mind a missing bass line, or an echo played instead of the bass. Such errors were found by looking at what the channels play, so its score alone is not enough.

Result on 120 other songs, not used for tuning:

| Compared with | Songs where this version scores higher | Mean difference |
|---|---|---|
| the version before the bass rule (e7c8d03) | 59% | +0.026 +-0.008 |
| the previous router (bcdea2d) | 54% | +0.012 +-0.009 |

The model does not notice a melody note that is cut short: turning off the rule that protects it changes nothing in the score. That is why the lead melody is measured separately.

**Lead melody.** `faults` also reports, separately, how often the lead line breaks: a note cut short, a note missing between played ones, a change of waveform. These are plain counts, since one such break can ruin a song. The lead is the part whose top voice is most often the highest of the loud ones within 4 seconds either way, or the labelled track where a file has one. `faults --where` lists the times.

**`faults`** counts audible faults per minute in what the NES channels play: cut notes, lines that flicker, missing top or bottom notes, uneven chords, a triangle that is too loud. A fault weighs as much as its note is loud compared with everything else sounding at that moment, in sones. The kinds are not weighed against each other, because nobody has measured how much each one bothers a listener, so the total is only a warning light.

These tables are from before the arrangement and compare the two routers that decide as they play:

| Per minute | Previous router (bcdea2d) | `ScoreRouter` |
|---|---|---|
| Lead breaks, 62 ShinkoNetCavy songs | 0.7 | **0.5** |
| Lead breaks, 68 songs with a labelled melody | **0.4** | 0.5 |
| Lead breaks, 378 mixed songs | 1.4 | **1.2** |
| All faults, ShinkoNetCavy | **56.6** | 58.8 |
| All faults, songs with a labelled melody | **26.5** | 47.2 |
| All faults, mixed songs | **30.4** | 43.2 |

The total grew with the bass rule and the threshold: `faults` counts a bass on a foreign waveform and a part left out as errors, while the model prefers both.

`evaluate` guards against buying cleanliness with silence. It weighs notes by partial loudness and reports how much of the melody and bass survives in the same 508 songs:

| Router | Melody | Bass | Labelled melody (68 other songs) |
|---|---|---|---|
| **`ScoreRouter`** | **0.972** | **0.863** | **0.969** |
| previous router | 0.967 | 0.910 | 0.960 |
| converter rules, without song lookahead | 0.885 | 0.748 | 0.878 |
| oldest-note stealing | 0.845 | 0.807 | 0.858 |

"Converter rules" is the note priority from MidiToFamiTrackerConverter, not the whole converter: its channel assignment needs the complete song.

## Known limits

- **Uneven chords.** Of two neighbouring chords of a part, one often loses a note. This is the most common fault left.
- **500 ms latency** when a song is not analysed. foo_midi does not compensate for it, and its default "Never loop" stops at the last MIDI event, which cuts the final 500 ms. About half of 584 test songs would lose their last attack. Choose "Never loop. Use decay time" in foo_midi instead. Playing live from a keyboard is impractical.
- **No console filters** (90 Hz, 440 Hz, 14 kHz), by design. Only the 1 Hz high-pass from NitroNES stays: the NES mixer output is never negative, and this removes the DC offset.
- **No limiter.** At the default volume (50%) the loudest of 584 test songs peaked at 0.87 of full scale without the arrangement; with it, the loudest of 598 peaks at 0.79. Near 100% loud songs can clip.
- **Mono.** MIDI pan is ignored.
- **Some sound effects** are silent: fret noise, breath, SFX kits and most GS variations.
- Triangle and DPCM have no volume control, as on the real chip, so notes play there at full volume and long releases are cut short.
- Pulse and noise have 16 volume steps, so very quiet notes are louder than they should be.
- **GS variations** (bank select) play as the basic GM instrument, so their loudness and envelope can be off.

## Tests

- `ctest --test-dir build/release` after building `robustness_test`, `plugin_test` and `chip_test`. The first feeds random MIDI. The second loads the DLL as a host does and checks settings, delay and the window, which stays hidden; with a song and a file name it also saves a picture of the window. The third compares every channel with the NitroNES classes and needs that repository next to this one.
- `python tests/host_test.py <vsthost64.exe> <NesVrc6.dll> <render.exe> <song.mid>` plays a song through foo_midi's own plugin host and checks that the result equals `render`. With `HOST_TEST_SHOW=<picture>` it also opens the window in a second host process, as foo_midi does.

## Retuning

`tools/py` holds the scripts, each with usage in its header:

| Script | Purpose |
|---|---|
| `calibrate_programs.py`, `gen_tables.py` | measure envelopes of GM instruments on a VST synth, generate `ProgramTable.h` and `SampleData.h` |
| `measure_loudness.py`, `usage.py`, `gen_loudness.py` | measure instrument loudness on a VST synth, find the pitches each instrument usually plays, generate `LoudnessTable.h` |
| `compare_channels.py` | compare the balance between channels of real songs with Sound Canvas VA |
| `find_labels.py`, `make_lists.py` | find songs with a named melody track, split songs into training and test lists |
| `train_melody.py` | train melody detection of the previous router from `evaluate --dump` |
| `tune.py` | tune the previous router with `faults --serve` (not used for the current weights) |
| `roll.py` | draw what each channel plays |
| `audio_check.py` | compare with a soundfont render |

They need Python with numpy, scipy, matplotlib, mido, torch and mosqito, and BASS/BASSMIDI and `vsthost64.exe` from foo_midi. Never run more than one `vsthost64.exe` with Sound Canvas VA at a time: it fails with "Parameter File1 Read Error".

## Background

- D. Huron, [Tone and Voice](https://www.scilit.net/publications/94cabd5623d929e69eb16f5bd5ad72a0) and [Voice Leading](https://muse.jhu.edu/book/47915): voice leading derived from perception, dominance of the highest voice
- [Equivalent rectangular bandwidth](https://en.wikipedia.org/wiki/Equivalent_rectangular_bandwidth) and [auditory masking](https://en.wikipedia.org/wiki/Auditory_masking): basis of the loudness model
- Simonetta et al., [melody line identification](https://arxiv.org/abs/1906.10547): why "the highest note is the melody" is not enough
- Nakamura and Yoshii, [statistical piano reduction](https://arxiv.org/abs/1808.05006): reduction as a trade-off between fidelity and playability
