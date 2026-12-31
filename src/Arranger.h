#pragma once
#include "chip/Timer.h"
#include "midi/MidiState.h"
#include "music/DrumMap.h"
#include "music/Loudness.h"
#include "router/Router.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <vector>

using SongFactsKey = std::pair<int, const Program*>; // kanal MIDI i instrument
struct SongFacts : std::map<SongFactsKey, PartFacts> { // puste: utworu nie znamy
    using Key = SongFactsKey;
    bool isMt32 = false;
};

// Co ma w danej chwili zagrac kanal NES.
struct Voice {
    int noteId = 0;
    int channel = -1;
    float pitch = 0.0f;   // MIDI
    float amplitude = 0;  // 0..1, 0 = cisza
    int duty = 3;         // skala VRC6
    int muteTicks = 0;    // krotka przerwa rozdzielajaca powtorzone dzwieki
    float detune = 0.0f;  // centy
    // Skad ta wysokosc; dla eksportu, ktory zapisuje nuty zamiast rejestrow.
    int key = 0;
    const Program* program = nullptr;
    bool sounding = true;   // klawisz albo pedal
    float steady = 0.0f, glide = 0.0f, vibrato = 0.0f; // `pitch` bez vibrato i portamento, ile brakuje portamento, glebokosc vibrato
};

struct DrumHit {
    std::optional<DrumSound> sound;
    int hitId = 0; // rosnie z kazdym uderzeniem
    int channel = -1, key = 0, velocity = 0;
    double start = 0.0;
    float amplitude = 0.0f;
    float value = 0.0f;
    float gain = 1.0f; // proporcja glosnosci z Sound Canvas VA

    bool keyDown = true;       // tylko dzwieki trwajace
    double releasedAt = 1e18;

    int frame(double now) const { return static_cast<int>((std::min(now, releasedAt) - start) * 60.0 + 0.01); }
    float envelope(double now) const { // kanal szumu
        const float after = now <= releasedAt ? 0.0f : static_cast<float>((now - releasedAt) * 60.0);
        return sound->envelope(frame(now)) * (after <= 0.0f ? 1.0f : std::max(0.0f, 1.0f - after / static_cast<float>(std::max(1, sound->releaseFrames))));
    }
    float peak() const { return amplitude * static_cast<float>(sound->peakVolume) / 15.0f; }
    float level(double now) const { return envelope(now) * peak(); }
    bool over(double now) const { return now - start > sound->seconds() || (now >= releasedAt && (now - releasedAt) * 60.0 >= sound->releaseFrames); }
};

// ============================================================================
// Zamienia strumien MIDI na stan kanalow NES. Nie wytwarza dzwieku.
// 240 taktow na sekunde zamiast 60: atak spoznia sie najwyzej o 4 ms, nie o 17. Ocena AI spada o 0,018, gdy nuty wchodza
// co 1/60 s; przy 120 Hz nie traci nic. Inny takt wybiera tylko eksport.
// ============================================================================
class Arranger {
public:
    static constexpr int TICK_RATE = 240;
    static constexpr float VIBRATO_HZ = 5.5f;
    static constexpr double CHORD = 0.0208; // s; tyle rozjezdzaja sie akordy, dalej sa juz osobne szybkie nuty

    Router router;
    MidiState midi;
    bool detune = true; // rozstraja ten sam dzwiek na kilku kanalach
    dpcm::Detail detail;
    SongFacts song;

    Arranger() { reset(); }

    void know(SongFacts facts) { // przed pierwszym zdarzeniem utworu
        song = std::move(facts);
        if (midi.songIsMt32 == song.isMt32) return; // zmiana ustawien w trakcie utworu nie gubi stanu kanalow
        midi.songIsMt32 = song.isMt32;
        midi.reset();
    }

    void reset() {
        midi.reset();
        notes.clear();
        voices = {};
        noiseHit = {};
        sampleHit = {};
        sampled.clear();
        time = 0.0;
        dirty = false;
    }

    void setTickRate(double hz) { DT = static_cast<float>(1.0 / hz), step = 1.0 / hz, muteTicks = std::max(1, static_cast<int>(std::lround(hz / 120.0))); }

    void midiMessage(uint8_t status, uint8_t d1, uint8_t d2) {
        const int ch = status & 0x0F;
        d1 &= 0x7F;
        d2 &= 0x7F;
        switch (status & 0xF0) {
        case 0x80: noteOff(ch, d1); break;
        case 0x90: d2 ? noteOn(ch, d1, d2) : noteOff(ch, d1); break;
        case 0xB0: controlChange(ch, d1, d2); break;
        case 0xC0: midi.setProgram(ch, d1); break;
        case 0xE0: midi.channels[static_cast<size_t>(ch)].bend = (d2 << 7 | d1) - 8192; break;
        default: break;
        }
    }

    void sysEx(std::span<const uint8_t> data) {
        if (midi.sysEx(data) == MidiState::SysEx::SystemReset)
            silence();
    }

    void setVrc6(bool on) {
        if (router.vrc6 != on) silence(); // nic nie moze zostac na kanalach, ktorych juz nie ma
        router.vrc6 = on;
    }

    void silence() {
        notes.clear();
        voices = {};
        noiseHit.sound.reset();
        sampleHit.sound.reset();
        sampled.clear();
        dirty = true;
    }

    // Jeden takt silnika: rozstrzyga nagromadzone zdarzenia i przelicza kanaly.
    void tick() {
        updateNotes();
        if (dirty) {
            router.route(notes, time);
            dirty = false;
        }
        for (Note& n : notes)
            n.amplitude = amplitudeOf(n);
        updateVoices();
        updateDrum(noiseHit);
        std::erase_if(sampled, [this](const DrumHit& s) { return s.over(time); });
        if (sampled.empty()) sampleHit.sound.reset();
        if (noiseHit.sound) setAmplitude(noiseHit);
        time += step;
    }

    bool idle() const { return notes.empty() && !noiseHit.sound && !sampleHit.sound; }
    double now() const { return time; }
    const std::vector<Note>& playing() const { return notes; }

    std::array<Voice, MELODIC_VOICES> voices;
    DrumHit noiseHit;
    DrumHit sampleHit; // najwazniejsze z ostatnich uderzen na DPCM; pozostale, takze te, ktore jeszcze brzmia, sa w `sampled`

    // Wszystko, co teraz slychac na DPCM. Nowe uderzenie zaczyna nowa probke, w ktorej sa tez ogony poprzednich.
    std::vector<dpcm::Layer> sampleMix() const {
        std::vector<dpcm::Layer> mix;
        const double now = time - step; // tick() przesunal juz zegar
        for (size_t i = 0; i < sampled.size(); i++) {
            const DrumHit& s = sampled[i];
            // Akord w kilku oktawach albo na kilku kanalach bywa ta sama probka o tej samej wysokosci. Kopie w fazie dodalyby sie do
            // dwa razy wiekszej glosnosci niz rozne dzwieki, wiec gra jedna, o ich wspolnej mocy.
            const auto copy = [&s](const DrumHit& o) { return o.sound->sample == s.sound->sample && o.sound->semitones == s.sound->semitones && o.start == s.start; };
            if (std::any_of(sampled.begin(), sampled.begin() + static_cast<std::ptrdiff_t>(i), copy)) continue;
            float power = 0.0f;
            for (const DrumHit& o : sampled) power += copy(o) ? o.amplitude * o.amplitude : 0.0f;
            const float amplitude = std::min(1.0f, std::sqrt(power));
            const auto rounded = [](double x, int unit) { return static_cast<int>(std::lround(x / unit)) * unit; };
            // Ciche uderzenia graja na najnizszym poziomie zamiast znikac, a milcza dopiero, gdy byloby to o wiele za glosno.
            if (amplitude < 0.01f) continue; // -40 dB
            // Kazda probka gra tylko tak cicho, zeby bylo ja slychac ponad szumem DPCM. Druga warstwa, ktora musialaby grac ciszej, milczy: uderzenie slychac na szumie.
            const int wanted = rounded(loudness::decibels(amplitude), detail.decibels), quietest = s.sound->sample->quietest;
            if (s.sound->trim < 0.0f && wanted < quietest) continue;
            const int decibels = std::max(wanted, quietest);
            const dpcm::Layer layer{s.sound->sample, static_cast<int>(std::lround(s.sound->semitones * 100.0f)), decibels,
                                    rounded(std::max(0.0, now - s.start) * 1000.0, detail.milliseconds)};
            if (now - s.start < step / 2 || layer.peak() >= detail.quietestTail) mix.push_back(layer);
        }
        if (detail.single && mix.size() > 1) mix = {*std::ranges::max_element(mix, {}, &dpcm::Layer::peak)};
        return mix;
    }

    const DrumHit* noise() const { return noiseHit.sound ? &noiseHit : nullptr; } // co slychac na kanale szumu

private:
    static constexpr float MIN_NOTE = 0.03f; // krotsze nuty nie daja wrazenia wysokosci
    static constexpr float TONES = 2.65f, DRUMS = 2.0f; // +8.5 i +6 dB; wszystko poza trojkatem, ktory nie ma regulacji i inaczej bylby za glosny
    static constexpr float SILENT_DB = -28.0f;
    static constexpr float DETUNE = 5.0f;     // centy; wedlug ucha, bo ocena AI nagradza dudnienie
    static constexpr float SETTLE = 15.0f, SETTLED = 12.0f; // dB na sekunde i dB: kazda trzymana nuta przycicha, bo niezmienna fala zaslania inne. Wedlug oceny AI
    static constexpr float ACCENT = 1.0f;       // o ile glosniejszy jest sam poczatek nuty
    static constexpr float ACCENT_TIME = 0.06f; // s

    static bool isMelodic(const Program& p) { return p.wave == Wave::Pulse || p.wave == Wave::Triangle || p.wave == Wave::Saw; }

    void noteOn(int ch, int key, int velocity) {
        MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        if (c.megaVoice >= 0) velocity = yamaha::velocityOf(static_cast<uint8_t>(c.megaVoice), key, velocity);
        if (velocity == 0) return;
        auto sound = drums::soundOf(c, key);
        if (sound && !sound->tone) {
            hit(*sound, ch, key, velocity);
            if (const auto body = drums::bodyOf(c, *sound)) hit(*body, ch, key, velocity);
            return;
        }
        const Program& program = PROGRAM_TABLE[sound ? static_cast<size_t>(sound->program) : c.program]; // ptaki i telefon to tez nuty
        if (!sound && (c.drums || drums::isXgEffect(c) || !isMelodic(program)))
            return;
        const float glide = sound ? 0.0f : c.glideStart(key);
        // Ta sama nuta podwojona w jednej chwili zastepuje poprzednia, zanim router ja zobaczy.
        std::erase_if(notes, [ch, key](const Note& n) { return n.channel == ch && n.key == key && !n.decided; });
        for (Note& n : notes)
            if (n.channel == ch && n.key == key && n.sounding)
                release(n, true);
        if (notes.size() >= 128)
            return;
        Note n{.id = ++lastId, .channel = ch, .key = key, .velocity = velocity, .program = &program, .start = time, .effect = std::move(sound)};
        n.pitch = static_cast<float>(key) + c.pitchOffset();
        n.glide = glide;
        if (const auto part = song.find({ch, &program}); part != song.end() && !n.effect) n.part = part->second;
        setLevel(n, c, midi.masterVolume);
        notes.push_back(n);
        dirty = true;
    }

    void releaseNoise(int ch) { // klawisz puszczony i pedal go nie trzyma; zwykle uderzenia wybrzmiewaja same
        if (noiseHit.sound && noiseHit.sound->held() && noiseHit.channel == ch && !noiseHit.keyDown && !midi.channels[static_cast<size_t>(ch)].sustain)
            noiseHit.releasedAt = std::min(noiseHit.releasedAt, time);
    }
    // W perkusji puszczenie klawisza konczy tylko dzwieki bez konca.
    bool endsWithKey(int ch, const DrumSound& s) const { return !midi.channels[static_cast<size_t>(ch)].drums || s.decayFrames == drums::FOREVER; }

    void noteOff(int ch, int key) {
        if (noiseHit.sound && noiseHit.channel == ch && noiseHit.key == key && endsWithKey(ch, *noiseHit.sound)) noiseHit.keyDown = false;
        releaseNoise(ch);
        for (Note& n : notes)
            if (n.channel == ch && n.key == key && n.keyDown && (!n.effect || endsWithKey(ch, *n.effect)))
                release(n, false);
    }

    void release(Note& n, bool force) {
        n.keyDown = false;
        if (!n.sounding || (!force && midi.channels[static_cast<size_t>(n.channel)].sustain))
            return;
        n.sounding = false;
        n.releaseTime = force ? time : std::max(time, n.start + MIN_NOTE);
        dirty = true;
    }

    void controlChange(int ch, uint8_t number, uint8_t value) {
        midi.controlChange(ch, number, value);
        switch (number) {
        case 64:
        case 121:
            if (!midi.channels[static_cast<size_t>(ch)].sustain)
                for (Note& n : notes)
                    if (n.channel == ch && !n.keyDown)
                        release(n, false);
            releaseNoise(ch);
            break;
        case 120:
            std::erase_if(notes, [ch](const Note& n) { return n.channel == ch; });
            if (noiseHit.channel == ch) noiseHit.sound.reset();
            std::erase_if(sampled, [ch](const DrumHit& s) { return s.channel == ch; });
            dirty = true;
            break;
        case 123:
        case 124:
        case 125:
        case 126:
        case 127:
            if (noiseHit.channel == ch) noiseHit.keyDown = false;
            releaseNoise(ch);
            for (Note& n : notes)
                if (n.channel == ch)
                    release(n, false);
            break;
        default: break;
        }
    }

    static void setLevel(Note& n, const MidiChannel& c, float masterVolume) {
        const float midi = loudness::midiDb(n.velocity, c, masterVolume);
        n.level = midi + loudness::importance(*n.program);
        n.excess = loudness::triangleExcess(*n.program, static_cast<float>(n.key), midi);
    }
    // Krzywa GM: kwadrat velocity, volume i expression, tak samo jak w Sound Canvas VA.
    static float midiGain(int velocity, const MidiChannel& c, float masterVolume) {
        const float x = static_cast<float>(velocity) / 100.0f * static_cast<float>(c.volume) / 100.0f * static_cast<float>(c.expression) / 127.0f * masterVolume;
        return loudness::REFERENCE * x * x;
    }
    void updateNotes() {
        for (Note& n : notes) {
            const MidiChannel& c = midi.channels[static_cast<size_t>(n.channel)];
            const float age = n.age(time);
            setLevel(n, c, midi.masterVolume);
            n.pitch = n.steady = static_cast<float>(n.key) + c.pitchOffset();
            if (n.effect) {
                playEffect(n, c);
                continue;
            }
            if (n.glide != 0.0f)
                n.glide = std::copysign(std::max(0.0f, std::abs(n.glide) - c.glideRate() * DT), n.glide);
            n.vibrato = 0.5f * static_cast<float>(c.modulation) / 127.0f; // GM2: 50 centow przy pelnej modulacji
            if (c.modulation > 0)
                n.pitch += n.vibrato * std::sin(6.2832f * VIBRATO_HZ * age);
            n.envelope = n.program->envelopeDb(age, n.key);
            if (n.releaseTime >= 0.0 && time > n.releaseTime)
                n.envelope -= midi.channels[static_cast<size_t>(n.channel)].releaseRate(n.program->releaseRate) * static_cast<float>(time - n.releaseTime);
        }
        const auto before = notes.size();
        std::erase_if(notes, [this](const Note& n) {
            if (n.sounding)
                return n.envelope < -50.0f;
            return n.releaseTime <= time && (n.voice < 0 ? n.decided : n.voice == TRIANGLE || n.envelope < SILENT_DB);
        });
        if (notes.size() != before)
            dirty = true;
    }

    // Przerwa miedzy cwierknieciami milczy, ale kanal zostaje.
    void playEffect(Note& n, const MidiChannel& c) const {
        const float age = n.age(time), after = n.releaseTime >= 0.0 ? static_cast<float>(time - n.releaseTime) * 60.0f : 0.0f;
        const auto tone = drums::tonePitch(*n.effect, age);
        const float envelope = n.effect->envelope(static_cast<int>(age * 60.0f + 0.01f)) * (after <= 0.0f ? 1.0f : 1.0f - after / static_cast<float>(std::max(1, n.effect->releaseFrames)));
        n.envelope = age > n.effect->seconds() ? -100.0f : tone && envelope > 0.01f ? loudness::decibels(envelope) : -40.0f;
        if (tone) n.pitch = *tone + c.pitchOffset();
    }

    void updateVoices() {
        updateDetune();
        std::array<bool, MELODIC_VOICES> used{};
        for (const Note& n : notes) {
            if (n.voice < 0)
                continue;
            Voice& v = voices[static_cast<size_t>(n.voice)];
            used[static_cast<size_t>(n.voice)] = true;
            const float amplitude = n.amplitude;
            if (v.noteId != n.id) {
                v.muteTicks = v.amplitude > 0.0f && n.glide == 0.0f && std::abs(v.pitch - n.pitch) < 0.5f ? muteTicks : 0;
                v.noteId = n.id;
                v.channel = n.channel;
            }
            v.key = n.key;
            v.program = n.effect ? nullptr : n.program;
            v.sounding = n.sounding;
            v.steady = n.steady;
            v.glide = n.glide;
            v.vibrato = n.vibrato;
            v.duty = n.width;
            v.pitch = n.pitch + n.glide;
            if (!n.effect) v.pitch += static_cast<float>(n.shift), v.steady += static_cast<float>(n.shift), v.key += n.shift;
            v.detune = n.detune;
            v.amplitude = v.muteTicks > 0 ? 0.0f : amplitude;
            v.muteTicks = std::max(0, v.muteTicks - 1);
        }
        for (size_t i = 0; i < used.size(); i++) {
            if (!used[i]) {
                voices[i].noteId = 0;
                voices[i].amplitude = 0.0f;
            }
        }
    }

    // Ten sam dzwiek na kilku kanalach, takze w roznych oktawach: najglosniejszy gra na najblizszym okresie timera, drugi po drugiej
    // stronie wlasciwej wysokosci (gdy tamten wypada za nisko, to wyzej), a trzeci znow po tej samej. Tak najmniejsze odstrojenie
    // wystarcza, zeby sie nie zlewaly ani nie znosily. Ustala sie to od nowa, gdy nuta wchodzi, znika albo zmienia
    // wysokosc inaczej niz przez vibrato i portamento; brzmiaca przestraja sie plynnie.
    static constexpr float KEEP_TUNED = 2.0f; // dB przewagi, by rownie glosne dzwieki nie zamienialy sie co chwile
    static constexpr float RETUNE = 50.0f;    // centy na sekunde
    std::vector<std::pair<int, float>> tuned; // nuty, dla ktorych ustalono odstrojenie, i ich wysokosci
    bool isTuned(const Note& n) const { return std::ranges::find(tuned, n.id, &std::pair<int, float>::first) != tuned.end(); }
    static float loudnessNow(const Note& n) { // dB; trojkat gra zawsze na pelnej glosnosci
        return n.voice == TRIANGLE ? n.level + std::max(0.0f, n.excess) : n.level + n.envelope;
    }

    void updateDetune() {
        std::vector<std::pair<int, float>> playing;
        for (const Note& n : notes)
            if (n.voice >= 0 && !n.effect) playing.emplace_back(n.id, n.steady);
        if (playing != tuned) {
            std::vector<std::pair<float, Note*>> order;
            for (Note& n : notes)
                if (n.voice >= 0 && !n.effect) order.emplace_back(-loudnessNow(n) - (isTuned(n) && n.detuneSide == 0 ? KEEP_TUNED : 0.0f), &n);
            std::ranges::stable_sort(order, {}, &std::pair<float, Note*>::first);
            for (size_t i = 0; i < order.size(); i++) chooseDetune(order, i);
            tuned = std::move(playing);
        }
        for (Note& n : notes) n.detune += std::clamp(n.detuneTo - n.detune, -RETUNE * DT, RETUNE * DT);
    }

    void chooseDetune(const std::vector<std::pair<float, Note*>>& order, size_t place) const {
        Note& n = *order[place].second;
        const auto sameTone = [&](int side) -> const Note* { // glosniejsze juz wybraly
            for (size_t i = 0; i < place; i++)
                if (const Note& o = *order[i].second; o.detuneSide == side && std::abs(std::remainder(o.steady - n.steady, 12.0f)) < 0.3f) return &o;
            return nullptr;
        };
        const Note* leader = sameTone(0);
        const int other = leader && !timer::isFlat(static_cast<size_t>(leader->voice), leader->steady + static_cast<float>(leader->shift)) ? -1 : 1;
        n.detuneSide = !leader ? 0 : !sameTone(other) ? other : !sameTone(-other) ? -other : 0;
        n.detuneTo = static_cast<float>(n.detuneSide) * (detune ? DETUNE : 0.0f);
        if (!isTuned(n)) n.detune = n.detuneTo; // nowa nuta od razu stroi, jak trzeba
    }

    // Krzywa GM, proporcje instrumentow i wysokosci z Sound Canvas VA, do tego obwiednia instrumentu.
    float amplitudeOf(const Note& n) const {
        // Bas na trojkacie nie gasnie: gra od ataku do puszczenia.
        const float envelope = n.voice == TRIANGLE ? 0.0f : n.envelope;
        if (envelope < SILENT_DB)
            return 0.0f;
        const MidiChannel& c = midi.channels[static_cast<size_t>(n.channel)];
        if (n.effect) return std::min(1.0f, DRUMS * midiGain(n.velocity, c, midi.masterVolume) * noiseGain(c, *n.effect) * std::pow(10.0f, envelope / 20.0f));
        const Wave wave = n.voice == TRIANGLE ? Wave::Triangle : n.voice == SAW ? Wave::Saw : Wave::Pulse;
        const double held = n.releaseTime >= 0.0 ? std::min(time, n.releaseTime) : time; // puszczony klawisz przerywa narastanie
        const float accent = 1.0f + ACCENT * std::max(0.0f, 1.0f - n.age(time) / ACCENT_TIME);
        const float attackMs = c.attackMs(n.program->attackMs);
        const float settled = std::clamp(SETTLE * (n.age(time) - Program::attackTime(attackMs)), 0.0f, SETTLED); // dopiero od pelnej glosnosci, inaczej pady by do niej nie doszly
        const float amplitude = TONES * midiGain(n.velocity, c, midi.masterVolume) * Program::attack(n.age(held) + DT, attackMs) * accent *
                                std::pow(10.0f, (envelope - settled + loudness::gainDb(*n.program, wave, n.pitch, n.width, static_cast<float>(n.shift))) / 20.0f);
        return std::min(amplitude, wave == Wave::Saw ? 1.4f : 1.0f); // pila ma zapas: 42 stopnie zamiast 30
    }

    static float noiseGain(const MidiChannel& c, const DrumSound& s) {
        float db = s.program >= 0 ? loudness::at(PROGRAM_GAIN[static_cast<size_t>(s.program)], static_cast<float>(s.key))
                         : s.key < 27 || s.key > 87 ? 0.0f : DRUM_GAIN[static_cast<size_t>(s.kit)][static_cast<size_t>(s.key - 27)] + s.trim;
        db += drums::louder(s);
        if (const int level = c.drumLevel[static_cast<size_t>(s.setupKey)]; level >= 0 && c.drums)
            db += loudness::gm(level) - (c.xg ? 0.0f : loudness::gm(drums::factoryLevel(s.key)));
        return std::pow(10.0f, db / 20.0f);
    }

    // Kanal szumu, jak nuty, przez caly czas slucha glosnosci kanalu MIDI. Uderzenie na DPCM ma ja z chwili, gdy sie zaczelo.
    void setAmplitude(DrumHit& s) const {
        s.amplitude = std::min(1.0f, DRUMS * midiGain(s.velocity, midi.channels[static_cast<size_t>(s.channel)], midi.masterVolume) * s.gain);
    }

    static float drumValue(const DrumSound& sound, float amplitude) { return sound.weight * (0.4f + 0.6f * std::min(1.0f, amplitude)); }

    void hitSample(const DrumSound& sound, int ch, int key, int velocity) {
        const MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        DrumHit h{.sound = sound, .hitId = sampleHit.hitId + 1, .channel = ch, .key = key, .velocity = velocity, .start = time, .gain = noiseGain(c, sound)};
        setAmplitude(h);
        h.value = drumValue(sound, h.amplitude);
        std::erase_if(sampled, [&](const DrumHit& s) { return s.channel == ch && s.key == key; }); // ten sam beben uderzony znowu
        sampled.push_back(h);
        if (sampleHit.sound && sampleHit.start == time && sampleHit.value > h.value) sampleHit.hitId++;
        else sampleHit = h;
    }

    void hit(const DrumSound& sound, int ch, int key, int velocity) {
        if (sound.usesSample()) return hitSample(sound, ch, key, velocity);
        DrumHit& slot = noiseHit;
        const MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        const float amplitude = DRUMS * midiGain(velocity, c, midi.masterVolume), value = drumValue(sound, amplitude);
        if (slot.sound) {
            const float left = time >= slot.releasedAt ? 0.0f : 1.0f - static_cast<float>(time - slot.start) / slot.sound->seconds();
            const bool sameHit = slot.channel == ch && slot.key == key && time - slot.start > 0.02;
            // Slychac poczatki uderzen, nie ich ogony: rownie wazny dzwiek zawsze przerywa trwajacy, chyba ze graja razem.
            const bool equal = time - slot.start > CHORD && sound.weight >= slot.sound->weight;
            if (!sameHit && !equal && !(slot.channel == ch && drums::sameHat(key, slot.key)) && value < slot.value * std::max(0.0f, left))
                return;
        }
        slot = {.sound = sound, .hitId = slot.hitId + 1, .channel = ch, .key = key, .velocity = velocity, .start = time,
                .amplitude = std::min(1.0f, amplitude), .value = value, .gain = noiseGain(c, sound)};
        setAmplitude(slot);
    }

    void updateDrum(DrumHit& hit) {
        if (hit.sound && hit.over(time))
            hit.sound.reset();
    }

    std::vector<Note> notes;
    std::vector<DrumHit> sampled; // uderzenia, ktore brzmia na DPCM
    double time = 0.0;
    double step = 1.0 / TICK_RATE; // s, jeden takt
    float DT = 1.0f / TICK_RATE;
    int muteTicks = 2; // 8 ms
    int lastId = 0;
    bool dirty = false;
};
