#pragma once
#include "midi/MidiState.h"
#include "music/DrumMap.h"
#include "music/ProgramTable.h"
#include "router/ChannelAnalyzer.h"
#include "router/NoteRouter.h"
#include <algorithm>
#include <array>
#include <cmath>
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
    float fade = 1.0f;    // lagodne wejscie nuty dolaczonej po ataku
    float peak = 0.0f;    // najwieksza amplituda od poczatku nuty
};

// Proporcje miksu; dobrane na dzwieku (tools/py/audio_check.py), bo router ich nie widzi.
struct MixParams {
    float volumeCurve = 0.7f;  // 1 = pelna dynamika GM; mniej, bo cztery bity to tylko 23 dB
    float drumCurve = 0.7f;    // to samo dla perkusji
    float melodicGain = 0.75f; // partie melodyczne wzgledem perkusji
    float envelopeDepth = 1.0f;// jak gleboko gasna dzwieki szarpane
    float highCut = 1.0f;      // sciszanie wysokich dzwiekow
    float lateFade = 0.15f;    // s; narastanie nuty dolaczonej po ataku, by nie udawala akcentu
};

struct DrumHit {
    std::optional<DrumSound> sound;
    int hitId = 0; // rosnie z kazdym uderzeniem
    int channel = -1, key = 0, velocity = 0;
    double start = 0.0;
    float amplitude = 0.0f;
    float value = 0.0f;
};

// ============================================================================
// Zamienia strumien MIDI na stan kanalow NES. Nie wytwarza dzwieku, dzieki czemu ten sam kod
// dziala w pluginie i w narzedziach strojacych, ktore odtwarzaja korpus bez syntezy.
// Nuty akordu rzadko przychodza w tej samej chwili, wiec kazde zdarzenie jest najpierw zapowiadane
// (announce), a LOOKAHEAD_TICKS pozniej wykonywane (midiMessage). Dzieki temu juz pierwsza nuta akordu
// jest oceniana na tle calego akordu. Opoznienie jest stale, wiec rytm sie nie zmienia.
// 240 Hz zamiast 60: przydzial jest rownie dobry, a atak spoznia sie najwyzej o 4 ms, nie o 17.
// ============================================================================
template <class Router> class BasicArranger {
public:
    static constexpr int TICK_RATE = 240;
    static constexpr float DT = 1.0f / TICK_RATE;
    static constexpr int LOOKAHEAD_TICKS = 5; // 21 ms: tyle rozjezdzaja sie akordy, dalej sa juz osobne szybkie nuty

    Router router;
    ChannelAnalyzer analyzer;
    MidiState midi;
    MixParams mix;

    BasicArranger() { reset(); }

    void reset() {
        midi.reset();
        ahead.reset();
        upcoming.clear();
        upcomingDrums.clear();
        analyzer.reset();
        router.reset();
        notes.clear();
        voices = {};
        noiseHit = {};
        sampleHit = {};
        duties.fill(-1);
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
        switch (status & 0xF0) {
        case 0x80: announceOff(ch, d1); break;
        case 0x90:
            if (!d2)
                announceOff(ch, d1);
            else if (const auto sound = drumFor(c, d1))
                upcomingDrums.push_back({sound->usesSample(), ch, d1, start, drumValue(*sound, drumAmplitude(c, d2, ahead.masterVolume))});
            else if (const Program& program = PROGRAM_TABLE[c.program]; isMelodic(program))
                upcoming.push_back({.channel = ch, .key = d1, .velocity = d2, .program = &program, .start = start});
            break;
        case 0xB0: ahead.controlChange(ch, d1, d2); break;
        case 0xC0: ahead.setProgram(ch, d1); break;
        case 0xE0: ahead.channels[static_cast<size_t>(ch)].bend = (d2 << 7 | d1) - 8192; break;
        default: break;
        }
    }
    void announce(std::span<const uint8_t> sysex) { ahead.sysEx(sysex); }

    void midiMessage(uint8_t status, uint8_t d1, uint8_t d2) {
        const int ch = status & 0x0F;
        d1 &= 0x7F;
        d2 &= 0x7F;
        switch (status & 0xF0) {
        case 0x80: noteOff(ch, d1); break;
        case 0x90: d2 ? noteOn(ch, d1, d2) : noteOff(ch, d1); break;
        case 0xB0: controlChange(ch, d1, d2); break;
        case 0xC0:
            midi.setProgram(ch, d1);
            analyzer.setProgram(ch, d1);
            analyzer.programChanged(ch);
            duties[static_cast<size_t>(ch)] = -1;
            break;
        case 0xE0:
            midi.channels[static_cast<size_t>(ch)].bend = (d2 << 7 | d1) - 8192;
            analyzer.expressive(ch, time);
            break;
        default: break;
        }
    }

    void sysEx(std::span<const uint8_t> data) {
        if (midi.sysEx(data) == MidiState::SysEx::SystemReset) {
            silence();
            duties.fill(-1);
        }
    }

    void silence() {
        notes.clear();
        voices = {};
        noiseHit.sound.reset();
        sampleHit.sound.reset();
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
            analyzer.update(notes, time, DT * ANALYSIS_TICKS);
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
        time += DT;
    }

    bool idle() const { return notes.empty() && !noiseHit.sound && !sampleHit.sound; }
    double now() const { return time; }
    const std::vector<Note>& activeNotes() const { return notes; }

    std::array<Voice, MELODIC_VOICES> voices;
    DrumHit noiseHit, sampleHit;

private:
    static constexpr int REROUTE_TICKS = 12; // 50 ms: zanikanie zmienia waznosc nut takze bez zdarzen
    static constexpr int ANALYSIS_TICKS = 8;
    static constexpr float MIN_NOTE = 0.03f; // krotsze nuty nie daja wrazenia wysokosci
    static constexpr float SILENT_DB = -28.0f;

    struct UpcomingDrum {
        bool sample;
        int channel, key;
        double start;
        float value;
    };

    static std::optional<DrumSound> drumFor(const MidiChannel& c, int key) {
        return c.drums ? drums::fromKit(c.program, key) : drums::fromProgram(c.program, key);
    }
    static bool isMelodic(const Program& p) { return p.wave == Wave::Pulse || p.wave == Wave::Triangle || p.wave == Wave::Saw; }

    void announceOff(int ch, int key) {
        if (!ahead.channels[static_cast<size_t>(ch)].sustain)
            for (Note& n : notes)
                if (n.channel == ch && n.key == key)
                    n.ending = true;
    }

    // Najpierw probny przydzial z nutami, ktore zaraz wejda. Nuta, ktora w nim przegrywa, nie zaczyna
    // grac; nuta juz grajaca trzyma kanal, dopoki nastepczyni naprawde nie wejdzie.
    void route() {
        for (Note& n : notes) {
            n.blocked = false;
            n.planned = -1;
        }
        if (!upcoming.empty()) {
            plan = notes;
            for (Note& n : plan)
                n.sounding = n.sounding && !n.ending;
            for (Note n : upcoming) {
                const MidiChannel& c = ahead.channels[static_cast<size_t>(n.channel)];
                std::ranges::for_each(plan, [&n](Note& old) { old.sounding = old.sounding && (old.channel != n.channel || old.key != n.key); });
                n.start = time;
                n.level = levelOf(n, c, ahead.masterVolume);
                n.pitch = static_cast<float>(n.key) + c.pitchOffset();
                n.amplitude = amplitudeOf(n);
                plan.push_back(n);
            }
            planner = router;
            planner.route(plan, analyzer, time);
            for (size_t i = 0; i < notes.size(); i++) {
                notes[i].blocked = notes[i].voice < 0 && plan[i].voice < 0;
                notes[i].planned = plan[i].voice;
            }
        }
        router.route(notes, analyzer, time);
    }

    void noteOn(int ch, int key, int velocity) {
        const MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        if (const auto sound = drumFor(c, key)) {
            const bool played = hit(*sound, ch, key, velocity);
            if (c.drums && (!played || drums::alwaysHasBody(c.program)))
                if (const auto body = drums::snareBody(c.program, key); body && !sampleContested(key))
                    hit(*body, ch, key, velocity);
            return;
        }
        const Program& program = PROGRAM_TABLE[c.program];
        if (c.drums || !isMelodic(program))
            return;
        for (Note& n : notes)
            if (n.channel == ch && n.key == key && n.sounding)
                release(n, true);
        if (notes.size() >= 128)
            return;
        Note n{.id = ++lastId, .channel = ch, .key = key, .velocity = velocity, .program = &program, .start = time};
        n.pitch = static_cast<float>(key) + c.pitchOffset();
        n.level = levelOf(n, c, midi.masterVolume);
        notes.push_back(n);
        analyzer.noteOn(n, notes);
        dirty = true;
    }

    void noteOff(int ch, int key) {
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
        case 1: analyzer.expressive(ch, time); break;
        case 64:
        case 121:
            if (!midi.channels[static_cast<size_t>(ch)].sustain)
                for (Note& n : notes)
                    if (n.channel == ch && !n.keyDown)
                        release(n, false);
            break;
        case 120:
            std::erase_if(notes, [ch](const Note& n) { return n.channel == ch; });
            if (noiseHit.channel == ch) noiseHit.sound.reset();
            if (sampleHit.channel == ch) sampleHit.sound.reset();
            dirty = true;
            break;
        case 123:
        case 124:
        case 125:
        case 126:
        case 127:
            for (Note& n : notes)
                if (n.channel == ch)
                    release(n, false);
            break;
        default: break;
        }
    }

    static float levelOf(const Note& n, const MidiChannel& c, float masterVolume) {
        return midiLevel(n.velocity, c, masterVolume) + n.program->gainDb;
    }
    static float midiLevel(int velocity, const MidiChannel& c, float masterVolume) { // dB, 0 = wszystko na 127
        return loudness::gm(velocity) + loudness::gm(c.volume) + loudness::gm(c.expression) +
               (masterVolume < 1.0f ? loudness::gm(static_cast<int>(masterVolume * 127.0f)) : 0.0f);
    }

    void updateNotes() {
        for (Note& n : notes) {
            const MidiChannel& c = midi.channels[static_cast<size_t>(n.channel)];
            const float age = n.age(time);
            n.level = levelOf(n, c, midi.masterVolume);
            n.pitch = static_cast<float>(n.key) + c.pitchOffset();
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
        std::array<bool, MELODIC_VOICES> used{};
        for (const Note& n : notes) {
            if (n.voice < 0)
                continue;
            Voice& v = voices[static_cast<size_t>(n.voice)];
            used[static_cast<size_t>(n.voice)] = true;
            const float amplitude = n.amplitude;
            if (v.noteId != n.id) {
                const bool late = n.age(time) > 0.05f;
                const bool samePitch = v.amplitude > 0.0f && std::abs(v.pitch - n.pitch) < 0.5f;
                v.fade = late ? 0.0f : 1.0f;
                v.muteTicks = !late && samePitch && amplitude < v.amplitude * 1.4f ? 2 : 0;
                v.noteId = n.id;
                v.peak = 0.0f;
                v.channel = n.channel;
            }
            v.duty = dutyOf(n);
            v.pitch = n.pitch;
            v.fade = std::min(1.0f, v.fade + DT / mix.lateFade);
            v.peak = std::max(v.peak, amplitude);
            v.amplitude = v.muteTicks > 0 ? 0.0f : amplitude * v.fade;
            // Trojkat umie tylko grac albo milczec. Cicha nuta gra na nim normalnie; milknie tylko
            // dzwiek szarpany (np. fortepian), gdy przygasnie wzgledem wlasnego szczytu.
            if (n.voice == TRIANGLE && amplitude < v.peak * TRIANGLE_END)
                v.amplitude = 0.0f;
            v.muteTicks = std::max(0, v.muteTicks - 1);
        }
        for (size_t i = 0; i < used.size(); i++) {
            if (!used[i]) {
                voices[i].noteId = 0;
                voices[i].amplitude = 0.0f;
            }
        }
    }

    // Stala skala, jak w zwyklym syntezatorze: pelna glosnosc GM to 15 na kanale NES. Cztery bity to
    // tylko 23 dB, wiec krzywa GM jest splaszczona (volumeCurve), ale nie zalezy od reszty utworu.
    float compressed(const Note& n) const { return (n.level - n.program->gainDb) * mix.volumeCurve + n.program->gainDb * 0.6f; }
    float amplitudeOf(const Note& n) const {
        const float high = std::clamp(1.0f - mix.highCut * (n.pitch - 72.0f) / 56.0f, 0.15f, 1.0f); // wysokie pulse kluja w uszy
        // Bas na trojkacie nie gasnie: gra od ataku do puszczenia, tak samo jak w konwerterze.
        const bool held = n.voice == TRIANGLE && n.program->wave == Wave::Triangle;
        const float db = compressed(n) + (held ? 0.0f : n.envelope * mix.envelopeDepth);
        return db < SILENT_DB * 1.2f ? 0.0f : std::pow(10.0f, db / 20.0f) * high * mix.melodicGain;
    }

    // Dwie partie naraz na tym samym wypelnieniu zlewaja sie w jedna, wiec barwa jest przypisana
    // do kanalu MIDI i w razie kolizji przesuwana na sasiednia.
    int dutyOf(const Note& n) {
        int& duty = duties[static_cast<size_t>(n.channel)];
        if (duty >= 0)
            return duty;
        const auto taken = [&](int candidate) {
            for (const Voice& v : voices)
                if (v.noteId && v.channel != n.channel && v.channel >= 0 && duties[static_cast<size_t>(v.channel)] == candidate)
                    return true;
            return false;
        };
        const int wanted = n.program->duty;
        const std::array<int, 3> order = wanted == 7 ? std::array{7, 3, 1} : wanted == 3 ? std::array{3, 7, 1} : std::array{1, 3, 7};
        for (const int candidate : order)
            if (!taken(candidate))
                return duty = candidate;
        return duty = wanted;
    }

    float drumAmplitude(const MidiChannel& c, int velocity, float masterVolume) const {
        return std::pow(10.0f, midiLevel(velocity, c, masterVolume) * mix.drumCurve / 20.0f);
    }
    static float drumValue(const DrumSound& sound, float amplitude) { return sound.weight * (0.4f + 0.6f * amplitude); }

    bool sampleContested(int key) const {
        for (const UpcomingDrum& next : upcomingDrums)
            if (next.sample && next.key != key)
                return true;
        return sampleHit.sound && static_cast<float>(time - sampleHit.start) < 0.75f * sampleHit.sound->seconds();
    }

    // Zwraca, czy uderzenie zabrzmialo.
    bool hit(const DrumSound& sound, int ch, int key, int velocity) {
        DrumHit& slot = sound.usesSample() ? sampleHit : noiseHit;
        const MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        const float amplitude = drumAmplitude(c, velocity, midi.masterVolume);
        const float value = drumValue(sound, amplitude);
        for (const UpcomingDrum& next : upcomingDrums) // zaraz przerwie je mocniejsze uderzenie
            if (next.sample == sound.usesSample() && next.key != key && next.value > value)
                return false;
        if (slot.sound) {
            const float left = 1.0f - static_cast<float>(time - slot.start) / slot.sound->seconds();
            const bool sameHit = slot.channel == ch && slot.key == key && time - slot.start > 0.02;
            if (!sameHit && value < slot.value * std::max(0.0f, left) * router.params.drumSteal)
                return false;
        }
        slot = {.sound = sound, .hitId = slot.hitId + 1, .channel = ch, .key = key, .velocity = velocity, .start = time, .amplitude = amplitude, .value = value};
        return true;
    }

    void updateDrum(DrumHit& hit) {
        if (hit.sound && time - hit.start > hit.sound->seconds())
            hit.sound.reset();
    }

    static constexpr float TRIANGLE_END = 0.33f;

    std::vector<Note> notes;
    MidiState ahead; // stan MIDI po zapowiedzianych zdarzeniach
    std::vector<Note> upcoming, plan;
    std::vector<UpcomingDrum> upcomingDrums;
    Router planner;
    std::array<int, 16> duties{};
    double time = 0.0;
    int lastId = 0;
    int sinceRoute = 0;
    int sinceAnalysis = 0;
    bool dirty = false;
};

using Arranger = BasicArranger<NoteRouter>;
