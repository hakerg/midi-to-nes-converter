#pragma once
#include "Arranger.h"
#include "midi/MidiFile.h"
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <vector>

// ============================================================================
// Co wiadomo o partiach utworu, zanim zagra. Silnik gra caly plik bez dzwieku i patrzy, kto prowadzi, kto jest basem i kto sie miesci.
// Fakty sluza tylko do wyboru nut, fali i szerokosci pulse. Glosnosci nie zmieniaja: syntezator gra ja tak, jak zapisano w pliku.
// Drugie i trzecie sluchanie zna juz fakty z poprzedniego: partia, ktora sie nie miesci, ustepuje i robi miejsce innym, zamiast sie rwac.
// ============================================================================
using Line = std::pair<SongFacts::Key, bool>; // partia; osobno dalsze nuty jej akordow
struct PulseUse {
    double time = 0.0, notes = 0.0, keys = 0.0; // keys / notes: srednia wysokosc
    std::map<Line, double> with;                // jak dlugo razem z innymi
};

// Linie, ktore graja razem, dostaja rozne szerokosci: kazda, od najwazniejszej, te, z ktora najkrocej sie nalozy.
// Melodia i wysokie linie wola najwezszy pulse, a reszta 1/4. Instrument nie ma znaczenia, a szerokosc nie zmienia sie przez caly utwor.
inline void chooseWidths(const std::map<Line, PulseUse>& pulses, SongFacts& facts) {
    constexpr std::array WIDTHS{NARROW, QUARTER, HALF};
    std::vector<std::pair<double, Line>> order;
    const auto leads = [&facts](const Line& l) { return l.second ? 0.0 : static_cast<double>(facts[l.first].leads); };
    for (const auto& [line, use] : pulses) order.push_back({use.time * (1.0 + 2.0 * leads(line)), line});
    std::ranges::stable_sort(order, std::greater{}, [](const auto& o) { return o.first; });
    std::map<Line, size_t> chosen;
    for (const auto& [_, line] : order) {
        const PulseUse& use = pulses.at(line);
        std::array cost{-0.8 * leads(line) - 0.5 * (use.keys / use.notes - 66.0) / 12.0, -0.3, 0.0};
        for (const auto& [other, time] : use.with)
            if (const auto o = chosen.find(other); o != chosen.end()) cost[o->second] += time / use.time;
        const size_t best = chosen[line] = static_cast<size_t>(std::ranges::min_element(cost) - cost.begin());
        (line.second ? facts[line.first].innerWidth : facts[line.first].width) = WIDTHS[best];
    }
}

inline SongFacts listenOnce(const MidiFile& file, bool vrc6, const SongFacts& known) {
    constexpr double LONGEST = 600.0;    // s; tyle utworu wystarczy
    constexpr float QUIET = -28.0f;      // dB; dalej nuta juz wybrzmiala
    constexpr double BASS_TOP = 57.0;    // srednia wysokosc; wyzej gra melodie takze instrument basowy
    struct Heard { SongFacts::Key part; bool inner = false; double key = 0.0, audible = 0.0, top = 0.0, plays = 0.0; };

    std::vector<Heard> notes;
    std::map<Line, PulseUse> pulses;
    auto arranger = std::make_unique<Arranger>();
    arranger->setVrc6(vrc6);
    arranger->song = known;
    const int port = file.mainPort();
    size_t next = 0;
    const double length = std::min(file.duration, LONGEST);
    for (long t = 0; t < static_cast<long>(length * Arranger::TICK_RATE) + 1; t++) {
        for (; next < file.events.size() && file.events[next].seconds * Arranger::TICK_RATE < static_cast<double>(t) + 0.5; next++) {
            const MidiFileEvent& e = file.events[next];
            if (port >= 0 && e.port >= 0 && e.port != port) continue;
            e.status == 0xF0 ? arranger->sysEx(e.sysex) : arranger->midiMessage(e.status, e.d1, e.d2);
        }
        arranger->tick();
        std::vector<Line> now;
        for (const Note& n : arranger->playing()) {
            if (n.effect || !n.sounding || n.envelope < QUIET) continue;
            if (static_cast<size_t>(n.id) > notes.size()) notes.resize(static_cast<size_t>(n.id));
            Heard& h = notes[static_cast<size_t>(n.id) - 1];
            if (h.audible == 0.0) h.part = {n.channel, n.program}, h.inner = n.layer > 0, h.key = n.key;
            h.audible += 1.0, h.top += n.top, h.plays += n.voice >= 0;
            if (n.voice < 0 || n.voice == TRIANGLE || n.voice == SAW) continue;
            const Line line{h.part, n.layer > 0};
            PulseUse& use = pulses[line];
            use.notes += 1.0, use.keys += n.key;
            if (std::ranges::find(now, line) == now.end()) now.push_back(line);
        }
        for (const Line& a : now) {
            PulseUse& use = pulses[a];
            use.time += 1.0;
            for (const Line& b : now)
                if (a != b) use.with[b] += 1.0;
        }
    }

    struct Total { double key = 0.0, top = 0.0; std::array<double, 2> audible{}, plays{}; }; // [0] najwyzsze nuty akordow i nuty pojedyncze, [1] dalsze
    std::map<SongFacts::Key, Total> totals;
    for (const Heard& h : notes) {
        if (h.audible == 0.0) continue;
        Total& p = totals[h.part];
        p.key += h.key * h.audible, p.top += h.top, p.audible[h.inner] += h.audible, p.plays[h.inner] += h.plays;
    }
    SongFacts facts;
    for (const auto& [key, p] : totals) {
        const double all = p.audible[0] + p.audible[1];
        const auto fits = [&p](size_t i) { return p.audible[i] > 0.0 ? static_cast<float>(p.plays[i] / p.audible[i]) : 0.5f; };
        facts[key] = {.leads = static_cast<float>(p.top / all), .fits = fits(0), .innerFits = fits(1), .bass = p.key / all <= BASS_TOP};
    }
    chooseWidths(pulses, facts);
    return facts;
}

inline SongFacts listen(const MidiFile& file, bool vrc6) {
    SongFacts facts;
    for (int i = 0; i < 3; i++) facts = listenOnce(file, vrc6, facts);
    return facts;
}
