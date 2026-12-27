#pragma once
#include "../../src/Arranger.h"
#include "MidiFile.h"
#include <map>
#include <memory>
#include <vector>

// Co gra kazdy kanal NES w calym utworze.
struct Trace {
    struct PlayedNote { int id, channel, key, velocity, program; double start, end; float level; }; // nuta MIDI, takze pominieta
    struct Segment { int voice, note; double start, end; int timbre; float amplitude; };
    std::vector<PlayedNote> notes; // rosnaco wedlug id, czyli czasu ataku
    std::vector<Segment> segments; // wedlug czasu konca

    // Barwa: 0..7 = wypelnienie pulse w skali VRC6, 8 = pila, 9 = trojkat.
    static int timbreOf(size_t v, int duty) {
        return v == SAW ? 8 : v == TRIANGLE ? 9 : v >= VRC_PULSE1 ? duty : duty >= 6 ? 7 : duty >= 3 ? 3 : 1;
    }

    template <class Router = NoteRouter> static Trace of(const MidiFile& file, const RouterParams& params, double limit = 1e9) {
        Trace trace;
        trace.play<Router>(file, params, limit);
        return trace;
    }

private:
    template <class Router> void play(const MidiFile& file, const RouterParams& params, double limit) {
        auto arranger = std::make_unique<BasicArranger<Router>>();
        arranger->router.params = params;
        constexpr double DT = Arranger::DT;
        std::map<int, PlayedNote> seen;
        std::array<int, MELODIC_VOICES> current{}, timbre{};
        std::array<double, MELODIC_VOICES> since{};
        std::array<float, MELODIC_VOICES> loudest{};
        size_t next = 0, announced = 0;
        const double end = std::min(limit, file.duration + 1.0);
        for (long tick = 0; tick * DT < end; tick++) {
            const double now = tick * DT;
            for (; announced < file.events.size() && file.events[announced].seconds <= now + Arranger::LOOKAHEAD_TICKS * DT; announced++) {
                const MidiFileEvent& e = file.events[announced];
                e.status == 0xF0 ? arranger->announce(e.sysex) : arranger->announce(e.status, e.d1, e.d2, std::ceil(e.seconds / DT) * DT);
            }
            for (; next < file.events.size() && file.events[next].seconds <= now; next++) {
                const MidiFileEvent& e = file.events[next];
                e.status == 0xF0 ? arranger->sysEx(e.sysex) : arranger->midiMessage(e.status, e.d1, e.d2);
            }
            arranger->tick();
            for (const Note& n : arranger->activeNotes())
                if (n.sounding || n.voice >= 0) {
                    auto [it, isNew] = seen.try_emplace(n.id, n.id, n.channel, n.key, n.velocity,
                                                        arranger->midi.channels[static_cast<size_t>(n.channel)].program, now, now, n.level);
                    if (n.sounding) it->second.end = now + DT;
                }
            for (size_t v = 0; v < current.size(); v++) {
                const auto& voice = arranger->voices[v];
                if (voice.noteId == current[v]) {
                    loudest[v] = std::max(loudest[v], voice.amplitude);
                    continue;
                }
                if (current[v]) segments.push_back({static_cast<int>(v), current[v], since[v], now, timbre[v], loudest[v]});
                current[v] = voice.noteId;
                since[v] = now;
                timbre[v] = timbreOf(v, voice.duty);
                loudest[v] = voice.amplitude;
            }
        }
        for (const auto& [id, n] : seen)
            notes.push_back(n);
    }
};
