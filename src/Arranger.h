#pragma once
#include "midi/LeadParts.h"
#include "midi/MidiState.h"
#include "music/DrumMap.h"
#include "music/Loudness.h"
#include "router/ChannelAnalyzer.h"
#include "router/NoteRouter.h"
#include "router/SongRouter.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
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
};

struct DrumHit {
    std::optional<DrumSound> sound;
    int hitId = 0; // rosnie z kazdym uderzeniem
    int channel = -1, key = 0, velocity = 0;
    double start = 0.0;
    float amplitude = 0.0f;
    float value = 0.0f;
    int program = 0;
    float gain = 1.0f; // proporcja glosnosci z Sound Canvas VA

    bool keyDown = true;       // tylko dzwieki trwajace
    double releasedAt = 1e18;

    int frame(double now) const { return static_cast<int>((std::min(now, releasedAt) - start) * 60.0); }
    float envelope(double now) const { // kanal szumu
        const float after = now <= releasedAt ? 0.0f : static_cast<float>((now - releasedAt) * 60.0);
        return sound->envelope(frame(now)) * (after <= 0.0f ? 1.0f : std::max(0.0f, 1.0f - after / static_cast<float>(std::max(1, sound->releaseFrames))));
    }
    float peak() const { return amplitude * static_cast<float>(sound->peakVolume) / 15.0f; }
    float level(double now) const { return envelope(now) * peak(); }
    bool over(double now) const { return now - start > sound->seconds() || (now >= releasedAt && (now - releasedAt) * 60.0 >= sound->releaseFrames); }
};

// ============================================================================
// Zamienia strumien MIDI na stan kanalow NES. Nie wytwarza dzwieku, dzieki czemu ten sam kod
// dziala w pluginie i w narzedziach strojacych, ktore odtwarzaja korpus bez syntezy.
// Nuty akordu rzadko przychodza w tej samej chwili, wiec kazde zdarzenie jest najpierw zapowiadane
// (announce), a `lookahead` taktow pozniej wykonywane (midiMessage). Dzieki temu juz pierwsza nuta akordu
// jest oceniana na tle calego akordu, a router wie, co zaraz wejdzie i ktore nuty sa krotkie.
// Opoznienie jest stale, wiec rytm sie nie zmienia.
// 240 Hz zamiast 60: przydzial jest rownie dobry, a atak spoznia sie najwyzej o 4 ms, nie o 17.
// ============================================================================
template <class Router> class BasicArranger {
public:
    static constexpr int TICK_RATE = 240;
    static constexpr float DT = 1.0f / TICK_RATE;
    static constexpr int LOOKAHEAD_TICKS = Router::LOOKAHEAD_TICKS; // domyslne opoznienie
    static constexpr double CHORD = 5.0 / TICK_RATE; // 21 ms: tyle rozjezdzaja sie akordy, dalej sa juz osobne szybkie nuty

    Router router;
    ChannelAnalyzer analyzer;
    MidiState midi;
    int lookahead = LOOKAHEAD_TICKS; // o tyle taktow zapowiedz wyprzedza wykonanie
    std::optional<float> detune;     // centy; puste = z ArrangeParams
    std::set<int> leads; // partie prowadzace (LeadParts.h), jesli caly utwor jest znany z gory
    bool vrc6 = defaultArrange.vrc6 >= 0.5f; // ustawia setSong

    BasicArranger() { reset(); }

    void reset() {
        midi.reset();
        ahead.reset();
        upcoming.clear();
        announced.clear();
        upcomingDrums.clear();
        analyzer.reset();
        router.reset();
        notes.clear();
        voices = {};
        noiseHit = {};
        sampleHit = {};
        held.clear();
        for (int ch = 0; ch < 16; ch++)
            analyzer.setProgram(ch, 0);
        time = 0.0;
        dirty = false;
    }

    // Zapowiada zdarzenie, ktore zostanie wykonane w chwili `start` (w czasie now()).
    void announce(uint8_t status, uint8_t d1, uint8_t d2, double start) {
        const int ch = status & 0x0F;
        const MidiChannel& c = ahead.channels[static_cast<size_t>(ch)];
        d1 &= 0x7F;
        d2 &= 0x7F;
        if constexpr (requires { router.hear(status, d1, d2, start); }) router.hear(status, d1, d2, start);
        switch (status & 0xF0) {
        case 0x80: announceOff(ch, d1, start); break;
        case 0x90:
            if (!d2)
                announceOff(ch, d1, start);
            else if (const auto sound = drumFor(c, d1)) {
                if (!sound->held()) upcomingDrums.push_back({sound->usesSample(), ch, d1, start, drumValue(*sound, midiGain(d2, c, ahead.masterVolume))});
            }
            else if (const Program& program = PROGRAM_TABLE[c.program]; !c.drums && isMelodic(program)) {
                Note n{.channel = ch, .key = d1, .velocity = d2, .program = &program, .start = start};
                n.pitch = static_cast<float>(d1) + c.pitchOffset();
                setLevel(n, c, ahead.masterVolume);
                upcoming.push_back(n);
                std::erase_if(announced, [&](const Note& o) { return o.channel == ch && o.key == d1; });
                announced.push_back(n);
                analyzer.noteOn(n, announced);
            }
            break;
        case 0xB0:
            ahead.controlChange(ch, d1, d2);
            if (d1 == 1)
                analyzer.expressive(ch, start);
            else if (d1 == 120 || d1 >= 123)
                std::erase_if(announced, [ch](const Note& n) { return n.channel == ch; });
            break;
        case 0xC0:
            ahead.setProgram(ch, d1);
            analyzer.setProgram(ch, d1);
            analyzer.programChanged(ch);
            break;
        case 0xE0:
            ahead.channels[static_cast<size_t>(ch)].bend = (d2 << 7 | d1) - 8192;
            analyzer.expressive(ch, start);
            break;
        default: break;
        }
    }
    void announce(std::span<const uint8_t> sysex) {
        if constexpr (requires { router.hear(sysex, time); }) router.hear(sysex, time + lookahead * DT);
        if (ahead.sysEx(sysex) == MidiState::SysEx::SystemReset)
            announced.clear();
    }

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

    // Caly utwor znany z gory: partie prowadzace i aranzacja na kanaly NES.
    struct Song {
        bool vrc6 = defaultArrange.vrc6 >= 0.5f; // false = tylko kanaly samego NES
        std::set<int> leads;
        std::shared_ptr<const Arrangement> arrangement;
        explicit Song(bool vrc6 = defaultArrange.vrc6 >= 0.5f) : vrc6(vrc6) {}
        explicit Song(const MidiFile& file, bool vrc6 = defaultArrange.vrc6 >= 0.5f) : vrc6(vrc6) {
            if (defaultArrange.plan < 0.0f) return; // jak bez sciezki
            leads = leadparts::find(file);
            // Kazdy port gra osobna instancja wtyczki, ktora slyszy tylko swoje nuty: wspolny uklad by do nich nie pasowal.
            if (defaultArrange.plan >= 0.5f && file.ports.size() < 2) {
                ArrangeParams params = defaultArrange;
                params.vrc6 = vrc6;
                arrangement = std::make_shared<const Arrangement>(file, params);
            }
        }
    };
    void setSong(const Song& song) {
        leads = song.leads;
        if constexpr (requires { router.song; router.vrc6; }) {
            router.song = song.arrangement;
            if (router.vrc6 != song.vrc6) {
                router.vrc6 = song.vrc6;
                silence(); // nic nie moze zostac na kanalach, ktorych juz nie ma
                router.reset();
            }
        }
        vrc6 = song.vrc6;
    }
    void setSong(const MidiFile& file) { setSong(Song(file)); }

    void silence() {
        notes.clear();
        voices = {};
        noiseHit.sound.reset();
        sampleHit.sound.reset();
        held.clear();
        dirty = true;
    }

    // Jeden takt silnika: rozstrzyga nagromadzone zdarzenia i przelicza kanaly.
    void tick() {
        std::erase_if(upcoming, [this](const Note& n) { return n.start < time + 0.5 * DT; });
        std::erase_if(upcomingDrums, [this](const UpcomingDrum& d) { return d.start < time + 0.5 * DT; });
        updateNotes();
        for (Note& n : notes)
            n.amplitude = amplitudeOf(n);
        if (++sinceAnalysis >= ANALYSIS_TICKS) {
            analyzer.update(announced, time + lookahead * DT, DT * ANALYSIS_TICKS);
            sinceAnalysis = 0;
        }
        if (dirty || ++sinceRoute >= REROUTE_TICKS) {
            route();
            dirty = false;
            sinceRoute = 0;
        }
        updateVoices();
        updateDrum(noiseHit);
        updateDrum(sampleHit);
        std::erase_if(held, [this](const DrumHit& s) { return s.over(time); });
        for (DrumHit& s : held) setAmplitude(s);
        if (noiseHit.sound) setAmplitude(noiseHit);
        time += DT;
    }

    bool idle() const { return notes.empty() && !noiseHit.sound && !sampleHit.sound && held.empty(); }
    double now() const { return time; }
    const std::vector<Note>& activeNotes() const { return notes; }

    std::array<Voice, MELODIC_VOICES> voices;
    DrumHit noiseHit, sampleHit;

    // Co slychac na kanale szumu. Trwajacy dzwiek ustepuje uderzeniom i wraca, gdy ich ogon jest juz od niego cichszy.
    const DrumHit* noise() const {
        const DrumHit* best = noiseHit.sound ? &noiseHit : nullptr;
        if (best && time - best->start < HIT_ONSET) return best;
        for (const DrumHit& s : held)
            if (!s.sound->tone && (!best || s.level(time) > best->level(time))) best = &s;
        return best;
    }

private:
    static constexpr int REROUTE_TICKS = 12; // 50 ms: zanikanie zmienia waznosc nut takze bez zdarzen
    static constexpr int ANALYSIS_TICKS = 8;
    static constexpr double HIT_ONSET = 0.05; // s; poczatek uderzenia slychac zawsze
    static constexpr float MIN_NOTE = 0.03f; // krotsze nuty nie daja wrazenia wysokosci
    static constexpr float SILENT_DB = -28.0f;
    static constexpr int EFFECT = -1; // Voice::noteId
    static constexpr float ACCENT = 1.0f;       // o ile glosniejszy jest sam poczatek nuty
    static constexpr float ACCENT_TIME = 0.06f; // s
    static constexpr float REFERENCE = 0.62f; // amplituda nuty o velocity i volume 100, przy niej mierzono LoudnessTable.h

    struct UpcomingDrum {
        bool sample;
        int channel, key;
        double start;
        float value;
    };

    // Efekty GM (od 119) maja w bankach GS odmiany. Morze, helikopter i strzal to takze deszcz, wiatr, odrzutowiec czy wybuch, wiec
    // szum do nich pasuje, ale telefon to tez drzwi i skrecze, a oklaski smiech. Banki od 64, np. 99 w Roland SD-90, to inne instrumenty.
    static bool isEffect(const MidiChannel& c) {
        const bool noisy = c.program == 119 || c.program == 122 || c.program == 125 || c.program == 127;
        return c.bankMsb == 0 || c.bankMsb == 121 || (noisy && c.bankMsb < 64);
    }
    static std::optional<DrumSound> drumFor(const MidiChannel& c, int key) {
        if (!c.drums && c.program >= 119 && !isEffect(c)) return {};
        return c.drums ? drums::fromKit(c.program, key) : drums::fromProgram(c.program, key);
    }
    static bool isMelodic(const Program& p) { return p.wave == Wave::Pulse || p.wave == Wave::Triangle || p.wave == Wave::Saw; }

    // Partia prowadzaca gra najwezszym pulse, przez co odcina sie od tla. Pozostale maja wypelnienie swojego instrumentu.
    int dutyOf(const Note& n) const {
        if (n.duty >= 0) return n.duty;
        return n.program->wave == Wave::Pulse && leads.contains(leadparts::partOf(n.channel, *n.program)) ? 1 : n.program->duty;
    }

    void markKeyUp(int ch, int key, double start) {
        for (auto* list : {&upcoming, &notes})
            for (Note& n : *list)
                if (n.channel == ch && n.key == key && n.keyDown && n.start < start && n.keyUpAt > 1e8) n.keyUpAt = start;
    }
    void announceOff(int ch, int key, double start) {
        const auto same = [ch, key](const Note& n) { return n.channel == ch && n.key == key; };
        std::erase_if(announced, same);
        markKeyUp(ch, key, start);
        if (ahead.channels[static_cast<size_t>(ch)].sustain)
            return;
        bool waiting = false;
        for (Note& n : upcoming)
            if (same(n)) {
                n.endsAt = std::min(n.endsAt, start);
                waiting = true;
            }
        if (!waiting)
            for (Note& n : notes)
                if (same(n))
                    n.endsAt = std::min(n.endsAt, start);
    }

    void route() {
        for (Note& n : notes)
            n.ending = n.endsAt <= time + CHORD;
        preview.chord.clear();
        preview.later.clear();
        preview.horizon = time + lookahead * DT;
        for (Note& n : upcoming) {
            const MidiChannel& c = ahead.channels[static_cast<size_t>(n.channel)];
            setLevel(n, c, ahead.masterVolume);
            n.pitch = static_cast<float>(n.key) + c.pitchOffset();
            (n.start <= time + CHORD ? preview.chord : preview.later).push_back(n);
        }
        router.route(notes, preview, analyzer, time);
    }

    void noteOn(int ch, int key, int velocity) {
        MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        if (const auto sound = drumFor(c, key)) {
            if (sound->held()) {
                std::erase_if(held, [=](const DrumHit& s) { return s.channel == ch && s.key == key; });
                held.push_back({.sound = sound, .channel = ch, .key = key, .velocity = velocity, .start = time, .program = c.program, .gain = noiseGain(c, key)});
                setAmplitude(held.back());
                return;
            }
            const bool played = hit(*sound, ch, key, velocity);
            if (c.drums && (!played || drums::alwaysHasBody(c.program)))
                if (const auto body = drums::snareBody(c.program, key); body && !sampleContested(key))
                    hit(*body, ch, key, velocity);
            return;
        }
        const Program& program = PROGRAM_TABLE[c.program];
        if (c.drums || !isMelodic(program))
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
        for (const Note& u : upcoming)
            if (u.channel == ch && u.key == key && std::abs(u.start - time) < DT)
                n.endsAt = u.endsAt, n.keyUpAt = u.keyUpAt;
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
            if (s.channel == ch && s.key == key) s.keyDown = false;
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
            if (sampleHit.channel == ch) sampleHit.sound.reset();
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
        const float midi = midiLevel(n.velocity, c, masterVolume);
        n.level = midi + loudness::importance(*n.program);
        n.excess = loudness::triangleExcess(*n.program, static_cast<float>(n.key), midi);
    }
    // Krzywa GM: kwadrat velocity, volume i expression, tak samo jak w Sound Canvas VA.
    static float midiGain(int velocity, const MidiChannel& c, float masterVolume) {
        const float x = static_cast<float>(velocity) / 100.0f * static_cast<float>(c.volume) / 100.0f * static_cast<float>(c.expression) / 127.0f * masterVolume;
        return REFERENCE * x * x;
    }
    static float midiLevel(int velocity, const MidiChannel& c, float masterVolume) { // dB, 0 = wszystko na 127
        return loudness::gm(velocity) + loudness::gm(c.volume) + loudness::gm(c.expression) +
               (masterVolume < 1.0f ? loudness::gm(static_cast<int>(masterVolume * 127.0f)) : 0.0f);
    }

    void updateNotes() {
        for (Note& n : notes) {
            const MidiChannel& c = midi.channels[static_cast<size_t>(n.channel)];
            const float age = n.age(time);
            setLevel(n, c, midi.masterVolume);
            n.pitch = static_cast<float>(n.key) + c.pitchOffset();
            if (n.glide != 0.0f)
                n.glide = std::copysign(std::max(0.0f, std::abs(n.glide) - c.glideRate() * DT), n.glide);
            if (c.modulation > 0) // GM2: 50 centow przy pelnej modulacji
                n.pitch += 0.5f * static_cast<float>(c.modulation) / 127.0f * std::sin(6.2832f * 5.5f * age);
            n.envelope = n.program->envelopeDb(age, n.key);
            if (n.releaseTime >= 0.0 && time > n.releaseTime)
                n.envelope -= n.program->releaseRate * static_cast<float>(time - n.releaseTime);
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
                v.muteTicks = v.amplitude > 0.0f && n.glide == 0.0f && std::abs(v.pitch - n.pitch) < 0.5f ? 2 : 0;
                v.noteId = n.id;
                v.channel = n.channel;
            }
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
                if (used[i] || (!vrc6 && i >= VRC_PULSE1)) continue;
                used[i] = true;
                const auto pitch = drums::tonePitch(s.program, static_cast<float>(time - s.start), s.key);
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
                const bool same = apart < 0.3f || (defaultArrange.detuneOctave >= 0.5f && std::abs(std::remainder(apart, 12.0f)) < 0.3f);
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
        const float amplitude = midiGain(n.velocity, c, midi.masterVolume) * n.program->attack(n.age(held) + DT) * accent *
                                std::pow(10.0f, (envelope + loudness::gainDb(*n.program, wave, n.pitch, dutyOf(n))) / 20.0f);
        return std::min(amplitude, wave == Wave::Saw ? 1.4f : 1.0f); // pila ma zapas: 42 stopnie zamiast 30
    }

    static float noiseGainDb(const MidiChannel& c, int key) {
        if (!c.drums)
            return loudness::at(PROGRAM_GAIN[c.program], static_cast<float>(key));
        return key < 27 || key > 87 ? 0.0f : DRUM_GAIN[static_cast<size_t>(drums::kitOf(c.program))][static_cast<size_t>(key - 27)];
    }

    // Kanal szumu, jak nuty, przez caly czas slucha glosnosci kanalu MIDI. DPCM jej nie ma.
    void setAmplitude(DrumHit& s) const {
        s.amplitude = std::min(1.0f, midiGain(s.velocity, midi.channels[static_cast<size_t>(s.channel)], midi.masterVolume) * s.gain);
    }
    static float noiseGain(const MidiChannel& c, int key) { return std::pow(10.0f, noiseGainDb(c, key) / 20.0f); }

    static float drumValue(const DrumSound& sound, float amplitude) { return sound.weight * (0.4f + 0.6f * std::min(1.0f, amplitude)); }

    bool sampleContested(int key) const {
        for (const UpcomingDrum& next : upcomingDrums)
            if (next.sample && next.key != key && next.start <= time + CHORD)
                return true;
        return sampleHit.sound && static_cast<float>(time - sampleHit.start) < 0.75f * sampleHit.sound->seconds();
    }

    // Zwraca, czy uderzenie zabrzmialo.
    bool hit(const DrumSound& sound, int ch, int key, int velocity) {
        DrumHit& slot = sound.usesSample() ? sampleHit : noiseHit;
        const MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        const float amplitude = midiGain(velocity, c, midi.masterVolume), value = drumValue(sound, amplitude);
        for (const UpcomingDrum& next : upcomingDrums) // zaraz przerwie je mocniejsze uderzenie
            if (next.start <= time + CHORD && next.sample == sound.usesSample() && next.key != key && next.value > value)
                return false;
        if (slot.sound) {
            const float left = 1.0f - static_cast<float>(time - slot.start) / slot.sound->seconds();
            const bool sameHit = slot.channel == ch && slot.key == key && time - slot.start > 0.02;
            // Slychac poczatki uderzen, nie ich ogony: rownie wazny dzwiek zawsze przerywa trwajacy, chyba ze graja razem.
            const bool equal = time - slot.start > CHORD && sound.weight >= slot.sound->weight;
            if (!sameHit && !equal && value < slot.value * std::max(0.0f, left) * (sound.usesSample() ? router.params.drumSteal : 1.0f))
                return false;
        }
        slot = {.sound = sound, .hitId = slot.hitId + 1, .channel = ch, .key = key, .velocity = velocity, .start = time,
                .amplitude = std::min(1.0f, amplitude), .value = value, .gain = noiseGain(c, key)};
        if (!sound.usesSample()) setAmplitude(slot);
        return true;
    }

    void updateDrum(DrumHit& hit) {
        if (hit.sound && time - hit.start > hit.sound->seconds())
            hit.sound.reset();
    }

    std::vector<Note> notes;
    MidiState ahead; // stan MIDI po zapowiedzianych zdarzeniach
    std::vector<Note> upcoming;  // zapowiedziane, jeszcze nie zagrane
    std::vector<Note> announced; // klawisze wcisniete wedlug zapowiedzi: na nich uczy sie analyzer
    Preview preview;
    std::vector<UpcomingDrum> upcomingDrums;
    std::vector<DrumHit> held; // dzwieki kanalu szumu, ktore trwaja do puszczenia klawisza
    double time = 0.0;
    int lastId = 0;
    int sinceRoute = 0;
    int sinceAnalysis = 0;
    bool dirty = false;
};

using Arranger = BasicArranger<SongRouter>;
