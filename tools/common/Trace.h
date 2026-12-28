#pragma once
#include "../../src/Arranger.h"
#include "../../src/midi/MidiFile.h"
#include <map>
#include <memory>
#include <vector>

// Co gra kazdy kanal NES w calym utworze.
struct Trace {
    struct PlayedNote { int id, channel, key, velocity, program; double start, end; float level, excess, tolerance; double fades = 1e9; }; // nuta MIDI, takze pominieta; fades: kiedy sama wybrzmi
    struct Segment { int voice, note; double start, end; int timbre; float amplitude; };
    std::vector<PlayedNote> notes; // rosnaco wedlug id, czyli czasu ataku
    std::vector<Segment> segments; // wedlug czasu konca

    // Barwa: 0..7 = wypelnienie pulse w skali VRC6, 8 = pila, 9 = trojkat.
    static int timbreOf(size_t v, int duty) {
        return v == SAW ? 8 : v == TRIANGLE ? 9 : v >= VRC_PULSE1 ? duty : duty >= 6 ? 7 : duty >= 3 ? 3 : 1;
    }

    template <class Router = SongRouter> static Trace of(const MidiFile& file, const RouterParams& params, double limit = 1e9) {
        Trace trace;
        trace.play<Router>(file, params, limit);
        return trace;
    }

private:
    // Glosnosc dla miary jest liczona tutaj, niezaleznie od routera: inaczej jego zmiana zmienialaby tez sedziego.
    static void judge(PlayedNote& n, const Program& program, const MidiChannel& c) {
        const float midi = loudness::gm(n.velocity) + loudness::gm(c.volume) + loudness::gm(c.expression);
        n.level = midi + loudness::importance(program);
        const auto key = static_cast<float>(n.key);
        n.excess = loudness::triangleExcess(program, key, midi);
        n.tolerance = loudness::triangleTolerance(program, key);
        for (float t = 0.05f; t < 20.0f; t += 0.05f)
            if (program.envelopeDb(t, n.key) < -12.0f) { n.fades = n.start + t; break; }
    }

    template <class Router> void play(const MidiFile& file, const RouterParams& params, double limit) {
        auto arranger = std::make_unique<BasicArranger<Router>>();
        arranger->router.params = params;
        arranger->setSong(file);
        constexpr double DT = Arranger::DT;
        std::map<int, PlayedNote> seen;
        std::map<int, Segment> arpeggios;
        std::array<int, MELODIC_VOICES> current{}, timbre{};
        std::array<double, MELODIC_VOICES> since{};
        std::array<float, MELODIC_VOICES> loudest{};
        size_t next = 0, announced = 0;
        const double end = std::min(limit, file.duration + 1.0);
        for (long tick = 0; tick * DT < end; tick++) {
            const double now = tick * DT;
            for (; announced < file.events.size() && file.events[announced].seconds <= now + BasicArranger<Router>::LOOKAHEAD_TICKS * DT; announced++) {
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
                                                        arranger->midi.channels[static_cast<size_t>(n.channel)].program, now, now, 0.0f, 0.0f, 0.0f);
                    if (isNew) judge(it->second, *n.program, arranger->midi.channels[static_cast<size_t>(n.channel)]);
                    if (n.sounding) it->second.end = now + DT;
                }
            // Nuty arpeggia slychac razem, choc graja na zmiane.
            std::array<bool, MELODIC_VOICES> shared{};
            for (const Note& n : arranger->activeNotes())
                if (n.voice >= 0 && n.arpeggio) shared[static_cast<size_t>(n.voice)] = true;
            for (const Note& n : arranger->activeNotes())
                if (n.voice >= 0 && shared[static_cast<size_t>(n.voice)] && arranger->voices[static_cast<size_t>(n.voice)].amplitude > 0.0f) {
                    auto [it, isNew] = arpeggios.try_emplace(n.id, Segment{n.voice, n.id, now, now, timbreOf(static_cast<size_t>(n.voice), arranger->voices[static_cast<size_t>(n.voice)].duty), n.amplitude});
                    it->second.end = now + DT;
                }
            for (size_t v = 0; v < current.size(); v++) {
                auto voice = arranger->voices[v];
                if (shared[v]) voice.noteId = 0;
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
        for (const auto& [id, s] : arpeggios)
            segments.push_back(s);
        std::ranges::stable_sort(segments, {}, &Segment::end);
        for (const auto& [id, n] : seen)
            notes.push_back(n);
    }
};
