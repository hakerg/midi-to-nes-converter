#pragma once
#include "../music/DrumMap.h"
#include "../music/Loudness.h"
#include "../router/Note.h"
#include "MidiFile.h"
#include "MidiState.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>

// Ktore partie prowadza w tym utworze: przez wiekszosc swojego czasu sa najwyzszym z glosnych glosow i graja niemalo.
// Partia to kanal i instrument (kanal * 128 + program), bo kanaly zmieniaja instrumenty. Wynik nie zalezy od miejsca
// w utworze, wiec przewijanie i petle niczego nie zmieniaja.
namespace leadparts {

inline int partOf(int channel, const Program& p) { return channel * 128 + static_cast<int>(loudness::indexOf(p)); }

inline std::set<int> find(const MidiFile& file) {
    constexpr double CHORD = 0.021, LONGEST = 4.0; // s; dluzsze trzymanie nuty nie dodaje jej wagi
    constexpr float LOUD = 13.0f;                  // dB: cichsze o tyle od najglosniejszej to tlo
    constexpr double SHARE = 0.5, PRESENCE = 0.15; // czas na gorze; czas grania wobec najdluzej grajacej partii
    struct Heard { double start, end; int channel, key, part; float pitch, level; };
    std::vector<Heard> notes;
    std::map<int, size_t> down;
    MidiState midi;
    for (const MidiFileEvent& e : file.events) {
        const int ch = e.status & 15, key = e.d1 & 127;
        MidiChannel& c = midi.channels[static_cast<size_t>(ch)];
        const int kind = e.status & 0xF0;
        if (kind == 0x80 || kind == 0x90) {
            if (const auto i = down.find(ch * 128 + key); i != down.end()) {
                notes[i->second].end = std::min(notes[i->second].end, e.seconds);
                down.erase(i);
            }
            const Program& p = PROGRAM_TABLE[c.program];
            const bool melodic = p.wave == Wave::Pulse || p.wave == Wave::Triangle || p.wave == Wave::Saw;
            if (kind == 0x80 || e.d2 == 0 || c.drums || !melodic || drums::fromProgram(c.program, key))
                continue;
            down[ch * 128 + key] = notes.size();
            notes.push_back({e.seconds, std::min(file.duration, e.seconds + 8.0), ch, key, partOf(ch, p), static_cast<float>(key) + c.pitchOffset(),
                             loudness::gm(e.d2 & 127) + loudness::gm(c.volume) + loudness::gm(c.expression) + loudness::importance(p)});
        } else if (kind == 0xB0) {
            midi.controlChange(ch, e.d1 & 127, e.d2 & 127);
        } else if (kind == 0xC0) {
            midi.setProgram(ch, e.d1 & 127);
        } else if (kind == 0xE0) {
            c.bend = (e.d2 << 7 | e.d1) - 8192;
        } else if (kind == 0xF0) {
            midi.sysEx(e.sysex);
        }
    }

    struct Part { double time = 0.0, top = 0.0; };
    std::map<int, Part> parts;
    std::vector<size_t> live; // nuty grajace razem z rozpatrywanym akordem
    for (size_t i = 0, next = 0; i < notes.size(); i = next) {
        const double start = notes[i].start;
        while (next < notes.size() && notes[next].start <= start + CHORD)
            live.push_back(next++);
        std::erase_if(live, [&](size_t k) { return notes[k].start < start && notes[k].end <= start + 0.03; });
        float loudest = -200.0f, highest = 0.0f;
        for (const size_t k : live)
            loudest = std::max(loudest, notes[k].level);
        for (const size_t k : live)
            if (notes[k].level > loudest - LOUD)
                highest = std::max(highest, notes[k].pitch);
        for (size_t k = i; k < next; k++) {
            const Heard& n = notes[k];
            const double time = std::clamp(n.end - n.start, 0.03, LONGEST);
            parts[n.part].time += time;
            if (n.level > loudest - LOUD && n.pitch >= highest - 0.5f)
                parts[n.part].top += time;
        }
    }
    double longest = 0.0;
    for (const auto& [id, p] : parts)
        longest = std::max(longest, p.time);
    std::set<int> leads;
    for (const auto& [id, p] : parts)
        if (p.top > SHARE * p.time && p.time > PRESENCE * longest)
            leads.insert(id);
    return leads;
}

} // namespace leadparts
