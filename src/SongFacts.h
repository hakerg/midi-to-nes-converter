#pragma once
#include "Arranger.h"
#include "midi/MidiFile.h"
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

// ============================================================================
// Co wiadomo o partiach utworu, zanim zagra. Silnik gra caly plik bez dzwieku i patrzy, kto prowadzi, kto jest basem i kto sie miesci.
// Fakty sluza tylko do wyboru nut, fali i szerokosci pulse. Glosnosci nie zmieniaja: syntezator gra ja tak, jak zapisano w pliku.
// Drugie i trzecie sluchanie zna juz fakty z poprzedniego: partia, ktora sie nie miesci, ustepuje i robi miejsce innym, zamiast sie rwac.
// ============================================================================
struct PulseUse {
    double time = 0.0, notes = 0.0, keys = 0.0; // keys / notes: srednia wysokosc
    std::map<SongFacts::Key, double> with;      // jak dlugo razem z innymi
};

using PulseCounts = std::map<std::map<SongFacts::Key, int>, double>; // ile kanalow pulse zajmuja partie i jak dlugo

// Partie, ktore graja razem, dostaja rozne szerokosci: kazda, od najwazniejszej, te, z ktora najkrocej sie nalozy. Melodia i wysokie
// partie wola najwezszy pulse, a reszta 1/4. Instrument nie ma znaczenia. Partia ma jedna szerokosc przez caly utwor: zmiany slychac.
inline void chooseWidths(const std::map<SongFacts::Key, PulseUse>& pulses, const PulseCounts& counts, SongFacts& facts) {
    constexpr std::array WIDTHS{NARROW, QUARTER, HALF};
    std::vector<std::pair<double, SongFacts::Key>> order;
    for (const auto& [part, use] : pulses) order.push_back({use.time * (1.0 + 2.0 * facts[part].leads), part});
    std::ranges::stable_sort(order, std::greater{}, [](const auto& o) { return o.first; });
    std::map<SongFacts::Key, size_t> chosen;
    for (const auto& [_, part] : order) {
        const PulseUse& use = pulses.at(part);
        std::array cost{-0.8 * facts[part].leads - 0.5 * (use.keys / use.notes - 66.0) / 12.0, -0.3, 0.0};
        for (const auto& [other, time] : use.with)
            if (const auto o = chosen.find(other); o != chosen.end()) cost[o->second] += time / use.time;
        const size_t best = chosen[part] = static_cast<size_t>(std::ranges::min_element(cost) - cost.begin());
        facts[part].width = WIDTHS[best];
    }
    // Szerokosci samego VRC6 dostaja partie, ktore zmieszcza sie razem na jego dwoch pulse. Inaczej ich nuty zmienialyby szerokosc na 2A03.
    // Kanaly z tym samym instrumentem slychac jako jedna linie, wiec dostaja je razem albo wcale.
    std::set<SongFacts::Key> full;
    for (const auto& [_, part] : order) {
        if (facts[part].width == NARROW || full.contains(part)) continue;
        std::set<SongFacts::Key> wider = full;
        for (const auto& [other, fact] : facts)
            if (other.second == part.second && fact.width == facts[part].width) wider.insert(other);
        double all = 0.0, crowded = 0.0;
        for (const auto& [plays, time] : counts) {
            int channels = 0;
            for (const auto& [other, n] : plays)
                if (wider.contains(other)) channels += n;
            if (channels) all += time;
            if (channels > 2) crowded += time;
        }
        if (crowded <= 0.001 * all) full = std::move(wider);
    }
    for (const auto& part : full) facts[part].width = facts[part].width == QUARTER ? FULL_QUARTER : FULL_HALF;
}

struct Line { // nuty partii bez dalszych nut akordow
    double time = 0.0, doubled = 0.0, silent = 0.0; // jak dlugo gra, jak dlugo kilkoma nutami naraz i ile czasu nut milczy
    std::array<double, 3> on{};                     // ile czasu nut gra pulse, pila i trojkat
    double underBass = 0.0;                         // jak dlugo gra tez linia instrumentu basowego, razem z jej krotkimi przerwami
    std::map<SongFacts::Key, double> with;          // jak dlugo razem z innymi
};

// Linia partii gra jedna fala przez caly utwor: zmiany barwy slychac. Dostaje te, na ktorej grala najdluzej, gdy o kazdej nucie
// rozstrzygal sam router. Trojkat bierze tylko partia, ktora gra nisko i nie towarzyszy innemu basowi: inaczej wchodzilaby mu w przerwy.
// Pila zwykle stoi przy tym wolna, a pulse brakuje, wiec biora ja partie, ktorym przepada najwiecej nut, o ile
// prawie nie graja razem ani ze soba, ani z innymi na pile.
inline void chooseWaves(const std::map<SongFacts::Key, Line>& lines, bool vrc6, SongFacts& facts) {
    constexpr double LONG = 3.0 * Arranger::TICK_RATE, TOGETHER = 0.05, DOUBLED = 0.1, SILENT = 0.05;
    std::vector<std::pair<double, SongFacts::Key>> order;
    for (const auto& [part, line] : lines) {
        const auto [pulse, saw, triangle] = line.on;
        const bool low = facts[part].bass && (Router::isBass(*part.second) || line.underBass < 0.5 * line.time);
        facts[part].wave = low && triangle > 0.0 && triangle >= pulse ? Wave::Triangle : saw > pulse ? Wave::Saw : Wave::Pulse;
        if (vrc6 && part.second->wave == Wave::Pulse && line.time >= LONG && line.doubled <= DOUBLED * line.time && line.silent > SILENT * line.time) order.push_back({line.silent, part});
    }
    std::ranges::stable_sort(order, std::greater{}, [](const auto& o) { return o.first; });
    for (const auto& [_, part] : order) {
        double taken = 0.0;
        for (const auto& [other, time] : lines.at(part).with)
            if (other.second->wave == Wave::Saw || facts[other].wave == Wave::Saw) taken += time;
        if (taken <= TOGETHER * lines.at(part).time) facts[part].wave = Wave::Saw, facts[part].fits = 0.5f; // na pulse sie nie miescila, na pile jeszcze nie wiadomo
    }
}

inline SongFacts listenOnce(const MidiFile& file, bool vrc6, const SongFacts& known) {
    constexpr double LONGEST = 600.0;    // s; tyle utworu wystarczy
    constexpr double BASS_REST = 1.0;    // s; tyle moze trwac przerwa w linii basu
    constexpr float QUIET = -28.0f;      // dB; dalej nuta juz wybrzmiala
    constexpr double BASS_TOP = 57.0;    // srednia wysokosc; wyzej gra melodie takze instrument basowy
    struct Heard { SongFacts::Key part; bool inner = false; int velocity = 0; double key = 0.0, audible = 0.0, top = 0.0, plays = 0.0; };

    std::vector<Heard> notes;
    std::map<SongFacts::Key, PulseUse> pulses;
    PulseCounts counts;
    std::map<SongFacts::Key, Line> lines;
    auto arranger = std::make_unique<Arranger>();
    arranger->setVrc6(vrc6);
    arranger->know(known);
    const int port = file.mainPort();
    size_t next = 0;
    double lastBass = -BASS_REST;
    const double length = std::min(file.duration, LONGEST);
    for (long t = 0; t < static_cast<long>(length * Arranger::TICK_RATE) + 1; t++) {
        for (; next < file.events.size() && file.events[next].seconds * Arranger::TICK_RATE < static_cast<double>(t) + 0.5; next++) {
            const MidiFileEvent& e = file.events[next];
            if (port >= 0 && e.port >= 0 && e.port != port) continue;
            e.status == 0xF0 ? arranger->sysEx(e.sysex) : arranger->midiMessage(e.status, e.d1, e.d2);
        }
        arranger->tick();
        const double seconds = static_cast<double>(t) / Arranger::TICK_RATE;
        if (std::ranges::any_of(arranger->playing(), [](const Note& n) { return n.sounding && Router::isBass(n); })) lastBass = seconds;
        std::vector<SongFacts::Key> now;
        std::map<SongFacts::Key, int> plays, single;
        for (const Note& n : arranger->playing()) {
            const bool onPulse = n.voice >= 0 && n.voice != TRIANGLE && n.voice != SAW;
            if (onPulse && !n.effect) plays[{n.channel, n.program}]++; // takze ta, ktora juz wybrzmiewa
            if (n.effect || !n.sounding || n.envelope < QUIET) continue;
            if (static_cast<size_t>(n.id) > notes.size()) notes.resize(static_cast<size_t>(n.id));
            Heard& h = notes[static_cast<size_t>(n.id) - 1];
            if (h.audible == 0.0) h.part = {n.channel, n.program}, h.inner = n.layer > 0, h.key = n.key, h.velocity = n.velocity;
            if (!n.layer) single[h.part]++, lines[h.part].silent += n.voice < 0;
            if (!n.layer && n.voice >= 0) lines[h.part].on[onPulse ? 0 : n.voice == SAW ? 1 : 2] += 1.0;
            h.audible += 1.0, h.top += n.top, h.plays += n.voice >= 0;
            if (!onPulse) continue;
            PulseUse& use = pulses[h.part];
            use.notes += 1.0, use.keys += n.key;
            if (std::ranges::find(now, h.part) == now.end()) now.push_back(h.part);
        }
        if (!plays.empty()) counts[plays] += 1.0;
        for (const auto& [a, count] : single) {
            Line& line = lines[a];
            line.time += 1.0, line.doubled += count > 1, line.underBass += seconds - lastBass < BASS_REST;
            for (const auto& [b, _] : single)
                if (a != b) line.with[b] += 1.0;
        }
        for (const SongFacts::Key& a : now) {
            PulseUse& use = pulses[a];
            use.time += 1.0;
            for (const SongFacts::Key& b : now)
                if (a != b) use.with[b] += 1.0;
        }
    }

    struct Total { double notes = 0.0, key = 0.0, velocity = 0.0, top = 0.0; std::array<double, 2> audible{}, plays{}; }; // [0] najwyzsze nuty akordow i nuty pojedyncze, [1] dalsze
    std::map<SongFacts::Key, Total> totals;
    for (const Heard& h : notes) {
        if (h.audible == 0.0) continue;
        Total& p = totals[h.part];
        p.notes += 1.0, p.key += h.key, p.velocity += h.velocity, p.top += h.top, p.audible[h.inner] += h.audible, p.plays[h.inner] += h.plays;
    }
    SongFacts facts;
    facts.isMt32 = known.isMt32;
    for (const auto& [key, p] : totals) {
        const double all = p.audible[0] + p.audible[1];
        const auto fits = [&p](size_t i) { return p.audible[i] > 0.0 ? static_cast<float>(p.plays[i] / p.audible[i]) : 0.5f; };
        facts[key] = {.leads = static_cast<float>(p.top / all), .fits = fits(0), .innerFits = fits(1), .bass = p.key / p.notes <= BASS_TOP, .velocity = static_cast<int>(std::lround(p.velocity / p.notes))};
    }
    if (known.empty()) {
        chooseWaves(lines, vrc6, facts);
    } else {
        for (auto& [part, fact] : facts)
            if (const auto before = known.find(part); before != known.end()) fact.wave = before->second.wave; // wybrana za pierwszym razem, gdy jeszcze nikt nie ustepowal
    }
    chooseWidths(pulses, counts, facts);
    return facts;
}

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

inline SongFacts listen(const MidiFile& file, bool vrc6) {
    SongFacts facts;
    facts.isMt32 = isMt32Song(file);
    for (int i = 0; i < 3; i++) facts = listenOnce(file, vrc6, facts);
    return facts;
}
