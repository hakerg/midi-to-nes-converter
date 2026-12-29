#pragma once
#include "midi/MidiState.h"
#include "music/DrumMap.h"
#include "music/Loudness.h"
#include "router/SongRouter.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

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
    struct Chord { // arpeggio: wszystkie nuty kanalu od najnizszej
        std::array<int8_t, 4> keys{};
        int size = 0, newest = 0; // newest: numer ostatniej nuty, rozroznia powtorzony akord
        bool operator==(const Chord&) const = default;
    } chord;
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

    SongRouter router;
    MidiState midi;
    std::optional<float> detune;     // centy; puste = z ArrangeParams
    dpcm::Detail detail;

    Arranger() { reset(); }

    void reset() {
        midi.reset();
        router.reset();
        notes.clear();
        voices = {};
        noiseHit = {};
        sampleHit = {};
        sampled.clear();
        held.clear();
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

    // Utwor ulozony na kanaly NES, osobno dla kazdego portu MIDI.
    struct Song {
        bool vrc6 = true; // false = tylko kanaly samego NES
        std::shared_ptr<const SongRouter::Song> plans;
        explicit Song(bool vrc6 = defaultArrange.vrc6 >= 0.5f) : vrc6(vrc6) {}
        explicit Song(const MidiFile& file, bool vrc6 = defaultArrange.vrc6 >= 0.5f) : vrc6(vrc6) {
            ArrangeParams params = defaultArrange;
            params.vrc6 = vrc6;
            SongRouter::Song list;
            for (const int port : file.ports.empty() ? std::set<int>{0} : file.ports) list.emplace_back(file, params, port);
            plans = std::make_shared<const SongRouter::Song>(std::move(list));
        }
    };
    void setSong(const Song& song) {
        if (router.vrc6 != song.vrc6) silence(); // nic nie moze zostac na kanalach, ktorych juz nie ma
        router.song = song.plans;
        router.vrc6 = song.vrc6;
        router.reset();
    }
    void setSong(const MidiFile& file) { setSong(Song(file)); }

    void silence() {
        notes.clear();
        voices = {};
        noiseHit.sound.reset();
        sampleHit.sound.reset();
        sampled.clear();
        held.clear();
        dirty = true;
    }

    // Jeden takt silnika: rozstrzyga nagromadzone zdarzenia i przelicza kanaly.
    void tick() {
        updateNotes();
        for (Note& n : notes)
            n.amplitude = amplitudeOf(n);
        if (dirty) {
            router.route(notes, time);
            dirty = false;
        }
        updateVoices();
        updateDrum(noiseHit);
        std::erase_if(sampled, [this](const DrumHit& s) { return s.over(time); });
        if (sampled.empty()) sampleHit.sound.reset();
        std::erase_if(held, [this](const DrumHit& s) { return s.over(time); });
        for (DrumHit& s : held) setAmplitude(s);
        if (noiseHit.sound) setAmplitude(noiseHit);
        time += step;
    }

    bool idle() const { return notes.empty() && !noiseHit.sound && !sampleHit.sound && held.empty(); }
    double now() const { return time; }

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

    // Co slychac na kanale szumu. Trwajacy dzwiek ustepuje uderzeniom i wraca, gdy ich ogon jest juz od niego cichszy.
    const DrumHit* noise() const {
        const DrumHit* best = noiseHit.sound ? &noiseHit : nullptr;
        if (best && time - best->start < HIT_ONSET) return best;
        for (const DrumHit& s : held)
            if (!s.sound->tone && (!best || s.level(time) > best->level(time))) best = &s;
        return best;
    }

private:
    static constexpr double HIT_ONSET = 0.05; // s; poczatek uderzenia slychac zawsze
    static constexpr float MIN_NOTE = 0.03f; // krotsze nuty nie daja wrazenia wysokosci
    static constexpr float SILENT_DB = -28.0f;
    static constexpr int EFFECT = -1; // Voice::noteId
    static constexpr float ACCENT = 1.0f;       // o ile glosniejszy jest sam poczatek nuty
    static constexpr float ACCENT_TIME = 0.06f; // s

    static bool isMelodic(const Program& p) { return p.wave == Wave::Pulse || p.wave == Wave::Triangle || p.wave == Wave::Saw; }

    // Partia prowadzaca gra najwezszym pulse, przez co odcina sie od tla. Pozostale maja wypelnienie swojego instrumentu.
    int dutyOf(const Note& n) const {
        return n.program->wave == Wave::Pulse && n.lead ? 1 : n.program->duty;
    }

    void noteOn(int ch, int key, int velocity) {
        MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        if (const auto sound = drums::soundOf(c, key)) {
            if (sound->held()) {
                std::erase_if(held, [=](const DrumHit& s) { return s.channel == ch && s.key == key; });
                held.push_back({.sound = sound, .channel = ch, .key = key, .velocity = velocity, .start = time, .gain = noiseGain(c, *sound)});
                setAmplitude(held.back());
                return;
            }
            hit(*sound, ch, key, velocity);
            if (const auto body = drums::bodyOf(c, *sound)) hit(*body, ch, key, velocity);
            return;
        }
        const Program& program = PROGRAM_TABLE[c.program];
        if (c.drums || drums::isXgEffect(c) || !isMelodic(program))
            return;
        const float glide = c.glideStart(key);
        // Ta sama nuta podwojona w jednej chwili zastepuje poprzednia, zanim router ja zobaczy.
        std::erase_if(notes, [ch, key](const Note& n) { return n.channel == ch && n.key == key && !n.decided; });
        for (Note& n : notes)
            if (n.channel == ch && n.key == key && n.sounding)
                release(n, true);
        if (notes.size() >= 128)
            return;
        Note n{.id = ++lastId, .channel = ch, .key = key, .velocity = velocity, .program = &program, .start = time};
        n.pitch = static_cast<float>(key) + c.pitchOffset();
        n.glide = glide;
        setLevel(n, c, midi.masterVolume);
        notes.push_back(n);
        dirty = true;
    }

    void releaseHeld(int ch) { // puszczone klawisze, ktorych nie trzyma pedal
        if (midi.channels[static_cast<size_t>(ch)].sustain) return;
        for (DrumHit& s : held)
            if (s.channel == ch && !s.keyDown) s.releasedAt = std::min(s.releasedAt, time);
    }

    void noteOff(int ch, int key) {
        for (DrumHit& s : held)
            if (s.channel == ch && s.key == key && (!midi.channels[static_cast<size_t>(ch)].drums || s.sound->decayFrames == drums::FOREVER))
                s.keyDown = false; // w perkusji puszczenie klawisza konczy tylko dzwieki bez konca
        releaseHeld(ch);
        for (Note& n : notes)
            if (n.channel == ch && n.key == key && n.keyDown)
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
            releaseHeld(ch);
            break;
        case 120:
            std::erase_if(notes, [ch](const Note& n) { return n.channel == ch; });
            if (noiseHit.channel == ch) noiseHit.sound.reset();
            std::erase_if(sampled, [ch](const DrumHit& s) { return s.channel == ch; });
            std::erase_if(held, [ch](const DrumHit& s) { return s.channel == ch; });
            dirty = true;
            break;
        case 123:
        case 124:
        case 125:
        case 126:
        case 127:
            for (DrumHit& s : held)
                if (s.channel == ch) s.keyDown = false;
            releaseHeld(ch);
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
    // Szum i DPCM: perkusja, a takze kotly czy orchestra hit na zwyklych kanalach.
    float hitGain(int velocity, const MidiChannel& c, float masterVolume) const { return router.drumGain() * midiGain(velocity, c, masterVolume); }
    void updateNotes() {
        for (Note& n : notes) {
            const MidiChannel& c = midi.channels[static_cast<size_t>(n.channel)];
            const float age = n.age(time);
            setLevel(n, c, midi.masterVolume);
            n.pitch = static_cast<float>(n.key) + c.pitchOffset();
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

    void updateVoices() {
        updateDetune();
        std::array<bool, MELODIC_VOICES> used{};
        for (const Note& n : notes) {
            if (n.voice < 0 || !arpeggioTurn(n))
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
            v.program = n.program;
            v.sounding = n.sounding;
            v.chord = chordOf(n);
            v.steady = static_cast<float>(n.key) + midi.channels[static_cast<size_t>(n.channel)].pitchOffset();
            v.glide = n.glide;
            v.vibrato = n.vibrato;
            v.duty = dutyOf(n);
            v.pitch = n.pitch + n.glide;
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
        for (const DrumHit& s : held) { // ptaki i telefon graja tylko na wolnym pulse
            if (!s.sound->tone) continue;
            for (const size_t i : {size_t{VRC_PULSE2}, size_t{VRC_PULSE1}, size_t{PULSE2}, size_t{PULSE1}}) {
                if (used[i] || (!router.vrc6 && i >= VRC_PULSE1)) continue;
                used[i] = true;
                const auto pitch = drums::tonePitch(s.sound->program, static_cast<float>(time - s.start), s.key);
                const float bend = midi.channels[static_cast<size_t>(s.channel)].pitchOffset();
                voices[i] = {};
                voices[i].noteId = EFFECT;
                voices[i].channel = s.channel;
                voices[i].pitch = pitch.value_or(100.0f) + bend;
                voices[i].amplitude = pitch ? s.level(time) : 0.0f;
                break;
            }
        }
    }

    // Ten sam dzwiek na kilku kanalach, takze w roznych oktawach: najglosniejszy stroi dokladnie, a kazdy cichszy jest coraz
    // bardziej odstrojony, wiec sie nie zlewaja ani nie znosza. Kolejnosc ustala sie od nowa, gdy jakas nuta wchodzi albo
    // znika; brzmiaca przestraja sie plynnie. Wysoko te same centy dudnia coraz szybciej, stad granica w Hz.
    // Kroki rejestru sa tam wieksze niz odstrojenie, wiec Synth przelacza dwa sasiednie.
    static constexpr float KEEP_TUNED = 2.0f; // dB przewagi, by rownie glosne dzwieki nie zamienialy sie co chwile
    static constexpr float RETUNE = 50.0f;    // centy na sekunde
    std::vector<int> tuned; // nuty, dla ktorych ustalono odstrojenie
    bool isTuned(const Note& n) const { return std::ranges::find(tuned, n.id) != tuned.end(); }
    static float loudnessNow(const Note& n) { // dB; trojkat gra zawsze na pelnej glosnosci
        return n.voice == TRIANGLE ? n.level + std::max(0.0f, n.excess) : n.level + n.envelope;
    }

    void updateDetune() {
        std::vector<int> playing;
        for (const Note& n : notes)
            if (n.voice >= 0) playing.push_back(n.id);
        if (playing != tuned) {
            std::vector<std::pair<float, Note*>> order;
            for (Note& n : notes)
                if (n.voice >= 0) order.emplace_back(-loudnessNow(n) - (isTuned(n) && n.detuneTo == 0.0f ? KEEP_TUNED : 0.0f), &n);
            std::ranges::stable_sort(order, {}, &std::pair<float, Note*>::first);
            for (size_t i = 0; i < order.size(); i++) chooseDetune(order, i);
            tuned = std::move(playing);
        }
        for (Note& n : notes) n.detune += std::clamp(n.detuneTo - n.detune, -RETUNE * DT, RETUNE * DT);
    }

    void chooseDetune(const std::vector<std::pair<float, Note*>>& order, size_t place) const {
        Note& n = *order[place].second;
        const float hz = 440.0f * std::exp2f((n.pitch - 69.0f) / 12.0f);
        const float most = detune.value_or(defaultArrange.detune);
        const float unit = std::min(most, std::max(defaultArrange.detuneMin, 1200.0f * std::log2f(1.0f + defaultArrange.detuneHz / hz)));
        n.detuneTo = 0.0f;
        for (const int step : {0, 1, -1, 2, -2}) {
            const float cents = static_cast<float>(step) * unit;
            bool taken = false;
            for (size_t o = 0; o < place; o++) { // glosniejsze juz wybraly
                const Note& m = *order[o].second;
                if (m.voice == n.voice) continue; // arpeggio
                const float apart = std::abs(m.pitch - n.pitch);
                const bool same = std::abs(std::remainder(apart, 12.0f)) < 0.3f;
                taken |= same && std::abs(m.detuneTo - cents) < 0.3f * std::max(0.5f, unit); // w innej oktawie granica daje inne centy
            }
            if (taken) continue;
            n.detuneTo = cents;
            break;
        }
        if (!isTuned(n)) n.detune = n.detuneTo; // nowa nuta od razu stroi, jak trzeba
    }

    // Nuty arpeggia dziela kanal: kazda gra przez jedna klatke NES (1/60 s).
    bool arpeggioTurn(const Note& n) const {
        int count = 0, place = 0;
        bool shared = false;
        for (const Note& o : notes)
            if (o.voice == n.voice) {
                shared |= o.arpeggio;
                place += o.pitch < n.pitch || (o.pitch == n.pitch && o.id < n.id);
                count++;
            }
        return !shared || static_cast<int>(time * 60.0 + 0.01) % count == place;
    }

    // Nuty, ktore dziela kanal z ta; puste, gdy gra sama.
    Voice::Chord chordOf(const Note& n) const {
        Voice::Chord c;
        bool shared = false;
        for (const Note& o : notes) {
            if (o.voice != n.voice || c.size >= static_cast<int>(c.keys.size())) continue;
            shared |= o.arpeggio;
            c.keys[static_cast<size_t>(c.size++)] = static_cast<int8_t>(o.key);
            c.newest = std::max(c.newest, o.id);
        }
        if (!shared || c.size < 2) return {};
        std::ranges::sort(c.keys.begin(), c.keys.begin() + c.size);
        return c;
    }

    // Krzywa GM, proporcje instrumentow i wysokosci z Sound Canvas VA, do tego obwiednia instrumentu.
    float amplitudeOf(const Note& n) const {
        // Bas na trojkacie nie gasnie: gra od ataku do puszczenia.
        const float envelope = n.voice == TRIANGLE ? 0.0f : n.envelope;
        if (envelope < SILENT_DB)
            return 0.0f;
        const MidiChannel& c = midi.channels[static_cast<size_t>(n.channel)];
        const Wave wave = n.voice == TRIANGLE ? Wave::Triangle : n.voice == SAW ? Wave::Saw : Wave::Pulse;
        const double held = n.releaseTime >= 0.0 ? std::min(time, n.releaseTime) : time; // puszczony klawisz przerywa narastanie
        const float accent = 1.0f + ACCENT * std::max(0.0f, 1.0f - n.age(time) / ACCENT_TIME);
        const float amplitude = router.gain() * midiGain(n.velocity, c, midi.masterVolume) * Program::attack(n.age(held) + DT, c.attackMs(n.program->attackMs)) * accent *
                                std::pow(10.0f, (envelope + loudness::gainDb(*n.program, wave, n.pitch, dutyOf(n))) / 20.0f);
        return std::min(amplitude, wave == Wave::Saw ? 1.4f : 1.0f); // pila ma zapas: 42 stopnie zamiast 30
    }

    static float noiseGain(const MidiChannel& c, const DrumSound& s) {
        float db = s.program >= 0 ? loudness::at(PROGRAM_GAIN[static_cast<size_t>(s.program)], static_cast<float>(s.key))
                         : s.key < 27 || s.key > 87 ? 0.0f : DRUM_GAIN[static_cast<size_t>(s.kit)][static_cast<size_t>(s.key - 27)] + s.trim;
        if (const int level = c.drumLevel[static_cast<size_t>(s.setupKey)]; level >= 0 && c.drums)
            db += loudness::gm(level) - (c.xg ? 0.0f : loudness::gm(drums::factoryLevel(s.key)));
        return std::pow(10.0f, db / 20.0f);
    }

    // Kanal szumu, jak nuty, przez caly czas slucha glosnosci kanalu MIDI. Uderzenie na DPCM ma ja z chwili, gdy sie zaczelo.
    void setAmplitude(DrumHit& s) const {
        s.amplitude = std::min(1.0f, hitGain(s.velocity, midi.channels[static_cast<size_t>(s.channel)], midi.masterVolume) * s.gain);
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
        const float amplitude = hitGain(velocity, c, midi.masterVolume), value = drumValue(sound, amplitude);
        if (slot.sound) {
            const float left = 1.0f - static_cast<float>(time - slot.start) / slot.sound->seconds();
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
        if (hit.sound && time - hit.start > hit.sound->seconds())
            hit.sound.reset();
    }

    std::vector<Note> notes;
    std::vector<DrumHit> sampled; // uderzenia, ktore brzmia na DPCM
    std::vector<DrumHit> held; // dzwieki kanalu szumu, ktore trwaja do puszczenia klawisza
    double time = 0.0;
    double step = 1.0 / TICK_RATE; // s, jeden takt
    float DT = 1.0f / TICK_RATE;
    int muteTicks = 2; // 8 ms
    int lastId = 0;
    bool dirty = false;
};
