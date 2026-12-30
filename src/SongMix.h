#pragma once
#include "Arranger.h"
#include "midi/MidiFile.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

// ============================================================================
// Proporcje utworu ustalone z calego pliku, zanim zagra. Silnik gra go raz bez dzwieku i slucha, kto prowadzi i jak glosno.
//   1. Melodia kazdego utworu ma ten sam poziom. Trojkat nie ma regulacji, wiec w cicho zapisanym pliku zagluszalby reszte. Wzmocnienie
//      dotyczy wszystkiego, co ma regulacje, takze perkusji, wiec proporcje miedzy nimi zostaja z pliku.
//   2. Partia, ktora zwykle jest najwyzsza, to melodia. Pozostale graja szerszym pulse i sa w pol drogi do wspolnego poziomu.
// To jedna liczba na utwor i dwie na partie, a nie plan nut: o kanalach decyduje Router, takze po przewinieciu utworu.
// ============================================================================
inline SongMix listen(const MidiFile& file, bool vrc6) {
    constexpr float MELODY = -2.0f, BACKGROUND = -4.0f; // dB: melodia wobec pelnej glosnosci pulse, tlo wobec melodii
    constexpr float EVEN = 0.5f, MOST_EVEN = 8.0f;      // jaka czesc roznicy znika i ile najwyzej, dB
    constexpr double SETTLED = 0.06, LONGEST = 600.0;   // s; od kiedy mierzyc nute, bo sam atak jest glosniejszy, i ile utworu sluchac
    struct Heard { SongMix::Key part; double audible = 0.0, top = 0.0; float amplitude = 0.0f; };

    std::vector<Heard> notes;
    auto arranger = std::make_unique<Arranger>();
    arranger->setVrc6(vrc6);
    const int port = file.mainPort();
    size_t next = 0;
    const double length = std::min(file.duration, LONGEST);
    for (long t = 0; t < static_cast<long>(length * Arranger::TICK_RATE) + 1; t++) {
        for (; next < file.events.size() && file.events[next].seconds * Arranger::TICK_RATE < static_cast<double>(t) + 0.5; next++) {
            const MidiFileEvent& e = file.events[next];
            if (port >= 0 && e.port >= 0 && e.port != port) continue;
            e.status == 0xF0 ? arranger->sysEx(e.sysex) : arranger->midiMessage(e.status, e.d1, e.d2);
        }
        const double now = arranger->now();
        arranger->tick();
        for (const Note& n : arranger->playing()) {
            if (n.effect || !n.sounding || n.envelope < Arranger::SILENT_DB) continue;
            if (static_cast<size_t>(n.id) > notes.size()) notes.resize(static_cast<size_t>(n.id));
            Heard& h = notes[static_cast<size_t>(n.id) - 1];
            h.part = {n.channel, n.program};
            h.audible += 1.0, h.top += n.top;
            if (n.voice >= 0 && n.voice != TRIANGLE && now - n.start > SETTLED) h.amplitude = std::max(h.amplitude, n.amplitude);
        }
    }

    struct Mean { // srednia moc, dB
        double power = 0.0, weight = 0.0;
        void add(float amplitude, double w) { power += amplitude * amplitude * w, weight += w; }
        float decibels() const { return static_cast<float>(10.0 * std::log10(power / weight + 1e-6)); }
    };
    struct Total { double audible = 0.0, top = 0.0; Mean level; };
    Mean melody;
    std::map<SongMix::Key, Total> parts;
    for (const Heard& h : notes) {
        if (!h.audible) continue;
        Total& p = parts[h.part];
        p.audible += h.audible, p.top += h.top;
        if (h.amplitude <= 0.0f) continue;
        p.level.add(h.amplitude, h.audible), melody.add(h.amplitude, h.top);
    }
    SongMix mix;
    if (melody.weight > 0.0) mix.gain = MELODY - melody.decibels();
    for (const auto& [key, p] : parts) {
        SongMix::Part& part = mix.parts[key];
        part.leads = p.top > 0.5 * p.audible;
        if (!part.leads && melody.weight > 0.0 && p.level.weight > 0.0)
            part.gain = std::clamp(EVEN * (melody.decibels() + BACKGROUND - p.level.decibels()), -MOST_EVEN, MOST_EVEN);
    }
    return mix;
}
