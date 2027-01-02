#pragma once
#include "../Arranger.h"
#include "../midi/MidiFile.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

// ============================================================================
// Caly utwor jako nuty pogrupowane w partie. Partia to kanal MIDI i instrument.
// ============================================================================
struct ScoreNote {
    int id = 0; // Note::id
    size_t part = 0;
    float pitch = 0.0f;
    int above = 0;           // ktora z gory w akordzie swojej partii
    long least = 0;          // takty: urwana wczesniej ledwie zdazy narosnac, wiec lepiej, zeby nie zaczynala
    long start = 0, end = 0; // takty: od uderzenia do puszczenia albo wybrzmienia
};
struct Part {
    const Program* program = nullptr;
    int notes = 0;
    double pitch = 0.0; // srednia
};
struct Score {
    bool isMt32 = false;
    double tickRate = 0.0;
    long chord = 0; // takty: tak rozjezdzaja sie nuty jednego akordu
    std::vector<ScoreNote> notes; // wedlug poczatku
    std::vector<Part> parts;
    std::map<std::pair<size_t, int>, std::vector<size_t>> lines; // glosy akordow partii (ktore z gory) jako indeksy nut
};

// Utwor na MT-32, ktory sam tego nie mowi: gra tylko na kanalach 2..10, nie wybiera GM, GS ani XG, a nuty ma tak niskie, jak basy MT-32,
// na numerach 64..69, gdzie w GM sa saksofony, oboj i rozek. Wlasnego basu GM w nim nie slychac.
inline bool isMt32Song(const MidiFile& file) {
    constexpr std::array LOWEST{39, 44, 39, 31, 53, 47}; // tych instrumentow GM, z zapasem 5 poltonow
    std::array<int, MidiState::CHANNELS> program{};
    int low = 0, all = 0;
    for (const MidiFileEvent& e : file.events) {
        const int ch = e.status & 15, kind = e.status & 0xF0;
        if (e.status == 0xF0) {
            MidiState midi;
            if (midi.sysEx(e.sysex) == MidiState::SysEx::SystemReset) return false; // takze dane dla MT-32: te rozpozna sam stan MIDI
        } else if (kind == 0xC0) {
            program[static_cast<size_t>(ch)] = e.d1;
        } else if (kind == 0xB0 && e.d1 == 0 && e.d2) {
            return false;
        } else if (kind == 0x90 && e.d2 && ch != 9) {
            const int p = program[static_cast<size_t>(ch)];
            if (ch == 0 || ch > 9 || (p >= 32 && p < 40 && e.d1 < 48)) return false;
            if (p < 64 || p > 69) continue;
            all++, low += e.d1 < LOWEST[static_cast<size_t>(p - 64)];
        }
    }
    return low > 8 && low * 2 > all;
}

// Silnik gra utwor bez planu, wiec w ciszy, a tu zapisuje sie, co i jak dlugo by brzmialo.
inline Score readScore(const MidiFile& file, double tickRate) {
    constexpr float AUDIBLE = -28.0f, SILENT = -60.0f; // dB: dalej nuta wybrzmiala; kanal sciszony do zera
    Score score;
    score.isMt32 = isMt32Song(file);
    score.tickRate = tickRate;
    score.chord = std::lround(Arranger::CHORD * tickRate);
    auto arranger = std::make_unique<Arranger>();
    arranger->setTickRate(tickRate);
    arranger->follow({.isMt32 = score.isMt32, .notes = {}});
    const auto sounds = [&](const Note& n) { return (n.sounding || n.releaseTime > arranger->now()) && n.envelope >= AUDIBLE && n.level >= SILENT; };
    std::map<std::pair<int, const Program*>, size_t> parts;
    std::map<int, size_t> known; // Note::id -> indeks
    const int port = file.mainPort();
    size_t next = 0;
    for (long t = 0; next < file.events.size() || static_cast<double>(t) < file.duration * tickRate; t++) {
        for (; next < file.events.size() && file.events[next].seconds * tickRate < static_cast<double>(t) + 0.5; next++) {
            const MidiFileEvent& e = file.events[next];
            if (port >= 0 && e.port >= 0 && e.port != port) continue;
            e.status == 0xF0 ? arranger->sysEx(e.sysex) : arranger->midiMessage(e.status, e.d1, e.d2);
        }
        arranger->tick();
        for (const Note& n : arranger->playing()) {
            if (!sounds(n)) continue;
            const auto [at, fresh] = known.try_emplace(n.id, score.notes.size());
            if (fresh) {
                const auto [part, first] = parts.try_emplace({n.channel, n.program}, score.parts.size());
                if (first) score.parts.push_back({.program = n.program});
                Part& p = score.parts[part->second];
                p.notes++, p.pitch += n.pitch;
                score.notes.push_back({n.id, part->second, n.pitch, 0, std::lround(2.0f * Program::attackTime(arranger->attackMs(n)) * tickRate), t, 0});
            }
            score.notes[at->second].end = t + 1;
        }
    }
    for (Part& p : score.parts) p.pitch /= p.notes;
    for (size_t i = 0; i < score.notes.size(); i++) {
        ScoreNote& a = score.notes[i];
        for (size_t k = i + 1; k < score.notes.size() && score.notes[k].start <= a.start + score.chord; k++)
            if (ScoreNote& b = score.notes[k]; b.part == a.part) (b.pitch > a.pitch ? a : b).above++;
        score.lines[{a.part, a.above}].push_back(i);
    }
    return score;
}
